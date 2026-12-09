#pragma once

#include "CoreMinimal.h"
#include "FGSaveInterface.h"
#include "Module/GameWorldModule.h"
#include "Subsystem/ModSubsystem.h"
#include "UObject/ObjectKey.h"
#include "FactoryLiveCrowdAI.h"
#include "FactoryLiveGroupPerception.h"
#include "FactoryLiveMobLedger.generated.h"

class AFGCreature;
class AFGCrabHatcher;
class AFGFlyingBabyCrab;
class AFGCharacterPlayer;
class AFGSplinePath;
class AAIController;
class UBrainComponent;
class UAIPerceptionComponent;
class UAISense;
class USkeletalMeshComponent;

UENUM()
enum class EFactoryLiveMobState : uint8
{
    Alive,
    Killed,
    Missing,
    Despawned
};

USTRUCT()
struct FFactoryLiveMobRecord
{
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    FGuid Id;

    UPROPERTY(SaveGame)
    FString JobId;

    // One ID per successful base placement, shared with its multiplied copies.
    UPROPERTY(SaveGame)
    FGuid PerceptionGroupId;

    UPROPERTY(SaveGame)
    FName Species;

    // Only newly spawned, Factory Live-named native actors have this identity.
    UPROPERTY(SaveGame)
    FName PersistentActorName;

    UPROPERTY(SaveGame)
    EFactoryLiveMobState State = EFactoryLiveMobState::Alive;

    UPROPERTY(SaveGame)
    TObjectPtr<AFGCreature> Actor = nullptr;

    UPROPERTY(SaveGame)
    TObjectPtr<AFGCrabHatcher> Hatcher = nullptr;

    // The vanilla flying crab and manta do not implement FGSaveInterface.
    UPROPERTY(SaveGame)
    bool bManagedFlier = false;
    UPROPERTY(SaveGame)
    bool bStackCopy = false;
    UPROPERTY(SaveGame)
    FTransform FlightHome;
    UPROPERTY(SaveGame)
    FVector FlightPosition = FVector::ZeroVector;
    UPROPERTY(Transient)
    TObjectPtr<AActor> Flier = nullptr;
    UPROPERTY(Transient)
    TObjectPtr<AFGSplinePath> FlightRoute = nullptr;

    AActor* GetActor() const;
    int32 CrowdSlot = INDEX_NONE;
    int32 HatcherCheckSlot = INDEX_NONE;

};

UCLASS()
class AFactoryLiveMobLedger final : public AModSubsystem, public IFGSaveInterface
{
    GENERATED_BODY()

public:
    AFactoryLiveMobLedger();
    static AFactoryLiveMobLedger* Get(UWorld* World);

    static FName MakeSavedActorName(const FGuid& Id);
    bool Track(AFGCreature& Creature, const FGuid& Id, FName SpawnName, FName Species, const FString& JobId,
        const FGuid& PerceptionGroupId, bool bDeferAI);
    bool ShouldDeferCreatureAI(FName Species) const;
    bool Track(AFGCrabHatcher& Hatcher, const FGuid& Id, FName SpawnName, FName Species, const FString& JobId, bool bStackCopy);
    void TrackFlier(AActor& Actor, AFGSplinePath* Route, const FTransform& Home, FName Species, const FString& JobId);
    FName NextFlierToRestore() const;
    void RestoreNextFlier(UClass* Class, AFGCharacterPlayer& Player);
    static int32 GetCreatureCost(FName Species);
    int32 GetLivingCost() const { return LivingCost; }
    int32 GetLivingHatchers() const { return LivingHatchers; }
    int32 GetOccupiedCost();
    int32 GetSpawnedCount() const { return Records.Num(); }
    int32 GetAliveCount() const { return Records.Num() - KilledCount - MissingCount - DespawnedCount; }
    int32 GetKilledCount() const { return KilledCount; }
    int32 GetDespawnedCount() const { return DespawnedCount; }
    void TrackHatchling(AFGCrabHatcher& Parent, AFGFlyingBabyCrab& Hatchling);
    void CheckHatcherDeaths();
    void BeginMobRecovery();
    void ProcessMobRecovery();
    bool IsRecoveringMobs() const { return bMobRecoveryPending; }
    int32 GetRecoveredMobCount() const { return RecoveryRemoved; }
    int32 GetRecoveryFailureCount() const { return RecoveryFailed; }
    uint64 GetHostileDeaths() const { return HostileDeaths; }
    bool IsTrackedHostile(AActor* Actor) const
    {
        const int32* Index = Actor ? Living.Find(TObjectKey<AActor>(Actor)) : nullptr;
        return Index && IsHostileSpecies(Records[*Index].Species);
    }
    int32 GetMissingCount() const { return MissingCount; }
    void ApplyPendingVisibility();
    bool PaceRespawnCrowd(bool bHold, double Now, AFGCharacterPlayer* DeadPioneer);
    void ProcessAIChunks(AFGCharacterPlayer& Player, bool bEnabled);
    void ProcessGroupPerception() { GroupPerception.Process(); }
    void PrintHistory(FOutputDevice& Output, int32 Offset) const;

