#include "FactoryLiveMobLedger.h"
#include "FactoryLiveBackpack.h"
#include "FactoryLiveBrownout.h"
#include "FactoryLiveVisibility.h"
#include "FactoryLiveFliers.h"
#include "FGSplinePath.h"

#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "AIController.h"
#include "AI/FGCreatureController.h"
#include "FGCharacterPlayer.h"
#include "Navigation/PathFollowingComponent.h"
#include "BrainComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense.h"
#include "Perception/AISenseConfig.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Creature/FGCreature.h"
#include "Creature/Enemy/FGCrabHatcher.h"
#include "Creature/Enemy/FGEnemy.h"
#include "Creature/Enemy/FGFlyingBabyCrab.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGHealthComponent.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/OutputDevice.h"
#include "Misc/StringBuilder.h"
#include "Subsystem/SubsystemActorManager.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFactoryLiveMobs, Log, All);

namespace
{
    FTickFunction* RecoveryTickFor(UObject* Owner)
    {
        if (auto* Actor = Cast<AActor>(Owner)) return &Actor->PrimaryActorTick;
        if (auto* Component = Cast<UActorComponent>(Owner)) return &Component->PrimaryComponentTick;
        return nullptr;
    }

    const TCHAR* StateName(EFactoryLiveMobState State)
    {
        switch (State)
        {
        case EFactoryLiveMobState::Alive: return TEXT("alive");
        case EFactoryLiveMobState::Killed: return TEXT("killed");
        case EFactoryLiveMobState::Missing: return TEXT("missing");
        case EFactoryLiveMobState::Despawned: return TEXT("despawned");
        }
        return TEXT("unknown");
    }

    bool IsDead(const AFGCrabHatcher& Hatcher)
    {
        return Hatcher.mCurrentHealth <= 0.0f;
    }

    bool IsDead(const AActor& Actor)
    {
        if (const AFGCreature* Creature = Cast<AFGCreature>(&Actor))
        {
            const UFGHealthComponent* Health = Creature->GetHealthComponent();
            return Health && Health->IsDead();
        }
        const AFGCrabHatcher* Hatcher = Cast<AFGCrabHatcher>(&Actor);
        return Hatcher && IsDead(*Hatcher);
    }

    void RetireKilledActor(AActor& Actor, float Lifetime)
    {
        Actor.SetFlags(RF_Transient);
        if (auto* Creature = Cast<AFGCreature>(&Actor)) Creature->SetIsPersistent(false);
        if (Lifetime > 0.0f && (Actor.GetLifeSpan() <= 0.0f || Actor.GetLifeSpan() > Lifetime))
            Actor.SetLifeSpan(Lifetime);
    }

    bool IsLargeStinger(const AActor& Actor)
    {
        static const FName AdultClass(TEXT("Char_Stinger_C"));
        static const FName EliteClass(TEXT("Char_EliteStinger_C"));
        const UClass* CreatureClass = AFGCreature::StaticClass();
        if (!Actor.IsA(CreatureClass)) return false;
        for (const UClass* Type = Actor.GetClass(); Type && Type != CreatureClass; Type = Type->GetSuperClass())
        {
            if (Type->GetFName() == AdultClass || Type->GetFName() == EliteClass) return true;
        }
        return false;
    }
}

AActor* FFactoryLiveMobRecord::GetActor() const
{
    if (Hatcher) return Hatcher.Get();
    if (bManagedFlier) return Flier.Get();
    return Actor.Get();
}

URootGameWorld_FactoryLive::URootGameWorld_FactoryLive()
{
    bRootModule = true;
    ModSubsystems.Add(AFactoryLiveMobLedger::StaticClass());
    ModSubsystems.Add(AFactoryLiveBackpack::StaticClass());
    ModSubsystems.Add(AFactoryLiveBrownout::StaticClass());
}

AFactoryLiveMobLedger::AFactoryLiveMobLedger()
{
    ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer;
}

AFactoryLiveMobLedger* AFactoryLiveMobLedger::Get(UWorld* World)
{
    auto* Manager = World ? World->GetSubsystem<USubsystemActorManager>() : nullptr;
    return Manager ? Manager->GetSubsystemActor<AFactoryLiveMobLedger>() : nullptr;
}

