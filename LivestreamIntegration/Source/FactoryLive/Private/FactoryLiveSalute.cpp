#include "FactoryLiveSalute.h"

#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogFactoryLiveSalute, Log, All);

namespace
{
    // These are the stock burst effects used by the three FICSMAS firework Blueprints.
    const FSoftObjectPath SaluteFireworks[] = {
        FSoftObjectPath(TEXT("/Game/FactoryGame/VFX/Misc/Event/Christmas/NS_Fireworks_01.NS_Fireworks_01")),
        FSoftObjectPath(TEXT("/Game/FactoryGame/VFX/Misc/Event/Christmas/NS_Fireworks_02.NS_Fireworks_02")),
        FSoftObjectPath(TEXT("/Game/FactoryGame/VFX/Misc/Event/Christmas/NS_Fireworks_03.NS_Fireworks_03"))
    };
    constexpr double StageDistanceCm = 8000.0;
    constexpr float RiseSeconds = 0.45f;
    constexpr double MixedInterval = 0.34;
    constexpr double BetweenShows = 0.65;
    constexpr double RetryInterval = 0.55;
    constexpr double PreflightStepInterval = 0.025;
    constexpr double ReaimDistanceCm = 1200.0;
    constexpr double ReaimYawDegrees = 15.0;
    constexpr double StageElevationsCm[] = {0.0, 150.0, 300.0};
    using Palette = EFactoryLiveSalutePalette;

    // Unfold outward in matching pairs, then bring the final two bursts back to the centre.
    constexpr FFactoryLiveSaluteCue Fan[] = {
        {0.00,     0,  60, Palette::Sweet,   1.70},
        {0.50,  -400, 170, Palette::Fancy,   1.80},
        {0.50,   400, 170, Palette::Fancy,   1.80},
        {0.95,  -740, 260, Palette::Sparkly, 1.80},
        {0.95,   740, 260, Palette::Sparkly, 1.80},
        {1.50, -1080, 350, Palette::Sweet,   1.95},
        {1.50,  1080, 350, Palette::Sweet,   1.95},
        {2.00,     0, 395, Palette::Fancy,   2.15},
        {2.95,     0, 500, Palette::Sparkly, 2.55},
    };

    // A low Sweet sweep crosses left to right, then Fancy answers at a higher level.
    constexpr FFactoryLiveSaluteCue Cascade[] = {
        {0.00, -1350,  20, Palette::Sweet,   1.65},
        {0.38,  -700,  90, Palette::Sweet,   1.70},
        {0.76,     0, 160, Palette::Sweet,   1.75},
        {1.14,   700, 230, Palette::Sweet,   1.80},
        {1.52,  1350, 300, Palette::Sweet,   1.85},
        {2.14,  1350, 530, Palette::Fancy,   1.80},
        {2.52,   700, 450, Palette::Fancy,   1.75},
        {2.90,     0, 370, Palette::Fancy,   1.70},
        {3.28,  -700, 290, Palette::Fancy,   1.65},
        {3.66, -1350, 210, Palette::Fancy,   1.60},
        {4.35,     0, 190, Palette::Sparkly, 2.00},
        {5.07,     0, 380, Palette::Sparkly, 2.45},
    };

    // Three palette phrases, a pause, a quick running sequence, and a final wide-to-centre beat.
    constexpr FFactoryLiveSaluteCue Finale[] = {
        {0.00,  -650,  80, Palette::Sweet,   1.65},
        {0.18,     0, 175, Palette::Sweet,   1.80},
        {0.36,   650,  80, Palette::Sweet,   1.65},
        {1.10, -1000, 220, Palette::Fancy,   1.80},
        {1.10,  1000, 220, Palette::Fancy,   1.80},
        {1.42,     0, 400, Palette::Fancy,   2.00},
        {2.18, -1350, 350, Palette::Sparkly, 1.85},
        {2.18,  1350, 350, Palette::Sparkly, 1.85},
        {2.55,     0, 560, Palette::Sparkly, 2.10},
        {3.68, -1330, 100, Palette::Sweet,   1.80},
        {3.90,  -900, 160, Palette::Fancy,   1.80},
        {4.12,  -460, 230, Palette::Sparkly, 1.85},
        {4.34,     0, 300, Palette::Sweet,   1.85},
        {4.56,   460, 380, Palette::Fancy,   1.90},
        {4.78,   910, 460, Palette::Sparkly, 1.95},
        {5.36,  -760, 350, Palette::Sweet,   2.15},
        {5.36,   760, 350, Palette::Fancy,   2.15},
        {6.28,     0, 570, Palette::Sparkly, 2.75},
    };

    struct FSalutePlan
    {
        const TCHAR* Name;
        const FFactoryLiveSaluteCue* Cues;
        int32 Count;
    };