    void GatherDependencies_Implementation(TArray<UObject*>& Dependencies) override;
    void PreSaveGame_Implementation(int32 SaveVersion, int32 GameVersion) override;
    bool NeedTransform_Implementation() override { return false; }
    bool ShouldSave_Implementation() const override { return !Records.IsEmpty(); }

protected:
    void BeginPlay() override;
    void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    int32 AddRecord(const FGuid& Id, FName Species, const FString& JobId);
    void BindActor(AActor& Actor, int32 RecordIndex, bool bDeferAI = false);
    void FinishRecord(int32 RecordIndex, EFactoryLiveMobState State);
    void ObserveWorldActor(AActor* Actor);
    uint64 HostileDeaths = 0;
    FFactoryLiveGroupPerception GroupPerception;

    UFUNCTION()
    void OnFlyingCrabDamaged(AActor* Actor, float Damage, const UDamageType* Type,
        AController* InstigatorController, AActor* Causer);

    FDelegateHandle ActorSpawnHandle;
    TSet<TWeakObjectPtr<AActor>> PendingVisibility;
    float DrawDistanceScale = 1.0f;
    float LargeStingerMinimumDistance = 0.0f;

    UFUNCTION()
    void OnCreatureDied(AActor* Actor);

    UFUNCTION()
    void OnMobDestroyed(AActor* Actor);

    UPROPERTY(SaveGame)
    TArray<FFactoryLiveMobRecord> Records;

    // Continue removing the remaining records if an autosave is loaded mid-recovery.
    UPROPERTY(SaveGame)
    bool bMobRecoveryPending = false;

    int32 RecoveryRecordCursor = 0;
    int32 RecoveryCorpseCursor = 0;
    int32 RecoveringRecord = INDEX_NONE;
    int32 RecoveryRemoved = 0;
    int32 RecoveryExtras = 0;
    int32 RecoveryFailed = 0;
    TSet<TWeakObjectPtr<AFGFlyingBabyCrab>> Hatchlings;
    TArray<TWeakObjectPtr<AFGFlyingBabyCrab>> FailedHatchlingRemovals;

    struct FCorpse
    {
        TWeakObjectPtr<AActor> Actor;
        int32 Cost;
    };

    TMap<TObjectKey<AActor>, int32> Living;
    TArray<int32> HatcherDeathChecks;
    int32 HatcherCheckCursor = 0;
    TArray<int32> PendingFliers;
    TArray<FCorpse> Corpses;
    static bool IsHostileSpecies(FName Species);
    struct FRecoveryTick
    {
        TWeakObjectPtr<UObject> Owner;
        float Previous;
        float Applied;
    };
    TArray<FRecoveryTick> RecoveryTicks;
    TArray<TWeakObjectPtr<UBrainComponent>> RecoveryBrains;
    struct FCrowdActor
    {
        int32 RecordIndex = INDEX_NONE;
        bool bPaced = false;
        double NextWakeAttempt = 0.0;
        TWeakObjectPtr<AAIController> Controller;
        TWeakObjectPtr<UBrainComponent> PausedBrain;
        TWeakObjectPtr<UAIPerceptionComponent> Perception;
        TWeakObjectPtr<USkeletalMeshComponent> MeshWithForcedURO;
        TArray<TSubclassOf<UAISense>, TInlineAllocator<4>> MutedSenses;
        TArray<FRecoveryTick, TInlineAllocator<5>> PacedTicks;
    };
    void PaceCrowdActor(FCrowdActor& Entry, AFGCreature& Creature);
    void RestoreCrowdActor(FCrowdActor& Entry, bool bRestoreAI);
    TArray<FCrowdActor> CrowdActors;
    TSet<int32> ActiveCrowdRecords;
    TSet<int32> DesiredCrowdRecords;
    std::vector<FactoryLiveCrowdAI::FCandidate> CrowdCandidates;
    FVector CrowdScanOrigin = FVector::ZeroVector;
    int32 CrowdScanCursor = 0;
    int32 CrowdMaintenanceCursor = 0;
    bool bHasCrowdSelection = false;
    double NextCrowdScan = 0.0;
    int32 AIActiveLimit = 48;
    float AIActiveRadiusMeters = 70.0f;
    float AIChunkSizeMeters = 25.0f;
    bool bAIChunksEnabled = true;
    double NextAIChunkLog = 0.0;
    int32 RecoveryCursor = 0;
    bool bCrowdRecovery = false;
    TWeakObjectPtr<AFGCharacterPlayer> RecoveryTarget;
    double RecoveryStart = 0.0;
    double PreviousRecoveryTick = 0.0;
    double LongestRecoveryGap = 0.0;
    int32 RecoveryComponents = 0;
    int32 RecoveryCandidates = 0;
    int32 RecoveryDisabled = 0;
    int32 RecoveryAlreadySlow = 0;
    int32 RecoveryBrainsPaused = 0;
    int32 ReleasedTargets = 0;
    int32 AbortedPursuits = 0;
    double MaxRecoveryWorkMs = 0.0;
    int32 LivingCost = 0;
    int32 LivingHatchers = 0;
    int32 KilledCount = 0;
    int32 MissingCount = 0;
    int32 DespawnedCount = 0;
};

UCLASS()
class URootGameWorld_FactoryLive final : public UGameWorldModule
{
    GENERATED_BODY()

public:
    URootGameWorld_FactoryLive();
};