void AFactoryLiveMobLedger::BeginPlay()
{
    Super::BeginPlay();
    UWorld* World = GetWorld();
    if (World && World->GetNetMode() != NM_DedicatedServer)
    {
        float Scale = FactoryLiveVisibility::DefaultScale;
        float LargeStingerMeters = FactoryLiveVisibility::DefaultStingerMinimumMeters;
        GConfig->GetFloat(TEXT("FactoryLive"), TEXT("CreatureDrawDistanceScale"), Scale, GGameIni);
        GConfig->GetFloat(TEXT("FactoryLive"), TEXT("BigStingerMinDrawDistanceMeters"), LargeStingerMeters, GGameIni);
        DrawDistanceScale = FMath::IsFinite(Scale) ? FMath::Clamp(Scale, 1.0f, 3.0f) : FactoryLiveVisibility::DefaultScale;
        GConfig->GetBool(TEXT("FactoryLive"), TEXT("AIChunksEnabled"), bAIChunksEnabled, GGameIni);
        GConfig->GetInt(TEXT("FactoryLive"), TEXT("AIActiveLimit"), AIActiveLimit, GGameIni);
        GConfig->GetFloat(TEXT("FactoryLive"), TEXT("AIActiveRadiusMeters"), AIActiveRadiusMeters, GGameIni);
        GConfig->GetFloat(TEXT("FactoryLive"), TEXT("AIChunkSizeMeters"), AIChunkSizeMeters, GGameIni);
        AIActiveLimit = FMath::Clamp(AIActiveLimit, 8, 192);
        AIActiveRadiusMeters = FMath::IsFinite(AIActiveRadiusMeters) ? FMath::Clamp(AIActiveRadiusMeters, 10.0f, 200.0f) : 70.0f;
        AIChunkSizeMeters = FMath::IsFinite(AIChunkSizeMeters) ? FMath::Clamp(AIChunkSizeMeters, 5.0f, 200.0f) : 25.0f;
        CrowdCandidates.reserve(AIActiveLimit);
        LargeStingerMinimumDistance = (FMath::IsFinite(LargeStingerMeters) ? FMath::Clamp(LargeStingerMeters, 0.0f, 1000.0f)
            : FactoryLiveVisibility::DefaultStingerMinimumMeters) * 100.0f;
        ActorSpawnHandle = World->AddOnActorSpawnedHandler(
            FOnActorSpawned::FDelegate::CreateUObject(this, &AFactoryLiveMobLedger::ObserveWorldActor));
        for (TActorIterator<AFGCreature> It(World); It; ++It) ObserveWorldActor(*It);
        for (TActorIterator<AFGCrabHatcher> It(World); It; ++It) ObserveWorldActor(*It);
        for (TActorIterator<AFGFlyingBabyCrab> It(World); It; ++It) ObserveWorldActor(*It);
    }

    int32 RetiredFromSave = 0;
    for (int32 Index = 0; Index < Records.Num(); ++Index)
    {
        FFactoryLiveMobRecord& Record = Records[Index];
        AActor* Actor = Record.GetActor();
        switch (Record.State)
        {
        case EFactoryLiveMobState::Alive:
            if (Record.bManagedFlier)
            {
                PendingFliers.Add(Index);
                LivingCost += GetCreatureCost(Record.Species);
                break;
            }
            if (!IsValid(Actor))
            {
                FinishRecord(Index, EFactoryLiveMobState::Missing);
            }
            else if (IsDead(*Actor))
            {
                FinishRecord(Index, EFactoryLiveMobState::Killed);
            }
            else
            {
                LivingCost += GetCreatureCost(Record.Species);
                BindActor(*Actor, Index);
                if (!bAIChunksEnabled && Record.PerceptionGroupId.IsValid() && Record.Actor)
                    GroupPerception.AddCreature(Record.PerceptionGroupId, *Record.Actor);
            }
            break;
        case EFactoryLiveMobState::Killed:
            // Native save enumeration can retain a dead actor independently of this record.
            // Names assigned by Factory Live uniquely identify the retired actor in this save.
            if (World && World->PersistentLevel && !Record.PersistentActorName.IsNone())
            {
                if (auto* Restored = FindObjectFast<AActor>(World->PersistentLevel, Record.PersistentActorName);
                    IsValid(Restored) && (Restored->IsA<AFGCreature>() || Restored->IsA<AFGCrabHatcher>()))
                {
                    Restored->OnDestroyed.RemoveDynamic(this, &AFactoryLiveMobLedger::OnMobDestroyed);
                    RetireKilledActor(*Restored, 0.01f);
                    ++RetiredFromSave;
                }
            }
            ++KilledCount;
            break;
        case EFactoryLiveMobState::Missing:
            ++MissingCount;
            break;
        case EFactoryLiveMobState::Despawned:
            ++DespawnedCount;
            break;
        }
    }
    if (RetiredFromSave > 0)
        UE_LOG(LogFactoryLiveMobs, Display, TEXT("Retired %d previously killed Factory Live actors found in the save"), RetiredFromSave);
}

void AFactoryLiveMobLedger::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld(); World && !World->bIsTearingDown)
        for (FCrowdActor& Entry : CrowdActors) RestoreCrowdActor(Entry, true);
    GroupPerception.Reset();
    if (UWorld* World = GetWorld(); World && ActorSpawnHandle.IsValid())
        World->RemoveOnActorSpawnedHandler(ActorSpawnHandle);
    PendingVisibility.Reset();
    Super::EndPlay(EndPlayReason);
}

void AFactoryLiveMobLedger::PaceCrowdActor(FCrowdActor& Entry, AFGCreature& Creature)
{
    auto* AI = Cast<AAIController>(Creature.GetController());
    if (Entry.bPaced && Entry.Controller.Get() != AI) RestoreCrowdActor(Entry, true);
    if (!Entry.bPaced)
    {
        Entry.bPaced = true;
        Entry.Controller = AI;
        const float Phase = (Entry.RecordIndex % 11) * 0.006f;
        const auto Pace = [&](UObject* TickOwner, float Interval)
        {
            auto* Tick = RecoveryTickFor(TickOwner);
            if (!Tick || !Tick->IsTickFunctionRegistered() || Tick->TickInterval >= Interval) return;
            Entry.PacedTicks.Add({TickOwner, Tick->TickInterval, Interval});
            Tick->UpdateTickIntervalAndCoolDown(Interval);
        };
        Pace(&Creature, 0.12f + Phase);
        Pace(Creature.GetCharacterMovement(), 0.10f + Phase);
        if (auto* Mesh = Creature.GetMesh())
        {
            Pace(Mesh, 0.10f + Phase);
            if (!Mesh->bEnableUpdateRateOptimizations)
            {
                Mesh->bEnableUpdateRateOptimizations = true;
                Entry.MeshWithForcedURO = Mesh;
            }
        }
        if (IsValid(AI))
        {
            Pace(AI, 0.22f + Phase);
            Pace(AI->GetBrainComponent(), 0.22f + Phase);
            if (auto* Perception = AI->GetPerceptionComponent())
            {
                Entry.Perception = Perception;
                for (auto It = Perception->GetSensesConfigIterator(); It; ++It)
                {
                    if (!*It) continue;
                    const TSubclassOf<UAISense> Sense = (*It)->GetSenseImplementation();
                    if (Sense && Perception->IsSenseEnabled(Sense))
                    {
                        Perception->SetSenseEnabled(Sense, false);
                        Entry.MutedSenses.Add(Sense);
                    }
                }
            }
        }
    }
    if (IsValid(AI))
    {
        if (auto* Brain = AI->GetBrainComponent(); IsValid(Brain) && Brain->IsRunning() && !Brain->IsPaused())
        {
            Brain->PauseLogic(TEXT("FactoryLive crowd"));
            if (Brain->IsPaused()) Entry.PausedBrain = Brain;
        }
        if (const auto* Path = AI->GetPathFollowingComponent(); IsValid(Path) && Path->GetStatus() != EPathFollowingStatus::Idle)
            AI->StopMovement();
        if (auto* CreatureAI = Cast<AFGCreatureController>(AI); CreatureAI && CreatureAI->GetCurrentTarget())
            CreatureAI->SetCurrentTarget(nullptr);
    }
}

