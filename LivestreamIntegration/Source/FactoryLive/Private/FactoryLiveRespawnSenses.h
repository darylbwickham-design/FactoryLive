#pragma once

#include "AI/FGCreatureController.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "FactoryLiveMobLedger.h"
#include "Patching/NativeHookManager.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceptionSystem.h"

// SetEnabled changes multiple senses on each creature during a pawn handoff.
// Let Unreal change the component's filter immediately. Only its expensive
// synchronous rebuild of the existing listener can wait.
class FFactoryLiveRespawnSenses
{
    using FKey = TWeakObjectPtr<UAIPerceptionComponent>;
    struct FBefore
    {
        FKey Component;
        FPerceptionListenerID Id;
        int32 Channels;
        FGenericTeamId Team;
        TWeakObjectPtr<APawn> Pawn;
    };
    struct FControllerBatch
    {
        FKey Component;
        FPerceptionListenerID Id;
        int32 UnappliedRequests = 0;
    };
    FDelegateHandle ControllerHandle, FilterHandle, ListenerHandle;
    FControllerBatch* ActiveBatch = nullptr;
    uint64 GameplayRequests = 0, GameplayRebuilds = 0;
    double NextGameplayLog = 0;
    TWeakObjectPtr<AFactoryLiveMobLedger> HoldingLedger;
    const FBefore* Changing = nullptr;
    TMap<FKey, FBefore> Pending;
    TArray<FKey> Order;
    int32 Next = 0, Requests = 0, Rebuilt = 0, Reverted = 0;
    double PeakRebuildMs = 0;

public:
    void Install()
    {
        // A normal enable/disable changes several senses on the same listener.
        // Apply all native channel changes, then rebuild once before SetEnabled returns.
        const auto ChangeController = [this](auto& Scope, AFGCreatureController* Controller, bool bEnabled)
            {
                if (!IsInGameThread() || ActiveBatch || HoldingLedger.IsValid() || !IsValid(Controller)) return;
                UWorld* World = Controller->GetWorld();
                if (!World || World->bIsTearingDown || World->WorldType != EWorldType::Game) return;
                // Steam starts a listen server even when the host is playing alone.
                const ENetMode Mode = World->GetNetMode();
                const APlayerController* Host = World->GetFirstPlayerController();
                if ((Mode != NM_Standalone && Mode != NM_ListenServer) || World->GetNumPlayerControllers() != 1 ||
                    !IsValid(Host) || !Host->IsLocalController()) return;
                auto* Component = Controller->GetAIPerceptionComponent();
                if (!IsValid(Component) || !Component->IsRegistered() || !Component->GetListenerId().IsValid()) return;
                auto* Ledger = AFactoryLiveMobLedger::Get(World);
                if (!Ledger || !Ledger->IsTrackedHostile(Controller->GetPawn())) return;

                FControllerBatch Batch{Component, Component->GetListenerId()};
                {
                    TGuardValue<FControllerBatch*> Guard(ActiveBatch, &Batch);
                    Scope(Controller, bEnabled);
                }
                Component = Batch.Component.Get();
                if (!Batch.UnappliedRequests || !IsValid(Component) || !Component->IsRegistered() ||
                    World->bIsTearingDown || Component->GetWorld() != World || Component->GetListenerId() != Batch.Id) return;
                Component->RequestStimuliListenerUpdate();
                GameplayRequests += Batch.UnappliedRequests;
                ++GameplayRebuilds;
                const double Now = FPlatformTime::Seconds();
                if (Now >= NextGameplayLog)
                {
                    UE_LOG(LogTemp, Display, TEXT("FactoryLive gameplay perception: %llu filter requests, %llu listener rebuilds"), GameplayRequests, GameplayRebuilds);
                    GameplayRequests = GameplayRebuilds = 0;
                    NextGameplayLog = Now + 30.0;
                }
            };
        ControllerHandle = SUBSCRIBE_METHOD(AFGCreatureController::SetEnabled, ChangeController);
        const auto ChangeFilter = [this](auto& Scope, UAIPerceptionComponent* Component, FAISenseID Channel, bool Enabled)
            {
                if (!IsInGameThread() || !IsValid(Component)) return;
                auto* Ledger = HoldingLedger.Get();
                if (!Ledger && !ActiveBatch) return;
                auto* Controller = Cast<AFGCreatureController>(Component->GetOwner());
                if (!IsValid(Controller) || !Component->GetListenerId().IsValid()) return;
                const bool bBatching = ActiveBatch && ActiveBatch->Component.Get() == Component && ActiveBatch->Id == Component->GetListenerId();
                if (!bBatching && (!Ledger || Component->GetWorld() != Ledger->GetWorld() || !Ledger->IsTrackedHostile(Controller->GetPawn()))) return;
                const FBefore Before{Component, Component->GetListenerId(), Component->GetPerceptionFilter().GetAcceptedChannelsMask(),
                    Component->GetTeamIdentifier(), Controller->GetPawn()};
                TGuardValue<const FBefore*> Guard(Changing, &Before);
                Scope(Component, Channel, Enabled);
            };
        FilterHandle = SUBSCRIBE_METHOD(UAIPerceptionComponent::UpdatePerceptionAllowList, ChangeFilter);
        ListenerHandle = SUBSCRIBE_METHOD(UAIPerceptionSystem::UpdateListener,
            [this](auto& Scope, UAIPerceptionSystem* System, UAIPerceptionComponent& Listener)
            {
                if (!IsInGameThread() || (!Changing && !ActiveBatch && Pending.IsEmpty())) return;
                const FKey Key(&Listener);
                if (Changing && Changing->Component == Key && IsValid(&Listener) &&
                    Listener.IsRegistered() && Changing->Id == Listener.GetListenerId() &&
                    System->GetWorld() == Listener.GetWorld())
                {
                    if (ActiveBatch && ActiveBatch->Component == Key && ActiveBatch->Id == Changing->Id &&
                        !HoldingLedger.IsValid() && !Pending.Contains(Key))
                    {
                        ++ActiveBatch->UnappliedRequests;
                        Scope.Cancel();
                        return;
                    }
                    if (!Pending.Contains(Key))
                    {
                        Order.Add(Key);
                        Pending.Add(Key, *Changing);
                    }
                    ++Requests;
                    Scope.Cancel();
                    return;
                }
                // A native update from any other path takes precedence and uses the current filter.
                if (ActiveBatch && ActiveBatch->Component == Key) ActiveBatch->UnappliedRequests = 0;
                if (!Pending.IsEmpty()) Pending.Remove(Key);
            });
    }