    constexpr FSalutePlan Plans[] = {
        { TEXT("fan"), Fan, UE_ARRAY_COUNT(Fan) },
        { TEXT("cascade"), Cascade, UE_ARRAY_COUNT(Cascade) },
        { TEXT("finale"), Finale, UE_ARRAY_COUNT(Finale) }
    };

    UNiagaraSystem* ResolvePalette(int32 Index)
    {
        return Cast<UNiagaraSystem>(SaluteFireworks[Index].ResolveObject());
    }

    FFactoryLiveSaluteCue MixedCue(int32 Index, int32 Count)
    {
        const int32 Step = Index % 7;
        const int32 Side = Step % 2 == 0 ? (Step + 1) / 2 : -(Step + 1) / 2;
        const double Time = Index * MixedInterval;
        if (Index == Count - 1 && Count >= 5)
            return { Time, 0.0, 490.0, Palette::Sparkly, 2.35 };
        return {
            Time, Side * 350.0, 65.0 + 55.0 * FMath::Abs(Side) + 90.0 * ((Index / 7) % 3),
            static_cast<Palette>(Index % UE_ARRAY_COUNT(SaluteFireworks)), 1.70
        };
    }
}

void FFactoryLiveSalute::PrepareAssets()
{
    if (Assets) return;

    TArray<FSoftObjectPath> Paths;
    Paths.Append(SaluteFireworks, UE_ARRAY_COUNT(SaluteFireworks));
    Assets = UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Paths));
}

bool FFactoryLiveSalute::IsAvailable() const
{
    if (!Assets || !Assets->HasLoadCompleted()) return false;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(SaluteFireworks); ++Index)
        if (ResolvePalette(Index)) return true;
    return false;
}

bool FFactoryLiveSalute::SupportsShows() const
{
    if (!Assets || !Assets->HasLoadCompleted()) return false;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(SaluteFireworks); ++Index)
        if (!ResolvePalette(Index)) return false;
    return true;
}

bool FFactoryLiveSalute::Queue(const FString& Show, int32 Count)
{
    if (Count <= 0 || Count > MaxQueued - Pending) return false;

    FQueuedShow Request;
    if (Show.IsEmpty() || Show == TEXT("mixed"))
    {
        if (!IsAvailable()) return false;
    }
    else
    {
        for (const FSalutePlan& Plan : Plans)
        {
            if (Show == Plan.Name && Count == Plan.Count)
            {
                Request.Name = Plan.Name;
                Request.Cues = Plan.Cues;
                break;
            }
        }
        if (!Request.Cues || !SupportsShows()) return false;
    }

    Request.Count = Count;
    Shows.Add(Request);
    Pending += Count;
    return true;
}

bool FFactoryLiveSalute::Tick(UWorld& World, APawn& Player, double Now)
{
    if (Shows.IsEmpty() || Now < NextStep) return false;

    const FQueuedShow& Show = Shows[0];
    if (Phase == EPhase::Play)
        PlayCue(World, Show, Now);
    else
        StepPreflight(World, Player, Show, Now);
    return true;
}

FFactoryLiveSaluteCue FFactoryLiveSalute::FQueuedShow::CueAt(int32 Index) const
{
    return Cues ? Cues[Index] : MixedCue(Index, Count);
}

FVector FFactoryLiveSalute::FStage::PositionFor(const FFactoryLiveSaluteCue& Cue) const
{
    return View + Facing.RotateVector(FVector(StageDistanceCm, Cue.Across, Cue.Height + Elevation));
}

bool FFactoryLiveSalute::FStage::HasMeaningfulViewChange(const FVector& OtherView, const FRotator& OtherFacing) const
{
    return FVector::DistSquared(View, OtherView) >= FMath::Square(ReaimDistanceCm)
        || FMath::Abs(FRotator::NormalizeAxis(Facing.Yaw - OtherFacing.Yaw)) >= ReaimYawDegrees;
}

UNiagaraComponent* FFactoryLiveSalute::PrepareCue(UWorld& World, const FQueuedShow& Show, int32 Index) const
{
    const FFactoryLiveSaluteCue Cue = Show.CueAt(Index);
    const int32 PaletteIndex = static_cast<int32>(Cue.Palette);
    UNiagaraSystem* System = ResolvePalette(PaletteIndex);
    for (int32 Offset = 1; !System && !Show.Cues && Offset < UE_ARRAY_COUNT(SaluteFireworks); ++Offset)
        System = ResolvePalette((PaletteIndex + Offset) % UE_ARRAY_COUNT(SaluteFireworks));
    if (!System || !System->IsReadyToRun()) return nullptr;

    UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
        &World, System, Stage.PositionFor(Cue), FRotator::ZeroRotator, FVector(Cue.Scale),
        true, false, ENCPoolMethod::None, false);
    if (!Component) return nullptr;
    if (!Component->IsRegistered())
    {
        Component->DestroyComponent();
        return nullptr;
    }

    Component->SetAllowScalability(false);
    Component->SetVariableFloat(FName(TEXT("User.LifeBeforeBOOM")), RiseSeconds);
    return Component;
}