void AFactoryLiveMobLedger::RestoreCrowdActor(FCrowdActor& Entry, bool bRestoreAI)
{
    for (const FRecoveryTick& Saved : Entry.PacedTicks)
    {
        auto* Tick = RecoveryTickFor(Saved.Owner.Get());
        if (Tick && Tick->TickInterval == Saved.Applied) Tick->UpdateTickIntervalAndCoolDown(Saved.Previous);
    }
    Entry.PacedTicks.Reset();
    if (auto* Mesh = Entry.MeshWithForcedURO.Get()) Mesh->bEnableUpdateRateOptimizations = false;
    Entry.MeshWithForcedURO.Reset();
    if (bRestoreAI)
    {
        if (auto* Perception = Entry.Perception.Get())
            for (const TSubclassOf<UAISense>& Sense : Entry.MutedSenses)
                Perception->SetSenseEnabled(Sense, true);
        if (auto* Brain = Entry.PausedBrain.Get(); IsValid(Brain) && Brain->IsPaused())
            Brain->ResumeLogic(TEXT("FactoryLive crowd"));
    }
    Entry.MutedSenses.Reset();
    Entry.Controller.Reset();
    Entry.Perception.Reset();
    Entry.PausedBrain.Reset();
    Entry.bPaced = false;
}

void AFactoryLiveMobLedger::ProcessAIChunks(AFGCharacterPlayer& Player, bool bEnabled)
{
    if (CrowdActors.IsEmpty()) return;
    const double Now = FPlatformTime::Seconds();
    const double Deadline = Now + 0.001;
    constexpr int32 MaxWakePerFrame = 2;
    int32 Wakes = MaxWakePerFrame;
    int32 Changes = 8;
    const FVector Location = Player.GetActorLocation();
    const double ChunkSize = AIChunkSizeMeters * 100.0;
    const double Radius = AIActiveRadiusMeters * 100.0;
    const auto CandidateAt = [&](int32 Index, const FVector& Origin, FactoryLiveCrowdAI::FCandidate& Candidate)
    {
        const AFGCreature* Creature = Records[Index].Actor.Get();
        if (!IsValid(Creature)) return false;
        const FVector At = Creature->GetActorLocation();
        return FactoryLiveCrowdAI::TryCandidate(Index, At.X, At.Y, At.Z, Origin.X, Origin.Y, Origin.Z,
            ChunkSize, Radius, ActiveCrowdRecords.Contains(Index), Candidate);
    };
    const auto Wake = [&](FCrowdActor& Entry, AFGCreature& Creature)
    {
        if (Wakes <= 0 || Now < Entry.NextWakeAttempt) return;
        --Wakes;
        --Changes;
        if (!Creature.GetController())
        {
            Entry.NextWakeAttempt = Now + 1.0;
            Creature.SpawnDefaultController();
            if (!Creature.GetController()) return;
        }
        RestoreCrowdActor(Entry, true);
        ActiveCrowdRecords.Add(Entry.RecordIndex);
    };

    if (bEnabled)
    {
        // Use one origin per bounded scan and keep one best set across frames.
        if (CrowdScanCursor == 0) CrowdScanOrigin = Location;
        if (Now >= NextCrowdScan)
        {
            const double ScanDeadline = Now + 0.00045;
            for (int32 Scanned = 0; CrowdScanCursor < CrowdActors.Num() && Scanned < 384 &&
                 FPlatformTime::Seconds() < ScanDeadline; ++Scanned)
            {
                const int32 Index = CrowdActors[CrowdScanCursor++].RecordIndex;
                FactoryLiveCrowdAI::FCandidate Candidate;
                if (CandidateAt(Index, CrowdScanOrigin, Candidate))
                    FactoryLiveCrowdAI::KeepClosest(CrowdCandidates, Candidate, AIActiveLimit);
            }
            if (CrowdScanCursor >= CrowdActors.Num())
            {
                DesiredCrowdRecords.Reset();
                for (const FactoryLiveCrowdAI::FCandidate& Candidate : CrowdCandidates)
                    if (Records[Candidate.Record].CrowdSlot != INDEX_NONE) DesiredCrowdRecords.Add(Candidate.Record);
                bHasCrowdSelection = true;
                CrowdCandidates.clear();
                CrowdScanCursor = 0;
                NextCrowdScan = Now + 0.20;
            }
        }
        if (bHasCrowdSelection)
        {
            // Retire existing slots before handing them to closer creatures.
            for (auto It = ActiveCrowdRecords.CreateIterator(); It && Changes > 0 && FPlatformTime::Seconds() < Deadline; ++It)
            {
                if (DesiredCrowdRecords.Contains(*It)) continue;
                auto& Record = Records[*It];
                --Changes;
                It.RemoveCurrent();
                if (auto* Creature = Record.Actor.Get(); IsValid(Creature))
                    PaceCrowdActor(CrowdActors[Record.CrowdSlot], *Creature);
            }
            for (int32 Index : DesiredCrowdRecords)
            {
                if (Wakes <= 0 || Changes <= 0 || ActiveCrowdRecords.Num() >= AIActiveLimit || FPlatformTime::Seconds() >= Deadline) break;
                if (ActiveCrowdRecords.Contains(Index)) continue;
                FFactoryLiveMobRecord& Record = Records[Index];
                FactoryLiveCrowdAI::FCandidate Candidate;
                if (Record.CrowdSlot != INDEX_NONE && CandidateAt(Index, Location, Candidate))
                    Wake(CrowdActors[Record.CrowdSlot], *Record.Actor);
            }
        }
        if (Now >= NextAIChunkLog)
        {
            UE_LOG(LogFactoryLiveMobs, Display, TEXT("Crowd AI: %d full AI (limit %d), %d tracked ground hostiles, %d tracked mobs; chunk %.0fm, radius %.0fm"),
                ActiveCrowdRecords.Num(), AIActiveLimit, CrowdActors.Num(), GetAliveCount(), AIChunkSizeMeters, AIActiveRadiusMeters);
            NextAIChunkLog = Now + 30.0;
        }
    }
    else
    {
        bHasCrowdSelection = false;
        DesiredCrowdRecords.Reset();
        CrowdCandidates.clear();
        CrowdScanCursor = 0;
        NextCrowdScan = 0.0;
    }

    // Park new overflow promptly and recheck parked controllers that the game may have enabled.
    for (int32 Scanned = 0; Scanned < FMath::Min(128, CrowdActors.Num()) &&
         Changes > 0 && FPlatformTime::Seconds() < Deadline; ++Scanned)
    {
        if (CrowdMaintenanceCursor >= CrowdActors.Num()) CrowdMaintenanceCursor = 0;
        FCrowdActor& Entry = CrowdActors[CrowdMaintenanceCursor++];
        if (ActiveCrowdRecords.Contains(Entry.RecordIndex)) continue;
        auto* Creature = Records[Entry.RecordIndex].Actor.Get();
        if (!IsValid(Creature)) continue;
        if (!bEnabled)
        {
            if (Wakes <= 0) break;
            Wake(Entry, *Creature);
        }
        else
        {
            if (!Entry.bPaced || Creature->GetController()) --Changes;
            PaceCrowdActor(Entry, *Creature);
        }
    }
}

