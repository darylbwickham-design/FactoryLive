#include "FactoryLiveBrownout.h"

#include "Buildables/FGBuildableCircuitSwitch.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Subsystem/SubsystemActorManager.h"

AFactoryLiveBrownout::AFactoryLiveBrownout()
{
    ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer;
}

AFactoryLiveBrownout* AFactoryLiveBrownout::Get(UWorld* World)
{
    auto* Manager = World ? World->GetSubsystem<USubsystemActorManager>() : nullptr;
    return Manager ? Manager->GetSubsystemActor<AFactoryLiveBrownout>() : nullptr;
}

const TCHAR* AFactoryLiveBrownout::Start(const FString& Tag, int32 DurationSeconds)
{
    const FString WantedTag = Tag.TrimStartAndEnd();
    if (WantedTag.IsEmpty() || WantedTag.Len() > 64 || DurationSeconds < 1 || DurationSeconds > 30)
        return TEXT("invalid_brownout");

    UWorld* World = GetWorld();
    if (!World || World->bIsTearingDown || !HasAuthority() || !HasActorBegunPlay())
        return TEXT("switch_unavailable");
    if (IsActive()) return TEXT("already_active");

    AFGBuildableCircuitSwitch* Target = nullptr;
    for (TActorIterator<AFGBuildableCircuitSwitch> It(World); It; ++It)
    {
        auto* Switch = *It;
        if (!IsValid(Switch) || Switch->IsActorBeingDestroyed() ||
            !IFGBuildingTagInterface::Execute_HasBuildingTag(Switch) ||
            !IFGBuildingTagInterface::Execute_GetBuildingTag(Switch).TrimStartAndEnd().Equals(WantedTag, ESearchCase::IgnoreCase))
            continue;
        if (Target) return TEXT("ambiguous_switch_tag");
        Target = Switch;
    }

    if (!Target) return TEXT("switch_not_found");
    if (!Target->HasActorBegunPlay()) return TEXT("switch_unavailable");
    if (!Target->IsSwitchOn()) return TEXT("switch_off");
    if (!Target->IsSwitchConnected()) return TEXT("switch_disconnected");

    BrownoutSwitch = Target;
    Target->mOnIsSwitchOnChanged.AddUniqueDynamic(this, &ThisClass::OnSwitchChanged);
    Target->SetSwitchOn(false);
    if (!IsActive() || Target->IsSwitchOn())
    {
        Clear();
        return TEXT("switch_unavailable");
    }

    World->GetTimerManager().SetTimer(RestoreTimer, this, &ThisClass::Restore, static_cast<float>(DurationSeconds), false);
    return TEXT("applied");
}

bool AFactoryLiveBrownout::IsActive() const
{
    const auto* Target = BrownoutSwitch.Get();
    return IsValid(Target) && !Target->IsActorBeingDestroyed();
}

void AFactoryLiveBrownout::Restore()
{
    auto* Target = IsActive() ? BrownoutSwitch.Get() : nullptr;
    Clear();
    const UWorld* World = GetWorld();
    if (Target && World && !World->bIsTearingDown && !Target->IsSwitchOn())
        Target->SetSwitchOn(true);
}

void AFactoryLiveBrownout::Clear()
{
    if (auto* World = GetWorld()) World->GetTimerManager().ClearTimer(RestoreTimer);
    if (IsActive()) BrownoutSwitch->mOnIsSwitchOnChanged.RemoveDynamic(this, &ThisClass::OnSwitchChanged);
    BrownoutSwitch = nullptr;
}

void AFactoryLiveBrownout::OnSwitchChanged()
{
    // An operator can restore power early. Forget our ownership immediately so the
    // expiry cannot override a later manual decision to switch off again.
    if (IsActive() && BrownoutSwitch->IsSwitchOn()) Clear();
}

void AFactoryLiveBrownout::GatherDependencies_Implementation(TArray<UObject*>& Dependencies)
{
    if (IsActive() && IFGSaveInterface::Execute_ShouldSave(BrownoutSwitch.Get()))
        Dependencies.Add(BrownoutSwitch.Get());
}

void AFactoryLiveBrownout::ScheduleLoadRecovery()
{
    if (IsActive())
    {
        FTimerManager& Timers = GetWorldTimerManager();
        Timers.ClearTimer(RestoreTimer);
        RestoreTimer = Timers.SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &ThisClass::Restore));
    }
}

void AFactoryLiveBrownout::PostLoadGame_Implementation(int32 SaveVersion, int32 GameVersion)
{
    if (HasActorBegunPlay()) ScheduleLoadRecovery();
}

void AFactoryLiveBrownout::BeginPlay()
{
    Super::BeginPlay();
    ScheduleLoadRecovery();
}

void AFactoryLiveBrownout::EndPlay(EEndPlayReason::Type EndPlayReason)
{
    Restore();
    Super::EndPlay(EndPlayReason);
}
