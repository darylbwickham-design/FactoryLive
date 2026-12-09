#pragma once

#include "CoreMinimal.h"

class APawn;
class UNiagaraComponent;
struct FStreamableHandle;
class UWorld;

enum class EFactoryLiveSalutePalette : uint8 { Sweet, Fancy, Sparkly };

struct FFactoryLiveSaluteCue
{
    double Time;
    double Across;
    double Height;
    EFactoryLiveSalutePalette Palette;
    double Scale;
};

class FFactoryLiveSalute
{
public:
    static constexpr int32 MaxQueued = 25;

    void PrepareAssets();
    bool IsAvailable() const;
    bool SupportsShows() const;
    bool Queue(const FString& Show, int32 Count);
    bool Tick(UWorld& World, APawn& Player, double Now);
    void Clear();

    int32 GetPending() const { return Pending; }
    int32 GetHeld() const { return bHolding ? Shows[0].Count : 0; }

private:
    struct FQueuedShow
    {
        const TCHAR* Name = TEXT("mixed");
        const FFactoryLiveSaluteCue* Cues = nullptr;
        int32 Count = 0;

        FFactoryLiveSaluteCue CueAt(int32 Index) const;
    };

    struct FStage
    {
        FVector View = FVector::ZeroVector;
        FRotator Facing = FRotator::ZeroRotator;
        double Elevation = 0.0;

        FVector PositionFor(const FFactoryLiveSaluteCue& Cue) const;
        bool HasMeaningfulViewChange(const FVector& OtherView, const FRotator& OtherFacing) const;
    };

    enum class EPhase : uint8
    {
        ChooseStage,
        CheckPositions,
        PrepareComponents,
        Play,
    };

    UNiagaraComponent* PrepareCue(UWorld& World, const FQueuedShow& Show, int32 Index) const;
    void StepPreflight(UWorld& World, APawn& Player, const FQueuedShow& Show, double Now);
    void PlayCue(UWorld& World, const FQueuedShow& Show, double Now);
    void HoldShow(const FQueuedShow& Show, double Now);
    void DestroyPrepared();

    TSharedPtr<FStreamableHandle> Assets;
    TArray<FQueuedShow, TInlineAllocator<MaxQueued>> Shows;
    TArray<TWeakObjectPtr<UNiagaraComponent>, TInlineAllocator<MaxQueued>> Prepared;
    FStage Stage;
    EPhase Phase = EPhase::ChooseStage;
    double NextStep = 0.0;
    int32 Pending = 0;
    int32 NextCue = 0;
    int32 StageHeightIndex = 0;
    bool bHolding = false;
};