void AFactoryLiveMobLedger::ObserveWorldActor(AActor* Actor)
{
    if (!IsValid(Actor)) return;
    if (auto* Enemy = Cast<AFGEnemy>(Actor))
    {
        if (auto* Health = Enemy->GetHealthComponent())
            Health->DeathDelegate.AddUniqueDynamic(this, &AFactoryLiveMobLedger::OnCreatureDied);
    }
    else if (Actor->IsA<AFGCrabHatcher>())
        Actor->OnDestroyed.AddUniqueDynamic(this, &AFactoryLiveMobLedger::OnMobDestroyed);
    else if (Actor->IsA<AFGFlyingBabyCrab>())
        Actor->OnTakeAnyDamage.AddUniqueDynamic(this, &AFactoryLiveMobLedger::OnFlyingCrabDamaged);
    if (DrawDistanceScale > 1.0f && IsLargeStinger(*Actor)) PendingVisibility.Add(Actor);
}

void AFactoryLiveMobLedger::OnFlyingCrabDamaged(AActor* Actor, float Damage, const UDamageType*,
    AController*, AActor*)
{
    if (Damage <= 0 || !Actor || !GetWorld()) return;
    // The native baby crab handles damage by exploding. Check after its own damage callback.
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
        [this, Crab = TWeakObjectPtr<AActor>(Actor)] { if (!Crab.IsValid()) ++HostileDeaths; }));
}