void FFactoryLiveSalute::StepPreflight(UWorld& World, APawn& Player, const FQueuedShow& Show, double Now)
{
    const FVector View = Player.GetPawnViewLocation();
    const FRotator Facing(0.0, Player.GetControlRotation().Yaw, 0.0);
    if (Phase == EPhase::ChooseStage)
    {
        Stage = FStage{View, Facing, StageElevationsCm[StageHeightIndex]};
        Phase = EPhase::CheckPositions;
    }
    if (Stage.HasMeaningfulViewChange(View, Facing))
    {
        HoldShow(Show, Now);
        return;
    }

    // Check every point on one fixed stage and recheck each point during component preparation.
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(FactoryLiveSalute), false, &Player);
    if (World.LineTraceTestByChannel(View, Stage.PositionFor(Show.CueAt(NextCue)), ECC_Visibility, Query))
    {
        HoldShow(Show, Now);
        return;
    }
    if (Phase == EPhase::PrepareComponents)
    {
        UNiagaraComponent* Component = PrepareCue(World, Show, NextCue);
        if (!Component)
        {
            HoldShow(Show, Now);
            return;
        }
        Prepared.Add(Component);
    }

    NextStep = Now + PreflightStepInterval;
    if (++NextCue < Show.Count) return;
    NextCue = 0;
    if (Phase == EPhase::CheckPositions)
    {
        Phase = EPhase::PrepareComponents;
        return;
    }

    if (Prepared.ContainsByPredicate([](const TWeakObjectPtr<UNiagaraComponent>& Ref)
    {
        const UNiagaraComponent* Component = Ref.Get();
        return !Component || !Component->IsRegistered();
    }))
    {
        HoldShow(Show, Now);
        return;
    }

    Phase = EPhase::Play;
    if (bHolding)
        UE_LOG(LogFactoryLiveSalute, Display, TEXT("Fireworks %s stage cleared (%d bursts ready)"), Show.Name, Show.Count);
    bHolding = false;
}

void FFactoryLiveSalute::PlayCue(UWorld& World, const FQueuedShow& Show, double Now)
{
    TWeakObjectPtr<UNiagaraComponent>& Ref = Prepared[NextCue];
    UNiagaraComponent* Component = Ref.Get();
    // A world-side component loss cannot advance or discard the committed show.
    if (!Component)
    {
        Component = PrepareCue(World, Show, NextCue);
        Ref = Component;
    }
    if (Component && !Component->IsActive())
        Component->Activate(true);
    if (!Ref.IsValid() || !Ref->IsActive())
    {
        NextStep = Now + RetryInterval;
        return;
    }

    Ref.Reset();
    --Pending;
    const int32 PlayedCue = NextCue++;
    if (NextCue < Show.Count)
    {
        // Relative intervals prevent old cues catching up together after a game hitch or pause.
        NextStep = Now + Show.CueAt(NextCue).Time - Show.CueAt(PlayedCue).Time;
        return;
    }

    UE_LOG(LogFactoryLiveSalute, Display, TEXT("Fireworks %s finished (%d of %d bursts spawned)"),
        Show.Name, Show.Count, Show.Count);
    Shows.RemoveAt(0, 1, EAllowShrinking::No);
    Prepared.Reset();
    Phase = EPhase::ChooseStage;
    NextStep = Now + BetweenShows;
    NextCue = 0;
    StageHeightIndex = 0;
}

void FFactoryLiveSalute::HoldShow(const FQueuedShow& Show, double Now)
{
    DestroyPrepared();
    if (!bHolding)
        UE_LOG(LogFactoryLiveSalute, Display, TEXT("Fireworks %s waiting for a clear stage (%d bursts pending)"),
            Show.Name, Show.Count);
    bHolding = true;
    Phase = EPhase::ChooseStage;
    NextStep = Now + RetryInterval;
    NextCue = 0;
    StageHeightIndex = (StageHeightIndex + 1) % UE_ARRAY_COUNT(StageElevationsCm);
}

void FFactoryLiveSalute::DestroyPrepared()
{
    for (const TWeakObjectPtr<UNiagaraComponent>& Ref : Prepared)
        if (UNiagaraComponent* Component = Ref.Get()) Component->DestroyComponent();
    Prepared.Reset();
}

void FFactoryLiveSalute::Clear()
{
    if (Pending > 0)
        UE_LOG(LogFactoryLiveSalute, Display, TEXT("Fireworks queue cleared (%d bursts pending)"), Pending);
    DestroyPrepared();
    Shows.Reset();
    Phase = EPhase::ChooseStage;
    Pending = 0;
    NextStep = 0.0;
    NextCue = 0;
    StageHeightIndex = 0;
    bHolding = false;
}
