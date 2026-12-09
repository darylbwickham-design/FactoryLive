#pragma once

#include "CoreMinimal.h"
#include "FGSaveInterface.h"
#include "Subsystem/ModSubsystem.h"
#include "TimerManager.h"
#include "FactoryLiveBrownout.generated.h"

class AFGBuildableCircuitSwitch;

UCLASS()
class AFactoryLiveBrownout final : public AModSubsystem, public IFGSaveInterface
{
    GENERATED_BODY()

public:
    AFactoryLiveBrownout();
    static AFactoryLiveBrownout* Get(UWorld* World);

    const TCHAR* Start(const FString& Tag, int32 DurationSeconds);
    bool IsActive() const;
    void Restore();

    void GatherDependencies_Implementation(TArray<UObject*>& Dependencies) override;
    void PostLoadGame_Implementation(int32 SaveVersion, int32 GameVersion) override;
    bool NeedTransform_Implementation() override { return false; }
    bool ShouldSave_Implementation() const override { return IsActive(); }

protected:
    void BeginPlay() override;
    void EndPlay(EEndPlayReason::Type EndPlayReason) override;

private:
    void ScheduleLoadRecovery();
    void Clear();

    UFUNCTION()
    void OnSwitchChanged();

    // Only a switch opened by Factory Live is recorded. A mid-brownout save restores
    // this exact switch after the world starts, even if the bridge is offline.
    UPROPERTY(SaveGame)
    TObjectPtr<AFGBuildableCircuitSwitch> BrownoutSwitch;

    FTimerHandle RestoreTimer;
};