// Spread component changes across frames so entering or leaving recovery never
// requires a full pass over a large save's creature history in one tick.
bool AFactoryLiveMobLedger::PaceRespawnCrowd(bool bHold, double Now, AFGCharacterPlayer* DeadPioneer)
{
    if (!bHold && !bCrowdRecovery && RecoveryTicks.IsEmpty() && RecoveryBrains.IsEmpty()) return false;
    if (bHold && !bCrowdRecovery)
    {
        if (RecoveryTicks.IsEmpty() && RecoveryBrains.IsEmpty())
        {
            RecoveryStart = Now;
            PreviousRecoveryTick = Now;
            LongestRecoveryGap = 0.0;
            RecoveryComponents = 0;
            RecoveryCandidates = RecoveryDisabled = RecoveryAlreadySlow = 0;
            RecoveryBrainsPaused = 0;
            ReleasedTargets = AbortedPursuits = 0;
            MaxRecoveryWorkMs = 0.0;
        }
        bCrowdRecovery = true;
        RecoveryCursor = Records.Num();
        UE_LOG(LogFactoryLiveMobs, Display, TEXT("Respawn pacing started: %d tracked alive"), GetAliveCount());
    }
    LongestRecoveryGap = FMath::Max(LongestRecoveryGap, Now - PreviousRecoveryTick);
    PreviousRecoveryTick = Now;
    const double WorkStart = FPlatformTime::Seconds();
    const double Deadline = WorkStart + 0.001;
    if (bHold)
    {
        const bool bReleasePioneer = IsValid(DeadPioneer) && DeadPioneer->GetHealthComponent() &&
            DeadPioneer->GetHealthComponent()->IsDead();
        if (bReleasePioneer && RecoveryTarget.Get() != DeadPioneer)
        {
            RecoveryTarget = DeadPioneer;
            RecoveryCursor = Records.Num();
        }
        for (int32 Budget = 96; RecoveryCursor > 0 && Budget > 0 && FPlatformTime::Seconds() < Deadline; --Budget)
        {
            const auto& Record = Records[--RecoveryCursor];
            if (Record.State != EFactoryLiveMobState::Alive) continue;
            if (Record.CrowdSlot != INDEX_NONE && CrowdActors[Record.CrowdSlot].bPaced) continue;
            if (!IsHostileSpecies(Record.Species)) continue;
            AActor* Actor = Record.GetActor();
            if (!IsValid(Actor)) continue;
            ++RecoveryCandidates;
            // Keep creature work light while the HUD and player respawn. Vary
            // intervals so the crowd does not tick in lockstep.
            const float Interval = 0.50f + (RecoveryCursor % 17) * 0.019f;
            auto Pace = [&](UObject* TickOwner)
            {
                if (!IsValid(TickOwner)) return;
                auto* Tick = RecoveryTickFor(TickOwner);
                if (!Tick || !Tick->IsTickFunctionRegistered() || !Tick->IsTickFunctionEnabled())
                {
                    ++RecoveryDisabled;
                    return;
                }
                if (Tick->TickInterval >= Interval)
                {
                    ++RecoveryAlreadySlow;
                    return;
                }
                RecoveryTicks.Add({TickOwner, Tick->TickInterval, Interval});
                Tick->UpdateTickIntervalAndCoolDown(Interval);
                ++RecoveryComponents;
            };
            Pace(Actor);
            if (AFGCreature* Creature = Cast<AFGCreature>(Actor))
            {
                Pace(Creature->GetMesh());
                Pace(Creature->GetCharacterMovement());
                if (auto* AI = Cast<AAIController>(Creature->GetController()))
                {
                    Pace(AI);
                    UBrainComponent* Brain = AI->GetBrainComponent();
                    if (IsValid(Brain) && Brain->IsRunning() && !Brain->IsPaused())
                    {
                        Brain->PauseLogic(TEXT("FactoryLive respawn"));
                        if (Brain->IsPaused())
                        {
                            RecoveryBrains.Add(Brain);
                            ++RecoveryBrainsPaused;
                        }
                    }
                    Pace(Brain);
                    // Pausing a brain leaves its native path-following request alive.
                    // Unwind pursuit of this specific pawn before the controller switches.
                    if (bReleasePioneer)
                    {
                        UPathFollowingComponent* Path = AI->GetPathFollowingComponent();
                        if (IsValid(Path) && Path->GetStatus() != EPathFollowingStatus::Idle && Path->GetMoveGoal() == DeadPioneer)
                        {
                            AI->StopMovement();
                            ++AbortedPursuits;
                        }
                        auto* EnemyAI = Cast<AFGCreatureController>(AI);
                        if (IsValid(EnemyAI) && EnemyAI->GetCurrentTarget() == DeadPioneer)
                        {
                            EnemyAI->SetCurrentTarget(nullptr);
                            ++ReleasedTargets;
                        }
                    }
                }
            }
            else if (auto* Crab = Cast<AFGFlyingBabyCrab>(Actor))
            {
                Pace(Crab->GetProjectileMovementComp());
            }
        }
        MaxRecoveryWorkMs = FMath::Max(MaxRecoveryWorkMs, (FPlatformTime::Seconds() - WorkStart) * 1000.0);
        return true;
    }
    bCrowdRecovery = false;
    RecoveryTarget.Reset();
    // Restore the crowd gradually so a large group does not resume together.
    for (int32 Budget = 8; !RecoveryTicks.IsEmpty() && Budget > 0 && FPlatformTime::Seconds() < Deadline; --Budget)
    {
        const auto Saved = RecoveryTicks.Pop(EAllowShrinking::No);
        auto* Tick = RecoveryTickFor(Saved.Owner.Get());
        if (Tick && Tick->TickInterval == Saved.Applied)
            Tick->UpdateTickIntervalAndCoolDown(Saved.Previous);
    }
    for (int32 Budget = 8; RecoveryTicks.IsEmpty() && !RecoveryBrains.IsEmpty() && Budget > 0 && FPlatformTime::Seconds() < Deadline; --Budget)
    {
        UBrainComponent* Brain = RecoveryBrains.Pop(EAllowShrinking::No).Get();
        if (IsValid(Brain) && Brain->IsPaused()) Brain->ResumeLogic(TEXT("FactoryLive respawn"));
    }
    MaxRecoveryWorkMs = FMath::Max(MaxRecoveryWorkMs, (FPlatformTime::Seconds() - WorkStart) * 1000.0);
    if (!RecoveryTicks.IsEmpty() || !RecoveryBrains.IsEmpty()) return true;
    UE_LOG(LogFactoryLiveMobs, Display, TEXT("Respawn pacing completed: %d ticks slowed over %d hostile actors; %d inactive, %d already slow; %d AI brains paused; %d dead-pioneer targets released, %d pursuits stopped; %.2fs elapsed, longest tick gap %.3fs, max pacing work %.2fms, %d records unscanned"),
        RecoveryComponents, RecoveryCandidates, RecoveryDisabled, RecoveryAlreadySlow, RecoveryBrainsPaused, ReleasedTargets, AbortedPursuits, Now - RecoveryStart, LongestRecoveryGap, MaxRecoveryWorkMs, RecoveryCursor);
    return false;
}

void AFactoryLiveMobLedger::ApplyPendingVisibility()
{
    constexpr int32 ActorsPerFrame = 4;
    int32 Checked = 0;
    for (auto It = PendingVisibility.CreateIterator(); It && Checked < ActorsPerFrame; ++It, ++Checked)
    {
        AActor* Actor = It->Get();
        if (Actor && !Actor->HasActorBegunPlay()) continue;
        It.RemoveCurrent();
        if (!IsValid(Actor) || IsDead(*Actor)) continue;

        const float Minimum = IsLargeStinger(*Actor) ? LargeStingerMinimumDistance : 0.0f;
        TInlineComponentArray<UMeshComponent*, 4> Meshes;
        Actor->GetComponents(Meshes);
        for (UMeshComponent* Mesh : Meshes)
        {
            const float Current = Mesh->CachedMaxDrawDistance;
            const float Distance = FactoryLiveVisibility::ExtendedDistance(Current, DrawDistanceScale, Minimum);
            if (Distance <= Current) continue;
            // Use the original effective cap, including any local cull-volume restriction.
            Mesh->bAllowCullDistanceVolume = false;
            Mesh->SetCullDistance(Distance);
            Mesh->SetCachedMaxDrawDistance(Distance);
        }
    }
}

bool AFactoryLiveMobLedger::ShouldDeferCreatureAI(FName Species) const
{
    return bAIChunksEnabled && IsHostileSpecies(Species) && ActiveCrowdRecords.Num() >= AIActiveLimit &&
        GetWorld() && GetWorld()->GetNumPlayerControllers() <= 1;
}

FName AFactoryLiveMobLedger::MakeSavedActorName(const FGuid& Id)
{
    TStringBuilder<64> Name;
    Name.Append(TEXT("FactoryLiveMob_"));
    Id.AppendString(Name, EGuidFormats::Digits);
    return FName(Name.ToString());
}