    void Hold(AFactoryLiveMobLedger* Ledger) { HoldingLedger = Ledger; }

    void Drain(UWorld* World, bool bPermitRebuild = true)
    {
        HoldingLedger.Reset();
        if (!bPermitRebuild || Order.IsEmpty()) return;
        const double Deadline = FPlatformTime::Seconds() + 0.001;
        for (int32 Scanned = 0; Next < Order.Num() && Scanned < 96 && FPlatformTime::Seconds() < Deadline; ++Scanned)
        {
            const FKey Key = Order[Next++];
            FBefore Before;
            if (!Pending.RemoveAndCopyValue(Key, Before)) continue;
            auto* Component = Key.Get();
            if (!IsValid(Component) || !Component->IsRegistered() || Component->GetWorld() != World ||
                Before.Id != Component->GetListenerId()) continue;
            auto* Controller = Cast<AFGCreatureController>(Component->GetOwner());
            if (Controller && Before.Pawn.Get() == Controller->GetPawn() && Before.Team == Component->GetTeamIdentifier() &&
                Before.Channels == Component->GetPerceptionFilter().GetAcceptedChannelsMask())
            {
                ++Reverted;
                continue;
            }
            const double Start = FPlatformTime::Seconds();
            Component->RequestStimuliListenerUpdate();
            PeakRebuildMs = FMath::Max(PeakRebuildMs, (FPlatformTime::Seconds() - Start) * 1000.0);
            ++Rebuilt;
            break; // At most one native sight rebuild in a frame.
        }
        if (Next == Order.Num())
        {
            UE_LOG(LogTemp, Display, TEXT("FactoryLive respawn perception: %d refresh requests, %d final filters already matched, %d native rebuilds, peak rebuild %.2f ms"),
                Requests, Reverted, Rebuilt, PeakRebuildMs);
            Reset();
        }
    }

    void Reset()
    {
        HoldingLedger.Reset();
        Pending.Reset();
        Order.Reset();
        Next = Requests = Rebuilt = Reverted = 0;
        PeakRebuildMs = 0;
    }

    void Uninstall(UWorld* World)
    {
        if (World && !World->bIsTearingDown && !IsEngineExitRequested())
            while (!Order.IsEmpty()) Drain(World);
        Reset();
        UNSUBSCRIBE_METHOD(UAIPerceptionSystem::UpdateListener, ListenerHandle);
        UNSUBSCRIBE_METHOD(UAIPerceptionComponent::UpdatePerceptionAllowList, FilterHandle);
        UNSUBSCRIBE_METHOD(AFGCreatureController::SetEnabled, ControllerHandle);
    }
};