bool AFactoryLiveMobLedger::Track(AFGCreature& Creature, const FGuid& Id, FName SpawnName, FName Species, const FString& JobId,
    const FGuid& PerceptionGroupId, bool bDeferAI)
{
    if (!IsValid(&Creature) || !Creature.GetHealthComponent() || IsDead(Creature)) return false;

    Creature.SetIsPersistent(true);
    if (!IFGSaveInterface::Execute_ShouldSave(&Creature))
    {
        UE_LOG(LogFactoryLiveMobs, Error, TEXT("%s could not be registered as a saveable creature"), *Species.ToString());
        return false;
    }

    const int32 Index = AddRecord(Id, Species, JobId);
    const FName ActorName = Creature.GetFName();
    if (ActorName == SpawnName) Records[Index].PersistentActorName = ActorName;
    Records[Index].Actor = &Creature;
    Records[Index].PerceptionGroupId = PerceptionGroupId;
    BindActor(Creature, Index, bDeferAI);
    if (!bAIChunksEnabled && PerceptionGroupId.IsValid()) GroupPerception.AddCreature(PerceptionGroupId, Creature);
    return true;
}

bool AFactoryLiveMobLedger::Track(AFGCrabHatcher& Hatcher, const FGuid& Id, FName SpawnName, FName Species,
    const FString& JobId, bool bStackCopy)
{
    if (!IsValid(&Hatcher) || IsDead(Hatcher) || !IFGSaveInterface::Execute_ShouldSave(&Hatcher))
    {
        UE_LOG(LogFactoryLiveMobs, Warning, TEXT("Hatcher could not be registered as a living, saveable actor"));
        return false;
    }
    const int32 Index = AddRecord(Id, Species, JobId);
    const FName ActorName = Hatcher.GetFName();
    if (ActorName == SpawnName) Records[Index].PersistentActorName = ActorName;
    Records[Index].bStackCopy = bStackCopy;
    Records[Index].Hatcher = &Hatcher;
    BindActor(Hatcher, Index);
    return true;
}

void AFactoryLiveMobLedger::TrackHatchling(AFGCrabHatcher& Parent, AFGFlyingBabyCrab& Hatchling)
{
    if (!Living.Contains(TObjectKey<AActor>(&Parent))) return;
    Hatchlings.Add(&Hatchling);
    Hatchling.OnDestroyed.AddUniqueDynamic(this, &AFactoryLiveMobLedger::OnMobDestroyed);
}

void AFactoryLiveMobLedger::CheckHatcherDeaths()
{
    // Hatchers have their own native health field and no creature death delegate.
    const int32 Visits = FMath::Min(64, HatcherDeathChecks.Num());
    for (int32 Checked = 0; Checked < Visits && !HatcherDeathChecks.IsEmpty(); ++Checked)
    {
        if (HatcherCheckCursor >= HatcherDeathChecks.Num()) HatcherCheckCursor = 0;
        const int32 Index = HatcherDeathChecks[HatcherCheckCursor];
        const AFGCrabHatcher* Hatcher = Records[Index].Hatcher.Get();
        if (IsValid(Hatcher) && IsDead(*Hatcher)) FinishRecord(Index, EFactoryLiveMobState::Killed);
        else ++HatcherCheckCursor;
    }
}

void AFactoryLiveMobLedger::BeginMobRecovery()
{
    if (bMobRecoveryPending) return;
    bMobRecoveryPending = true;
    RecoveryRecordCursor = RecoveryCorpseCursor = 0;
    RecoveryRemoved = RecoveryExtras = RecoveryFailed = 0;
}

void AFactoryLiveMobLedger::ProcessMobRecovery()
{
    if (!bMobRecoveryPending) return;
    const double Deadline = FPlatformTime::Seconds() + 0.002;
    int32 Scans = 128;
    int32 Destructions = 8;
    const auto HasBudget = [&] { return Scans > 0 && Destructions > 0 && FPlatformTime::Seconds() < Deadline; };

    while (RecoveryRecordCursor < Records.Num() && HasBudget())
    {
        const int32 Index = RecoveryRecordCursor++;
        --Scans;
        FFactoryLiveMobRecord& Record = Records[Index];
        if (Record.State != EFactoryLiveMobState::Alive) continue;
        if (AActor* Actor = Record.GetActor(); IsValid(Actor))
        {
            --Destructions;
            const auto* Pawn = Cast<APawn>(Actor);
            const TWeakObjectPtr<AAIController> AI(Pawn ? Cast<AAIController>(Pawn->GetController()) : nullptr);
            const TGuardValue<int32> Recovering(RecoveringRecord, Index);
            if (!Actor->Destroy())
            {
                ++RecoveryFailed;
                continue;
            }
            if (AAIController* Controller = AI.Get(); Controller && !Controller->GetPawn()) Controller->Destroy();
        }
        FinishRecord(Index, EFactoryLiveMobState::Despawned);
        ++RecoveryRemoved;
    }
    if (RecoveryRecordCursor < Records.Num()) return;
    PendingFliers.Reset();

    while (RecoveryCorpseCursor < Corpses.Num() && HasBudget())
    {
        --Scans;
        AActor* Actor = Corpses[RecoveryCorpseCursor].Actor.Get();
        if (Actor)
        {
            --Destructions;
            if (!Actor->Destroy())
            {
                ++RecoveryFailed;
                ++RecoveryCorpseCursor;
                continue;
            }
            ++RecoveryExtras;
        }
        Corpses.RemoveAtSwap(RecoveryCorpseCursor, EAllowShrinking::No);
    }
    if (RecoveryCorpseCursor < Corpses.Num()) return;

    // Deal with any hatchlings still alive after their tracked hatchers are gone.
    while (!Hatchlings.IsEmpty() && HasBudget())
    {
        --Scans;
        const auto WeakHatchling = *Hatchlings.CreateConstIterator();
        Hatchlings.Remove(WeakHatchling);
        if (auto* Hatchling = WeakHatchling.Get())
        {
            --Destructions;
            if (!Hatchling->Destroy())
            {
                FailedHatchlingRemovals.Add(WeakHatchling);
                ++RecoveryFailed;
            }
            else ++RecoveryExtras;
        }
    }
    if (!Hatchlings.IsEmpty()) return;
    for (const auto& WeakHatchling : FailedHatchlingRemovals)
        if (WeakHatchling.IsValid()) Hatchlings.Add(WeakHatchling);
    FailedHatchlingRemovals.Reset();
    bMobRecoveryPending = false;
    UE_LOG(LogFactoryLiveMobs, Display, TEXT("Mob recovery finished: %d tracked despawned, %d corpses or hatchlings removed, %d failures"),
        RecoveryRemoved, RecoveryExtras, RecoveryFailed);
}

void AFactoryLiveMobLedger::TrackFlier(AActor& Actor, AFGSplinePath* Route, const FTransform& Home,
    FName Species, const FString& JobId)
{
    const int32 Index = AddRecord(FGuid::NewGuid(), Species, JobId);
    auto& Record = Records[Index];
    Record.bManagedFlier = true;
    Record.FlightHome = Home;
    Record.FlightPosition = Actor.GetActorLocation();
    Record.Flier = &Actor;
    Record.FlightRoute = Route;
    BindActor(Actor, Index);
}

FName AFactoryLiveMobLedger::NextFlierToRestore() const
{
    return PendingFliers.IsEmpty() ? NAME_None : Records[PendingFliers.Last()].Species;
}

void AFactoryLiveMobLedger::RestoreNextFlier(UClass* Class, AFGCharacterPlayer& Player)
{
    if (PendingFliers.IsEmpty()) return;
    const int32 Index = PendingFliers.Pop(EAllowShrinking::No);
    auto& Record = Records[Index];
    AFGSplinePath* Route = nullptr;
    Record.Flier = FactoryLiveFliers::Spawn(*GetWorld(), Class, Record.FlightHome, Record.FlightPosition, Player, Route);
    if (IsValid(Record.Flier))
    {
        Record.FlightRoute = Route;
        BindActor(*Record.Flier, Index);
    }
    else
    {
        FinishRecord(Index, EFactoryLiveMobState::Missing);
    }
}

int32 AFactoryLiveMobLedger::AddRecord(const FGuid& Id, FName Species, const FString& JobId)
{
    const int32 Index = Records.AddDefaulted();
    FFactoryLiveMobRecord& Record = Records[Index];
    Record.Id = Id;
    Record.JobId = JobId;
    Record.Species = Species;
    LivingCost += GetCreatureCost(Species);
    UE_LOG(LogFactoryLiveMobs, Display, TEXT("Spawned %s %s (job %s)"),
        *Species.ToString(), *Record.Id.ToString(), *JobId);
    return Index;
}

void AFactoryLiveMobLedger::BindActor(AActor& Actor, int32 RecordIndex, bool bDeferAI)
{
    Living.Add(TObjectKey<AActor>(&Actor), RecordIndex);
    if (DrawDistanceScale > 1.0f) PendingVisibility.Add(&Actor);
    auto& Record = Records[RecordIndex];
    if (Record.Hatcher)
    {
        Record.HatcherCheckSlot = HatcherDeathChecks.Add(RecordIndex);
        if (!Record.bStackCopy) ++LivingHatchers;
    }
    if (AFGCreature* Creature = Cast<AFGCreature>(&Actor))
    {
        if (bAIChunksEnabled && IsHostileSpecies(Record.Species))
        {
            Record.CrowdSlot = CrowdActors.Num();
            FCrowdActor& Entry = CrowdActors.AddDefaulted_GetRef();
            Entry.RecordIndex = RecordIndex;
            if (bDeferAI) PaceCrowdActor(Entry, *Creature);
            else ActiveCrowdRecords.Add(RecordIndex);
        }
        if (UFGHealthComponent* Health = Creature->GetHealthComponent())
        {
            Health->DeathDelegate.AddUniqueDynamic(this, &AFactoryLiveMobLedger::OnCreatureDied);
        }
    }
    Actor.OnDestroyed.AddUniqueDynamic(this, &AFactoryLiveMobLedger::OnMobDestroyed);
}

void AFactoryLiveMobLedger::FinishRecord(int32 RecordIndex, EFactoryLiveMobState State)
{
    FFactoryLiveMobRecord& Record = Records[RecordIndex];
    if (Record.State != EFactoryLiveMobState::Alive) return;

    AActor* Actor = Record.GetActor();
    if (Record.HatcherCheckSlot != INDEX_NONE)
    {
        const int32 Slot = Record.HatcherCheckSlot;
        HatcherDeathChecks.RemoveAtSwap(Slot, EAllowShrinking::No);
        if (HatcherDeathChecks.IsValidIndex(Slot)) Records[HatcherDeathChecks[Slot]].HatcherCheckSlot = Slot;
        Record.HatcherCheckSlot = INDEX_NONE;
    }
    if (Record.CrowdSlot != INDEX_NONE)
    {
        const int32 Slot = Record.CrowdSlot;
        // Restore animation for corpses. Its native death path owns the AI shutdown.
        RestoreCrowdActor(CrowdActors[Slot], false);
        CrowdActors.RemoveAtSwap(Slot, EAllowShrinking::No);
        if (CrowdActors.IsValidIndex(Slot)) Records[CrowdActors[Slot].RecordIndex].CrowdSlot = Slot;
        Record.CrowdSlot = INDEX_NONE;
        ActiveCrowdRecords.Remove(RecordIndex);
        DesiredCrowdRecords.Remove(RecordIndex);
    }
    const int32 Cost = GetCreatureCost(Record.Species);
    const bool bWasBound = Actor && Living.Remove(TObjectKey<AActor>(Actor)) > 0;
    if (bWasBound || Record.bManagedFlier)
    {
        LivingCost -= Cost;
        if (Record.Hatcher && !Record.bStackCopy) --LivingHatchers;
    }
    Record.Actor = nullptr;
    Record.Hatcher = nullptr;
    Record.Flier = nullptr;
    if (IsValid(Record.FlightRoute)) Record.FlightRoute->Destroy();
    Record.FlightRoute = nullptr;
    Record.State = State;
    if (State == EFactoryLiveMobState::Killed)
    {
        ++KilledCount;
        static const TSet<FName> Wildlife = {
            TEXT("lizard-doggo"), TEXT("bean"), TEXT("flightless-bird"), TEXT("beetle"), TEXT("manta")
        };
        if (!Wildlife.Contains(Record.Species)) ++HostileDeaths;
        if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
        {
            // Give native effects and loot time to finish. Hatchers are otherwise eligible to regrow.
            const bool bHatcher = Actor->IsA<AFGCrabHatcher>();
            if (bHatcher) Actor->OnDestroyed.RemoveDynamic(this, &AFactoryLiveMobLedger::OnMobDestroyed);
            RetireKilledActor(*Actor, bHatcher ? 15.0f : 0.0f);
            Corpses.Add({Actor, Cost});
        }
    }
    else if (State == EFactoryLiveMobState::Missing)
    {
        ++MissingCount;
    }
    else
    {
        ++DespawnedCount;
        return; // Report mass despawns as a single recovery summary.
    }
    UE_LOG(LogFactoryLiveMobs, Verbose, TEXT("Mob %s %s %s (job %s)"),
        *Record.Id.ToString(), *Record.Species.ToString(), StateName(State), *Record.JobId);
}

void AFactoryLiveMobLedger::OnCreatureDied(AActor* Actor)
{
    const int32* Index = Living.Find(TObjectKey<AActor>(Actor));
    if (Index)
    {
        if (*Index != RecoveringRecord) FinishRecord(*Index, EFactoryLiveMobState::Killed);
    }
    else if (Actor && Actor->IsA<AFGEnemy>()) ++HostileDeaths;
}

void AFactoryLiveMobLedger::OnMobDestroyed(AActor* Actor)
{
    if (!GetWorld() || GetWorld()->bIsTearingDown) return;
    if (auto* Hatchling = Cast<AFGFlyingBabyCrab>(Actor)) Hatchlings.Remove(TWeakObjectPtr<AFGFlyingBabyCrab>(Hatchling));
    const int32* Index = Living.Find(TObjectKey<AActor>(Actor));
    if (Index)
    {
        if (*Index != RecoveringRecord)
            FinishRecord(*Index, IsDead(*Actor) ? EFactoryLiveMobState::Killed : EFactoryLiveMobState::Missing);
    }
    else if (Actor && Actor->IsA<AFGCrabHatcher>() && IsDead(*Actor)) ++HostileDeaths;
}

int32 AFactoryLiveMobLedger::GetCreatureCost(FName Species)
{
    static const TMap<FName, int32> Costs = {
        {FName(TEXT("alpha-hog")), 3}, {FName(TEXT("jetpack-hog")), 3},
        {FName(TEXT("cliff-hog")), 4}, {FName(TEXT("nuclear-hog")), 6},
        {FName(TEXT("stinger")), 2}, {FName(TEXT("big-stinger")), 4}, {FName(TEXT("elite-stinger")), 5},
        {FName(TEXT("spitter")), 2}, {FName(TEXT("spitter-red")), 2},
        {FName(TEXT("spitter-desert")), 2}, {FName(TEXT("spitter-aquatic")), 2},
        {FName(TEXT("alpha-spitter")), 4}, {FName(TEXT("alpha-spitter-red")), 4},
        {FName(TEXT("alpha-spitter-desert")), 4}, {FName(TEXT("alpha-spitter-aquatic")), 4},
        {FName(TEXT("crab-hatcher")), 12}, {FName(TEXT("elite-hatcher")), 12},
        {FName(TEXT("bean")), 6}, {FName(TEXT("manta")), 24}
    };
    const int32* Cost = Costs.Find(Species);
    return Cost ? *Cost : 1;
}

int32 AFactoryLiveMobLedger::GetOccupiedCost()
{
    int32 Cost = LivingCost;
    Corpses.RemoveAllSwap([&Cost](const FCorpse& Corpse)
    {
        if (!Corpse.Actor.IsValid()) return true;
        Cost += Corpse.Cost;
        return false;
    }, EAllowShrinking::No);
    return Cost;
}

void AFactoryLiveMobLedger::GatherDependencies_Implementation(TArray<UObject*>& Dependencies)
{
    for (const auto& Entry : Living)
    {
        AActor* Actor = Records[Entry.Value].GetActor();
        if (IsValid(Actor) && !IsDead(*Actor) && !Records[Entry.Value].bManagedFlier &&
            IFGSaveInterface::Execute_ShouldSave(Actor)) Dependencies.Add(Actor);
    }
}

void AFactoryLiveMobLedger::PreSaveGame_Implementation(int32 SaveVersion, int32 GameVersion)
{
    TArray<int32, TInlineAllocator<24>> DeadRecords;
    for (const auto& Entry : Living)
    {
        FFactoryLiveMobRecord& Record = Records[Entry.Value];
        const AActor* Actor = Record.GetActor();
        if (!IsValid(Actor)) continue;
        if (Record.bManagedFlier) Record.FlightPosition = Actor->GetActorLocation();
        if (IsDead(*Actor)) DeadRecords.Add(Entry.Value);
    }
    for (const int32 Index : DeadRecords) FinishRecord(Index, EFactoryLiveMobState::Killed);
}

void AFactoryLiveMobLedger::PrintHistory(FOutputDevice& Output, int32 Offset) const
{
    Output.Logf(TEXT("Factory Live mobs: %d spawned, %d alive, %d killed, %d missing, %d despawned"),
        GetSpawnedCount(), GetAliveCount(), GetKilledCount(), GetMissingCount(), GetDespawnedCount());
    for (int32 Index = Records.Num() - 1 - Offset, Shown = 0; Index >= 0 && Shown < 25; --Index, ++Shown)
    {
        const FFactoryLiveMobRecord& Record = Records[Index];
        Output.Logf(TEXT("%s  %s  %s  job %s"),
            *Record.Id.ToString(), *Record.Species.ToString(), StateName(Record.State), *Record.JobId);
    }
}
