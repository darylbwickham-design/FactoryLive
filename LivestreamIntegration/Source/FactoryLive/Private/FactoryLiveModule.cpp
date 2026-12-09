#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Containers/UnrealString.h"
#include "Creature/FGCreature.h"
#include "Creature/Enemy/FGCrabHatcher.h"
#include "Dom/JsonObject.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Equipment/FGAmmoTypeProjectile.h"
#include "Equipment/FGStickyExplosive.h"
#include "FGInventoryComponentEquipment.h"
#include "Creature/Enemy/FGFlyingBabyCrab.h"
#include "FGManta.h"
#include "FGHUD.h"
#include "FGItemPickup_Spawnable.h"
#include "FGPlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Patching/NativeHookManager.h"
#include "Resources/FGEquipmentDescriptor.h"
#include "FactoryLiveBackpack.h"
#include "FactoryLiveBrownout.h"
#include "FactoryLiveBudget.h"
#include "FactoryLivePioneerDeath.h"
#include "FactoryLiveFliers.h"
#include "FactoryLiveMobLedger.h"
#include "FactoryLiveRespawnSenses.h"
#include "FactoryLiveFireworks.h"
#include "FactoryLiveNobeliskImpact.h"
#include "FactoryLiveSalute.h"
#include "FGCharacterPlayer.h"
#include "FGCreatureSubsystem.h"
#include "FGProjectileMovementComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/IPluginManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "NavigationSystem.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFactoryLive, Log, All);

namespace
{
    constexpr int32 MaxJobs = 4;
    constexpr double NobeliskLaunchInterval = 0.22;
    constexpr double NobeliskFlightTimeout = 5.0;
    constexpr int32 MaxNukesPerWave = 5;
    constexpr double NukeWaveLaunchInterval = 4.0;
    constexpr double CreatureCapacityRecheck = 0.15;
    constexpr double TurnAroundInterval = 20.0;
    constexpr double EquipmentDropInterval = 45.0;
    constexpr double PioneerPopInterval = 12.0;
    constexpr double StandardPioneerPopSpeed = 1450.0;
    constexpr double BridgeTimeout = 3.0;
    struct FBrownoutRequest
    {
        FString Id;
        FString SwitchTag;
        int32 DurationSeconds = 0;
    };
    constexpr double CreatureHeightAbovePlayer = 50.0;
    constexpr double MaxCreatureLandingDrop = 300.0;
    constexpr double CreatureGroundProbeUp = 80.0;
    constexpr int32 MaxPlacementFailures = 32;
    constexpr double BlockedPlacementRetrySeconds = 5.0;
    constexpr double PlacementRetryMoveDistance = 1000.0;
    constexpr int32 HatcherCapacity = 600;

    enum class ECreatureKind : uint8 { Hostile, Wildlife, Hatcher, FlyingCrab, Manta };
    struct FCreatureType
    {
        const TCHAR* Name;
        const TCHAR* ClassPath;
        ECreatureKind Kind;
    };
    constexpr FCreatureType CreatureTypes[] = {
        { TEXT("hog"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Hog/Char_Hog.Char_Hog_C"), ECreatureKind::Hostile },
        { TEXT("alpha-hog"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Hog/AlphaHog/Char_AlphaHog.Char_AlphaHog_C"), ECreatureKind::Hostile },
        { TEXT("spitter"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterForest/Char_SpitterForestSmall.Char_SpitterForestSmall_C"), ECreatureKind::Hostile },
        { TEXT("alpha-spitter"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterForest/Char_SpitterForestAlpha.Char_SpitterForestAlpha_C"), ECreatureKind::Hostile },
        { TEXT("jetpack-hog"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Hog/Johnny/Char_Johnny.Char_Johnny_C"), ECreatureKind::Hostile },
        { TEXT("stinger"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Stinger/SmallStinger/Char_Stinger_Child.Char_Stinger_Child_C"), ECreatureKind::Hostile },
        { TEXT("elite-stinger"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Stinger/BigStinger/Char_EliteStinger.Char_EliteStinger_C"), ECreatureKind::Hostile },
        { TEXT("cliff-hog"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Hog/CliffHog/Char_CliffHog.Char_CliffHog_C"), ECreatureKind::Hostile },
        { TEXT("nuclear-hog"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Hog/NuclearHog/Char_NuclearHog.Char_NuclearHog_C"), ECreatureKind::Hostile },
        { TEXT("big-stinger"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Stinger/Char_Stinger.Char_Stinger_C"), ECreatureKind::Hostile },
        { TEXT("spitter-red"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterForestRed/Char_SpitterForestRedSmall.Char_SpitterForestRedSmall_C"), ECreatureKind::Hostile },
        { TEXT("spitter-desert"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterDesert/Char_SpitterDesertSmall.Char_SpitterDesertSmall_C"), ECreatureKind::Hostile },
        { TEXT("spitter-aquatic"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterAquatic/Char_SpitterAquaticSmall.Char_SpitterAquaticSmall_C"), ECreatureKind::Hostile },
        { TEXT("alpha-spitter-red"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterForestRed/Char_SpitterForestRedAlpha.Char_SpitterForestRedAlpha_C"), ECreatureKind::Hostile },
        { TEXT("alpha-spitter-desert"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterDesert/Char_SpitterDesertAlpha.Char_SpitterDesertAlpha_C"), ECreatureKind::Hostile },
        { TEXT("alpha-spitter-aquatic"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Spitter/SpitterAquatic/Char_SpitterAquaticAlpha.Char_SpitterAquaticAlpha_C"), ECreatureKind::Hostile },
        { TEXT("crab-hatcher"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/CrabHatcher/Char_CrabHatcher.Char_CrabHatcher_C"), ECreatureKind::Hatcher },
        { TEXT("elite-hatcher"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/CrabHatcher/Char_BigCrabHatcher.Char_BigCrabHatcher_C"), ECreatureKind::Hatcher },
        { TEXT("flying-crab"), TEXT("/Game/FactoryGame/Character/Creature/Enemy/Crab/BabyCrab/BP_FlyingBabyCrab.BP_FlyingBabyCrab_C"), ECreatureKind::FlyingCrab },
        { TEXT("lizard-doggo"), TEXT("/Game/FactoryGame/Character/Creature/Wildlife/SpaceRabbit/Char_SpaceRabbit.Char_SpaceRabbit_C"), ECreatureKind::Wildlife },
        { TEXT("bean"), TEXT("/Game/FactoryGame/Character/Creature/Wildlife/SpaceGiraffe/Char_SpaceGiraffe.Char_SpaceGiraffe_C"), ECreatureKind::Wildlife },
        { TEXT("flightless-bird"), TEXT("/Game/FactoryGame/Character/Creature/Wildlife/NonFlyingBird/Char_NonFlyingBird.Char_NonFlyingBird_C"), ECreatureKind::Wildlife },
        { TEXT("beetle"), TEXT("/Game/FactoryGame/Character/Creature/Wildlife/Beetle/Char_Beetle.Char_Beetle_C"), ECreatureKind::Wildlife },
        { TEXT("manta"), TEXT("/Game/FactoryGame/Character/Creature/Wildlife/Manta/BP_Manta.BP_Manta_C"), ECreatureKind::Manta }
    };
    static int32 FindCreatureIndex(const FString& Creature)
    {
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(CreatureTypes); ++Index)
        {
            if (Creature == CreatureTypes[Index].Name) return Index;
        }
        return INDEX_NONE;
    }
    struct FNobeliskType
    {
        const TCHAR* Name;
        const TCHAR* AmmoPath;
        double Recovery;
        double RepeatInterval;
        int32 MaxPerJob;
        bool bExclusive;
    };

    const FNobeliskType NobeliskTypes[] = {
        {TEXT("standard"), TEXT("/Game/FactoryGame/Resource/Parts/NobeliskExplosive/Desc_NobeliskExplosive.Desc_NobeliskExplosive_C"),
            0.12, 0.0, FactoryLiveBudget::MaxPendingNobelisks, false},
        {TEXT("gas"), TEXT("/Game/FactoryGame/Equipment/NobeliskDetonator/Ammo/Desc_NobeliskGas.Desc_NobeliskGas_C"),
            0.85, 0.0, FactoryLiveBudget::MaxPendingNobelisks, true},
        {TEXT("pulse"), TEXT("/Game/FactoryGame/Equipment/NobeliskDetonator/Ammo/Desc_NobeliskShockwave.Desc_NobeliskShockwave_C"),
            0.30, 0.0, FactoryLiveBudget::MaxPendingNobelisks, true},
        {TEXT("cluster"), TEXT("/Game/FactoryGame/Equipment/NobeliskDetonator/Ammo/Desc_NobeliskCluster.Desc_NobeliskCluster_C"),
            0.45, 0.0, FactoryLiveBudget::MaxPendingNobelisks, true},
        {TEXT("nuke"), TEXT("/Game/FactoryGame/Equipment/NobeliskDetonator/Ammo/Desc_NobeliskNuke.Desc_NobeliskNuke_C"),
            1.50, 15.0, MaxNukesPerWave, true}
    };
    constexpr int32 NukeTypeIndex = UE_ARRAY_COUNT(NobeliskTypes) - 1;

    struct FFallingNobelisk
    {
        FString JobId;
        TWeakObjectPtr<AFGStickyExplosive> Actor;
        TStrongObjectPtr<UFactoryLiveNobeliskImpact> Impact;
        int32 TypeIndex;
        double Expires;
        bool bMoreNukesInWave = false;
        bool bFireworks = false;
    };

    struct FJob
    {
        FString Id;
        int32 CreatureIndex = INDEX_NONE;
        int32 CreatureCost = 0;
        TArray<int32, TInlineAllocator<8>> CreatureVariants;
        int32 NobeliskIndex = INDEX_NONE;
        int32 Requested = 0;
        int32 Remaining = 0;
        int32 Multiplier = 1;
        int32 CopiesLeft = 0;
        FGuid PerceptionGroupId;
        FTransform StackTransform = FTransform::Identity;
        int32 ConsecutiveFailures = 0;
        int32 PlacementIndex = 0;
        float PlacementAngle = 0.0f;
        FVector FireworkOrigin = FVector::ZeroVector;
        double RetryAt = 0;
        TOptional<uint64> PlacementBlockedAtDeaths;
        FVector PlacementBlockedNear = FVector::ZeroVector;
        bool bForcePlacement = false;
        bool bPreferGroundPlacement = true;
        bool bFireworks = false;
        bool bHasFireworkOrigin = false;
        bool IsNobelisk() const { return bFireworks || NobeliskIndex != INDEX_NONE; }
        bool IsNuke() const { return NobeliskIndex == NukeTypeIndex; }
        bool IsHatcher() const { return CreatureIndex != INDEX_NONE && CreatureTypes[CreatureIndex].Kind == ECreatureKind::Hatcher; }
        bool IsHostile() const
        {
            if (CreatureIndex == INDEX_NONE) return false;
            const auto Kind = CreatureTypes[CreatureIndex].Kind;
            return Kind == ECreatureKind::Hostile || Kind == ECreatureKind::Hatcher || Kind == ECreatureKind::FlyingCrab;
        }
        int32 CurrentCreatureIndex() const
        {
            return CreatureVariants.IsEmpty() ? CreatureIndex : CreatureVariants[(Requested - Remaining) % CreatureVariants.Num()];
        }
    };

    struct FPendingWork
    {
        int32 Creatures = 0;
        int32 Nobelisks = 0;
        int32 Nukes = 0;
        int32 Hatchers = 0;
        bool bFireworks = false;
    };

    struct FBackpackCommand
    {
        FString Id;
        FString Action;
        double RetryAt = 0.0;
        double PopVelocity = 0.0;
    };

    bool ReadJson(const FString& Text, TSharedPtr<FJsonObject>& Result)
    {
        return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Result) && Result.IsValid();
    }
}

bool AFactoryLiveMobLedger::IsHostileSpecies(FName Species)
{
    static const TSet<FName> Hostiles = [] {
        TSet<FName> Result;
        for (const auto& Type : CreatureTypes)
        {
            if (Type.Kind == ECreatureKind::Hostile || Type.Kind == ECreatureKind::FlyingCrab || Type.Kind == ECreatureKind::Hatcher)
                Result.Add(FName(Type.Name));
        }
        return Result;
    }();
    return Hostiles.Contains(Species);
}

class FFactoryLiveModule final : public IModuleInterface
{
public:
    void StartupModule() override
    {
        GConfig->GetBool(TEXT("FactoryLive"), TEXT("SkipUnusedControllerAudio"), bSkipUnusedControllerAudio, GGameIni);
#if !WITH_EDITOR && PLATFORM_WINDOWS
        RespawnSenses.Install();
        HatchlingHandle = SUBSCRIBE_METHOD_AFTER(AFGCrabHatcher::SpawnBabyCrab,
            [](AFGFlyingBabyCrab* const& Hatchling, AFGCrabHatcher* Parent) {
                if (!IsValid(Parent) || !IsValid(Hatchling)) return;
                if (auto* Ledger = AFactoryLiveMobLedger::Get(Parent->GetWorld())) Ledger->TrackHatchling(*Parent, *Hatchling);
            });
        SetupAudioHandle = SUBSCRIBE_METHOD(AFGPlayerControllerBase::SetupWwise,
            [this](auto& Scope, AFGPlayerControllerBase* Controller) { OnControllerAudio(Scope, Controller, true); });
        RemoveAudioHandle = SUBSCRIBE_METHOD(AFGPlayerControllerBase::RemoveWwise,
            [this](auto& Scope, AFGPlayerControllerBase* Controller) { OnControllerAudio(Scope, Controller, false); });
        RespawnStartHandle = SUBSCRIBE_METHOD(AFGPlayerController::StartRespawn,
            [this](auto& Scope, AFGPlayerController* PC) { TimeRespawnPhase(TEXT("start respawn"), Scope, PC); });
        const AFGPlayerController* SamplePC = GetDefault<AFGPlayerController>();
        ReleasePawnHandle = SUBSCRIBE_METHOD_VIRTUAL(AFGPlayerController::OnUnPossess, SamplePC,
            [this](auto& Scope, AFGPlayerController* PC) { TimeRespawnPhase(TEXT("release pawn"), Scope, PC); });
        TakePawnHandle = SUBSCRIBE_METHOD_VIRTUAL(AFGPlayerController::OnPossess, SamplePC,
            [this](auto& Scope, AFGPlayerController* PC, APawn* Pawn) { TimeRespawnPhase(TEXT("take pawn"), Scope, PC, Pawn); });
        ShowRespawnHudHandle = SUBSCRIBE_METHOD(AFGHUD::ShowRespawnUI,
            [this](auto& Scope, AFGHUD* Hud) { TrackRespawnHud(Scope, Hud, true); });
        CloseRespawnHudHandle = SUBSCRIBE_METHOD(AFGHUD::CloseRespawnUI,
            [this](auto& Scope, AFGHUD* Hud) { TrackRespawnHud(Scope, Hud, false); });
#endif
        GConfig->GetBool(TEXT("FactoryLive"), TEXT("SafeZoneEnabled"), bSafeZoneEnabled, GGameIni);
        SafeZoneCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("FactoryLive.SafeZone"),
            TEXT("Show the blocked-placement queue setting, or set it with on/off."),
            FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateRaw(this, &FFactoryLiveModule::SetSafeZone), ECVF_Default);
        MobCommand = IConsoleManager::Get().RegisterConsoleCommand(
            TEXT("FactoryLive.Mobs"),
            TEXT("Show the save's creature history. Optional argument: number of recent entries to skip."),
            FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&FFactoryLiveModule::ShowMobs),
            ECVF_Default);
        RecoverMobsCommand = IConsoleManager::Get().RegisterConsoleCommand(
            TEXT("FactoryLive.RecoverMobs"),
            TEXT("Show mob recovery status, or run FactoryLive.RecoverMobs confirm to despawn Factory Live mobs."),
            FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateRaw(this, &FFactoryLiveModule::RecoverMobsFromConsole),
            ECVF_Default);
        FString Directory = FPlatformMisc::GetEnvironmentVariable(TEXT("FACTORYLIVE_CHAOS_HOME"));
        if (Directory.IsEmpty())
        {
            const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
            if (LocalAppData.IsEmpty()) return;
            Directory = FPaths::Combine(LocalAppData, TEXT("FactoryLiveChaos"));
        }
        LinkPath = FPaths::Combine(Directory, TEXT("link.json"));
#if PLATFORM_WINDOWS
        if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("LivestreamIntegration")))
        {
            BundledBridgeDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Bridge")));
        }
#endif
        TickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FFactoryLiveModule::Tick);
        CleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FFactoryLiveModule::OnCleanup);
    }

    void ShutdownModule() override
    {
#if !WITH_EDITOR && PLATFORM_WINDOWS
        RespawnSenses.Uninstall(ActiveWorld.Get());
        UNSUBSCRIBE_METHOD(AFGCrabHatcher::SpawnBabyCrab, HatchlingHandle);
        UNSUBSCRIBE_METHOD(AFGPlayerControllerBase::SetupWwise, SetupAudioHandle);
        UNSUBSCRIBE_METHOD(AFGPlayerControllerBase::RemoveWwise, RemoveAudioHandle);
        UNSUBSCRIBE_METHOD(AFGPlayerController::StartRespawn, RespawnStartHandle);
        UNSUBSCRIBE_METHOD(AFGPlayerController::OnUnPossess, ReleasePawnHandle);
        UNSUBSCRIBE_METHOD(AFGPlayerController::OnPossess, TakePawnHandle);
        UNSUBSCRIBE_METHOD(AFGHUD::ShowRespawnUI, ShowRespawnHudHandle);
        UNSUBSCRIBE_METHOD(AFGHUD::CloseRespawnUI, CloseRespawnHudHandle);
#endif
        if (SafeZoneCommand) IConsoleManager::Get().UnregisterConsoleObject(SafeZoneCommand);
        if (MobCommand) IConsoleManager::Get().UnregisterConsoleObject(MobCommand);
        if (RecoverMobsCommand) IConsoleManager::Get().UnregisterConsoleObject(RecoverMobsCommand);
        FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
        FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
        ResetSession();
        AssetLoad.Reset();
    }

private:
    FDelegateHandle SetupAudioHandle, RemoveAudioHandle;
    FDelegateHandle HatchlingHandle;
    FDelegateHandle RespawnStartHandle, ReleasePawnHandle, TakePawnHandle;
    FDelegateHandle ShowRespawnHudHandle, CloseRespawnHudHandle;
    TWeakObjectPtr<AFGCharacterPlayer> DeadPioneer;
    TWeakObjectPtr<AFGHUD> VisibleRespawnHud;
    double RespawnHudOpenedAt = 0.0;
    double RespawnHudReadyAt = 0.0;
    double NextSlowPerceptionDrain = 0.0;
    FFactoryLiveRespawnSenses RespawnSenses;

    template<class TScope, class... TArgs>
    void TimeRespawnPhase(const TCHAR* Phase, TScope& Scope, AFGPlayerController* PC, TArgs... Args)
    {
        if (!IsInGameThread() || !IsValid(PC) || PC->GetWorld() != ActiveWorld.Get() || !PC->IsLocalController() ||
            (!RespawnGuard.IsHolding(FPlatformTime::Seconds()) && !PC->IsRespawningFromDeath())) return;
        const double Start = FPlatformTime::Seconds();
        UE_LOG(LogFactoryLive, Display, TEXT("Pioneer respawn: enter %s"), Phase);
        Scope(PC, Args...);
        UE_LOG(LogFactoryLive, Display, TEXT("Pioneer respawn: leave %s (%.1f ms)"), Phase, (FPlatformTime::Seconds() - Start) * 1000.0);
    }

    template<class TScope>
    void TrackRespawnHud(TScope& Scope, AFGHUD* Hud, bool bOpening)
    {
        if (!IsInGameThread() || !IsValid(Hud) || Hud->GetWorld() != ActiveWorld.Get()) return;
        const auto* PC = Cast<AFGPlayerController>(Hud->GetOwningPlayerController());
        if (!IsValid(PC) || !PC->IsLocalController()) return;
        const double Now = FPlatformTime::Seconds();
        if (bOpening)
        {
            if (!RespawnGuard.IsHolding(Now) && !PC->IsRespawningFromDeath()) return;
            if (VisibleRespawnHud.Get() == Hud) return;
            VisibleRespawnHud = Hud;
            RespawnHudOpenedAt = Now;
            RespawnHudReadyAt = 0.0;
            UE_LOG(LogFactoryLive, Display, TEXT("Pioneer respawn HUD: enter show"));
        }
        else if (VisibleRespawnHud.Get() != Hud) return;

        Scope(Hud);
        const double Finished = FPlatformTime::Seconds();
        UE_LOG(LogFactoryLive, Display, TEXT("Pioneer respawn HUD: %s (native call %.1f ms, elapsed %.2f s)"),
            bOpening ? TEXT("show") : TEXT("close"), (Finished - Now) * 1000.0, Finished - RespawnHudOpenedAt);
        if (!bOpening) VisibleRespawnHud.Reset();
    }

    bool ShouldHoldForRespawnHud(double Now, bool bNativeReady)
    {
        if (!VisibleRespawnHud.IsValid()) return false;
        if (!bNativeReady)
        {
            RespawnHudReadyAt = 0.0;
            return true;
        }
        if (RespawnHudReadyAt == 0.0) RespawnHudReadyAt = Now;
        if (Now < RespawnHudReadyAt + 3.0) return true;
        // A missing UI callback must not block the effect queue for this save.
        UE_LOG(LogFactoryLive, Warning, TEXT("Pioneer respawn HUD: no close callback after native respawn finished (open %.2f s)"),
            Now - RespawnHudOpenedAt);
        VisibleRespawnHud.Reset();
        return false;
    }
    bool bSkipUnusedControllerAudio = true;
    // Remember whether native setup has run since the most recent native cleanup.
    // A subsequent keyboard-only setup must never suppress cleanup of a real device.
    TWeakObjectPtr<AFGPlayerControllerBase> AudioController;
    bool bNativeAudioMayExist = true;
    bool bSkippedSetup = false;

    template<class TScope>
    void OnControllerAudio(TScope& Scope, AFGPlayerControllerBase* Controller, bool bSetup)
    {
        if (!IsInGameThread() || !IsValid(Controller) || !Controller->IsLocalController()) return;
        UWorld* World = Controller->GetWorld();
        if (!World || World->WorldType != EWorldType::Game || World->GetNetMode() == NM_Client) return;
        if (AudioController.Get() != Controller)
        {
            AudioController = Controller;
            // Hook installed at module startup before the world exists. An unknown
            // first removal must still run, even if input has switched to keyboard.
            bNativeAudioMayExist = !bSetup;
            bSkippedSetup = false;
        }
        const bool bKnownNoPad = bSkipUnusedControllerAudio && World->GetNumPlayerControllers() <= 1 && FSlateApplication::IsInitialized() &&
            !Controller->GetIsUsingGamepad() && !FSlateApplication::Get().IsGamepadAttached();
        if (bKnownNoPad && (bSetup || (bSkippedSetup && !bNativeAudioMayExist)))
        {
            bSkippedSetup = bSetup;
            Scope.Cancel();
            UE_LOG(LogFactoryLive, Display, TEXT("Controller audio %s skipped (no gamepad)"), bSetup ? TEXT("setup") : TEXT("removal"));
            return;
        }
        bSkippedSetup = false;
        const double Start = FPlatformTime::Seconds();
        Scope(Controller);
        bNativeAudioMayExist = bSetup;
        UE_LOG(LogFactoryLive, Display, TEXT("Native controller audio %s took %.2f ms"),
            bSetup ? TEXT("setup") : TEXT("removal"), (FPlatformTime::Seconds() - Start) * 1000.0);
    }

    void SetSafeZone(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
    {
        if (Args.Num())
        {
            if (!World || World->GetNetMode() == NM_Client || Args.Num() != 1 ||
                (!Args[0].Equals(TEXT("on"), ESearchCase::IgnoreCase) && !Args[0].Equals(TEXT("off"), ESearchCase::IgnoreCase)))
            {
                Output.Log(TEXT("Host usage: FactoryLive.SafeZone on|off"));
                return;
            }
            bSafeZoneEnabled = Args[0].Equals(TEXT("on"), ESearchCase::IgnoreCase);
            GConfig->SetBool(TEXT("FactoryLive"), TEXT("SafeZoneEnabled"), bSafeZoneEnabled, GGameIni);
            GConfig->Flush(false, GGameIni);
            if (!bSafeZoneEnabled)
                for (FJob& Job : Jobs) ReleasePlacementBackoff(Job, FPlatformTime::Seconds());
        }
        const bool bCoolingOff = Jobs.ContainsByPredicate([](const FJob& Job) { return Job.PlacementBlockedAtDeaths.IsSet(); });
        Output.Logf(TEXT("Safe zone %s; hostile placement queue %s."), bSafeZoneEnabled ? TEXT("on") : TEXT("off"),
            bCoolingOff ? TEXT("retrying blocked jobs automatically") : TEXT("running"));
    }

    static void ReleasePlacementBackoff(FJob& Job, double Now)
    {
        if (!Job.PlacementBlockedAtDeaths.IsSet()) return;
        Job.PlacementBlockedAtDeaths.Reset();
        Job.ConsecutiveFailures = 0;
        Job.RetryAt = Now;
    }
    static void ShowMobs(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
    {
        const AFactoryLiveMobLedger* Ledger = AFactoryLiveMobLedger::Get(World);
        if (!Ledger)
        {
            Output.Log(TEXT("Factory Live mob history is available in the host's loaded save."));
            return;
        }
        int32 Offset = 0;
        if (Args.Num() > 1 || (Args.Num() == 1 && (!LexTryParseString(Offset, *Args[0]) || Offset < 0)))
        {
            Output.Log(TEXT("Usage: FactoryLive.Mobs [nonnegative offset]"));
            return;
        }
        Ledger->PrintHistory(Output, Offset);
    }

    void StartMobRecovery(AFactoryLiveMobLedger& Ledger, const FString& Id)
    {
        ClearQueuedEffects();
        MobRecoveryId = Id;
        bAwaitingRecoveryAck = true;
        NextSync = 0.0;
        Ledger.BeginMobRecovery();
        UE_LOG(LogFactoryLive, Display, TEXT("Mob recovery started with %d tracked creatures alive"), Ledger.GetAliveCount());
    }

    void RecoverMobsFromConsole(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
    {
        AFactoryLiveMobLedger* Ledger = World && World == ActiveWorld.Get() ? AFactoryLiveMobLedger::Get(World) : nullptr;
        if (!Ledger || !Ledger->HasAuthority())
        {
            Output.Log(TEXT("Mob recovery requires the host's loaded save."));
            return;
        }
        if (Ledger->IsRecoveringMobs())
        {
            Output.Logf(TEXT("Mob recovery running. Despawned %d, failed %d."), Ledger->GetRecoveredMobCount(),
                Ledger->GetRecoveryFailureCount());
            return;
        }
        if (Args.Num() != 1 || !Args[0].Equals(TEXT("confirm"), ESearchCase::IgnoreCase))
        {
            Output.Logf(TEXT("%d tracked mobs alive. Last recovery despawned %d with %d failures."),
                Ledger->GetAliveCount(), Ledger->GetRecoveredMobCount(), Ledger->GetRecoveryFailureCount());
            Output.Log(TEXT("Run FactoryLive.RecoverMobs confirm to clear queued effects and despawn Factory Live mobs."));
            return;
        }
        StartMobRecovery(*Ledger, FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
        Output.Log(TEXT("Mob recovery started. Stream effects pause until it finishes."));
    }

    void OnCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
    {
        if (World == ActiveWorld.Get()) ResetSession();
    }

    void ResetSession()
    {
        if (Request)
        {
            Request->OnProcessRequestComplete().Unbind();
            Request->CancelRequest();
            Request.Reset();
        }
        Disarm();
        StopBundledBridge();
        while (!FallingNobelisks.IsEmpty()) CancelLastDrop();
        bCancelFallingDrops = false;
        bRequeueFallingDrops = false;
        ActiveWorld.Reset();
        Session.Reset();
        GameToken.Reset();
        Endpoint.Reset();
        Epoch.Reset();
        MobRecoveryId.Reset();
        bAwaitingRecoveryAck = false;
        LastAccepted.Reset();
        LastBackpackId.Reset();
        LastBackpackAction.Reset();
        LastBackpackCode.Reset();
        LastBackpackStacks = 0;
        LastBrownoutId.Reset();
        LastBrownoutCode = nullptr;
        LastCreatureJob = {};
        LastCreatureJobState = nullptr;
        LaunchedNobelisks = 0;
        ImpactedNobelisks = 0;
        ExpiredNobelisks = 0;
        CancelledNobelisks = 0;
        FrameBudget = {};
        RespawnGuard = {};
        RespawnSenses.Reset();
        DeadPioneer.Reset();
        VisibleRespawnHud.Reset();
        RespawnHudOpenedAt = RespawnHudReadyAt = NextSlowPerceptionDrain = 0.0;
        if (PioneerDeath.IsValid())
        {
            PioneerDeath->Watch(nullptr);
            PioneerDeath->PauseEffects.Unbind();
            PioneerDeath.Reset();
        }
        bPendingRespawnPause = false;
        LastSync = 0;
        NextSync = 0;
        NextCreature = 0;
        NextNobelisk = 0;
        NextFireworkImpact = 0;
        NextEquipmentDrop = 0;
        NextTurnAround = 0;
        NextPioneerPop = 0;
        for (double& Next : NextNobeliskType) Next = 0.0;
    }

    void Disarm()
    {
        if (bArmed) UE_LOG(LogFactoryLive, Display, TEXT("Stream effects disarmed"));
        bArmed = false;
        ClearQueuedEffects();
    }

    void ClearQueuedEffects()
    {
        PendingBackpack.Reset();
        PendingBrownout.Reset();
        Salute.Clear();
        if (AFactoryLiveBrownout* Brownout = AFactoryLiveBrownout::Get(ActiveWorld.Get()))
            Brownout->Restore();
        Jobs.Reset();
        bWorldCreatureCapacityBlocked = false;
        bRequeueFallingDrops = false;
        bCancelFallingDrops = !FallingNobelisks.IsEmpty();
    }

    void CancelLastDrop(bool bRetry = false)
    {
        const FFallingNobelisk& Drop = FallingNobelisks.Last();
        AFGStickyExplosive* Actor = Drop.Actor.Get();
        if (bRetry && Actor && ExplodedFlag && ExplodedFlag->GetPropertyValue_InContainer(Actor))
        {
            ++ImpactedNobelisks;
            ResolveNobeliskDrop(FallingNobelisks.Num() - 1, false, 0);
            return;
        }
        if (Actor && Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown)
        {
            Actor->Destroy();
        }
        ++CancelledNobelisks;
        ResolveNobeliskDrop(FallingNobelisks.Num() - 1, bRetry, 0);
    }

    void PrepareAssets()
    {
        if (AssetLoad) return;
        TArray<FSoftObjectPath> Paths;
        for (const FCreatureType& Creature : CreatureTypes) Paths.Emplace(Creature.ClassPath);
        for (const FNobeliskType& Type : NobeliskTypes) Paths.Emplace(Type.AmmoPath);
        AssetLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
    }

    bool AssetsReady()
    {
        if (!AssetLoad || !AssetLoad->HasLoadCompleted()) return false;
        if (!bCheckedAssets)
        {
            bCheckedAssets = true;
            for (int32 Index = 0; Index < UE_ARRAY_COUNT(CreatureTypes); ++Index)
            {
                UClass* Type = Cast<UClass>(FSoftObjectPath(CreatureTypes[Index].ClassPath).ResolveObject());
                const ECreatureKind Kind = CreatureTypes[Index].Kind;
                const UClass* BaseClass = AFGCreature::StaticClass();
                if (Kind == ECreatureKind::Hatcher) BaseClass = AFGCrabHatcher::StaticClass();
                if (Kind == ECreatureKind::FlyingCrab) BaseClass = AFGFlyingBabyCrab::StaticClass();
                if (Kind == ECreatureKind::Manta) BaseClass = AFGManta::StaticClass();
                const bool bValid = Type && Type->IsChildOf(BaseClass) &&
                    !Type->HasAnyClassFlags(CLASS_Abstract);
                if (!bValid)
                {
                    UE_LOG(LogFactoryLive, Error, TEXT("Creature class unavailable: %s"), CreatureTypes[Index].ClassPath);
                    continue;
                }
                CreatureClasses[Index] = Type;
                bAssetsReady = true;
            }
            ExplodedFlag = FindFProperty<FBoolProperty>(AFGProjectile::StaticClass(), TEXT("mHasExploded"));
            if (!ExplodedFlag)
            {
                UE_LOG(LogFactoryLive, Error, TEXT("Nobelisk explosion state unavailable"));
                return bAssetsReady;
            }
            for (int32 Index = 0; Index < UE_ARRAY_COUNT(NobeliskTypes); ++Index)
            {
                const FNobeliskType& Type = NobeliskTypes[Index];
                const UClass* AmmoClass = Cast<UClass>(FSoftObjectPath(Type.AmmoPath).ResolveObject());
                UFGAmmoTypeProjectile* Descriptor = AmmoClass ? AmmoClass->GetDefaultObject<UFGAmmoTypeProjectile>() : nullptr;
                const UClass* Projectile = Descriptor ? Descriptor->GetProjectileClass().Get() : nullptr;
                if (!Projectile || !Projectile->IsChildOf(AFGStickyExplosive::StaticClass()) ||
                    Projectile->HasAnyClassFlags(CLASS_Abstract))
                {
                    UE_LOG(LogFactoryLive, Error, TEXT("Nobelisk projectile class unavailable: %s"), Type.Name);
                    continue;
                }
                NobeliskAmmo[Index] = Descriptor;
                bAssetsReady = true;
            }
        }
        return bAssetsReady;
    }

    void PauseForPioneerDeath(AActor* Actor)
    {
        // Health delegates can fire inside an impact or spawn. Stop the current
        // batch without mutating its job or destroying drops from the callback.
        DeadPioneer = Cast<AFGCharacterPlayer>(Actor);
        UWorld* World = Actor ? Actor->GetWorld() : nullptr;
        if (World && World == ActiveWorld.Get() && World->GetNumPlayerControllers() <= 1)
            RespawnSenses.Hold(AFactoryLiveMobLedger::Get(World));
        if (RespawnGuard.Observe(FPlatformTime::Seconds(), true))
        {
            bPendingRespawnPause = true;
            NextSync = 0.0;
        }
    }

    void Tick(UWorld* World, ELevelTick TickType, float DeltaTime)
    {
        if (!World || World->WorldType != EWorldType::Game || World->bIsTearingDown ||
            World->GetNetMode() == NM_Client || World->GetNetMode() == NM_DedicatedServer) return;
        AFactoryLiveMobLedger* Ledger = AFactoryLiveMobLedger::Get(World);
        if (!Ledger || !Ledger->HasActorBegunPlay()) return;
        Ledger->CheckHatcherDeaths();
        APlayerController* Controller = World->GetFirstPlayerController();
        if (!Controller || !Controller->IsLocalController()) return;
        AFGCharacterPlayer* Player = Cast<AFGCharacterPlayer>(Controller->GetPawn());
        const AFGPlayerController* FactoryController = Cast<AFGPlayerController>(Controller);
        AFGCharacterPlayer* Pioneer = Player;
        if (!Pioneer && FactoryController)
            Pioneer = Cast<AFGCharacterPlayer>(FactoryController->GetControlledCharacter());
        if (Session.IsEmpty() && !Pioneer) return;

        const double Now = FPlatformTime::Seconds();
        if (World != ActiveWorld.Get())
        {
            ResetSession();
            ActiveWorld = World;
            Session = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
        }
        FrameBudget.Observe(Now);
        const bool bBridgeOnline = Now - LastSync <= BridgeTimeout;
        const bool bRecoveringMobs = Ledger->IsRecoveringMobs();
        const bool bPaused = UGameplayStatics::IsGamePaused(World);
        if (bRecoveringMobs)
        {
            if (MobRecoveryId.IsEmpty())
                StartMobRecovery(*Ledger, FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
            if (!bPaused) Ledger->ProcessMobRecovery();
        }

        if (Pioneer)
        {
            if (!PioneerDeath.IsValid())
            {
                PioneerDeath.Reset(NewObject<UFactoryLivePioneerDeath>());
                PioneerDeath->PauseEffects.BindRaw(this, &FFactoryLiveModule::PauseForPioneerDeath);
            }
            PioneerDeath->Watch(Pioneer->GetHealthComponent());
        }
        const bool bPioneerAlive = Player && Player->IsAliveAndWell();
        const bool bDead = Pioneer && Pioneer->GetHealthComponent() && Pioneer->GetHealthComponent()->IsDead();
        if (bDead) DeadPioneer = Pioneer;
        const bool bDeathRespawn = FactoryController && FactoryController->IsRespawning() &&
            FactoryController->IsRespawningFromDeath();
        const bool bClientRespawnGrace = FactoryController && FactoryController->IsClientRespawnGracePeriodActive();
        const bool bSoloHost = World->GetNumPlayerControllers() <= 1;
        const bool bLivePioneer = Player ? bPioneerAlive : Pioneer && Pioneer->IsAliveAndWell();
        const bool bHold = RespawnGuard.ShouldHold(bDead, bDeathRespawn, bLivePioneer, bClientRespawnGrace);
        if (RespawnGuard.Observe(Now, bHold))
            bPendingRespawnPause = true;
        if (bPendingRespawnPause)
        {
            bPendingRespawnPause = false;
            NextSync = 0.0;
            bRequeueFallingDrops = !FallingNobelisks.IsEmpty();
            for (FJob& Job : Jobs) Job.bHasFireworkOrigin = false;
            UE_LOG(LogFactoryLive, Display, TEXT("Paused stream effects for pioneer respawn; kept queued work"));
        }
        const bool bHudHold = bSoloHost && ShouldHoldForRespawnHud(Now,
            bLivePioneer && FactoryController && !FactoryController->IsRespawning() && !bClientRespawnGrace);
        const bool bGuardHolding = RespawnGuard.IsHolding(Now) || bHudHold;
        if (bGuardHolding && bSoloHost) RespawnSenses.Hold(Ledger);
        else
        {
            const bool bCanDrain = FrameBudget.CanSpawn(Now) || Now >= NextSlowPerceptionDrain;
            if (bCanDrain) NextSlowPerceptionDrain = Now + 0.25;
            RespawnSenses.Drain(World, bCanDrain);
        }
        if (!bGuardHolding) DeadPioneer.Reset();
        const bool bRecoveringCrowd = Ledger->PaceRespawnCrowd(bGuardHolding && bSoloHost, Now, DeadPioneer.Get());
        const bool bRespawnHold = bGuardHolding || bRecoveringCrowd;
        const bool bPlaying = bPioneerAlive && !bRespawnHold && !bPaused && !bRecoveringMobs;
        if (bPlaying) Ledger->ProcessAIChunks(*Player, bSoloHost);
        if (bPlaying) Ledger->ProcessGroupPerception();
        if (bPlaying && FrameBudget.CanSpawn(Now)) Ledger->ApplyPendingVisibility();
        if (bPlaying)
        {
            PrepareAssets();
            Salute.PrepareAssets();
        }
        const bool bWorldReady = bPlaying && AssetsReady();
        const bool bReady = bWorldReady && !bAwaitingRecoveryAck;
        if (bWorldReady || bRecoveringMobs) StartBundledBridge();
        const bool bSlow = FrameBudget.IsPaused(Now);
        AFactoryLiveBackpack* Backpack = AFactoryLiveBackpack::Get(World);
        const UFGInventoryComponent* Inventory = Player ? Player->GetInventory() : nullptr;
        const bool bBackpackReady = bPlaying && Backpack && Backpack->HasActorBegunPlay() &&
            Inventory && Inventory->HasAuthority() && !Inventory->IsLocked();
        const bool bTurnReady = bPlaying && !Player->GetDrivenVehicle() && !Controller->IsLookInputIgnored();
        const bool bEquipmentDropReady = bPlaying && !Player->GetDrivenVehicle() && Player->GetCharacterMovement()->IsMovingOnGround();
        const UCharacterMovementComponent* Movement = bPlaying ? Player->GetCharacterMovement() : nullptr;
        const bool bPioneerPopReady = Movement && !Player->GetDrivenVehicle() && !Controller->IsMoveInputIgnored() &&
            (Movement->IsMovingOnGround() || Movement->IsFalling()) && Now >= NextPioneerPop;
        if (!Request && Now >= NextSync)
        {
            Poll(Now, bReady, bSlow, *Ledger, Backpack, Player, bBackpackReady, bTurnReady, bEquipmentDropReady, bPioneerPopReady);
        }
        if (bPendingRespawnPause) return;
        if (bCancelFallingDrops && !FallingNobelisks.IsEmpty())
        {
            CancelLastDrop();
            return;
        }
        bCancelFallingDrops = false;
        if (bRequeueFallingDrops && !FallingNobelisks.IsEmpty())
        {
            CancelLastDrop(true);
            return;
        }
        bRequeueFallingDrops = false;
        if (!bBridgeOnline || bRecoveringMobs || bAwaitingRecoveryAck) return;
        if (bReady && bArmed)
        {
            if (ProcessNobeliskImpact(Now) || ProcessNobeliskLaunch(*World, *Player, Now, bSlow)) return;
            if (FrameBudget.CanSpawn(Now) && ProcessPreviewEffects(*World, *Player, Now)) return;
        }
        if (ProcessPlayerAction(Now, bSlow, bBackpackReady, bTurnReady, bEquipmentDropReady, bPioneerPopReady, Backpack, Player, *Controller)) return;
        const bool bForceOnly = !FrameBudget.CanSpawn(Now);
        if (bReady && bArmed && (bSlow || bForceOnly) &&
            (!FallingNobelisks.IsEmpty() || Jobs.ContainsByPredicate([](const FJob& Job) { return Job.IsNobelisk(); })))
            return; // Give active Nobelisks room to finish before adding more mob load.
        if (bReady && Now >= NextCreature && !bForceOnly)
        {
            const FName Pending = Ledger->NextFlierToRestore();
            if (!Pending.IsNone())
            {
                const int32 Index = FindCreatureIndex(Pending.ToString());
                Ledger->RestoreNextFlier(Index == INDEX_NONE ? nullptr : CreatureClasses[Index].Get(), *Player);
                const double Finished = FPlatformTime::Seconds();
                FrameBudget.ReportWork(Finished, Finished - Now);
                NextCreature = Finished + CreatureCapacityRecheck;
                return;
            }
        }
        if (!bReady || !bArmed || RespawnGuard.IsHolding(Now)) return;
        if (bForceOnly)
        {
            if (Now < NextForcedSlowAttempt || !Jobs.ContainsByPredicate([](const FJob& Job) {
                return Job.bForcePlacement || (Job.IsHostile() && Job.Multiplier > 1) || Job.CopiesLeft > 0;
            })) return;
            NextForcedSlowAttempt = Now + FactoryLiveBudget::ForcedHitchInterval;
        }
        ProcessCreatureJobs(*World, *Player, *Ledger, Now, bForceOnly);
    }

    bool ProcessPreviewEffects(UWorld& World, APawn& Player, double Now)
    {
        if (PendingBrownout)
        {
            FBrownoutRequest Entry = MoveTemp(PendingBrownout.GetValue());
            PendingBrownout.Reset();
            AFactoryLiveBrownout* Brownout = AFactoryLiveBrownout::Get(&World);
            LastBrownoutId = MoveTemp(Entry.Id);
            LastBrownoutCode = Brownout ? Brownout->Start(Entry.SwitchTag, Entry.DurationSeconds) : TEXT("switch_unavailable");
            UE_LOG(LogFactoryLive, Display, TEXT("Brownout %s (%s, %ds): %s"),
                *LastBrownoutId, *Entry.SwitchTag, Entry.DurationSeconds, LastBrownoutCode);
        }
        else if (!Salute.Tick(World, Player, Now)) return false;

        const double Finished = FPlatformTime::Seconds();
        FrameBudget.ReportWork(Finished, Finished - Now);
        return true;
    }

    static FFactoryLiveBackpackResult DropRandomEquipment(AFGCharacterPlayer& Player)
    {
        struct FEquipmentItem
        {
            UFGInventoryComponentEquipment* Inventory;
            int32 Index;
            FInventoryStack Stack;
        };
        TArray<FEquipmentItem, TInlineAllocator<8>> Items;
        for (EEquipmentSlot Slot : {EEquipmentSlot::ES_ARMS, EEquipmentSlot::ES_BACK, EEquipmentSlot::ES_LEGS,
                EEquipmentSlot::ES_HEAD, EEquipmentSlot::ES_BODY})
        {
            UFGInventoryComponentEquipment* Inventory = Player.GetEquipmentSlot(Slot);
            if (!Inventory || !Inventory->HasAuthority() || Inventory->IsLocked()) continue;
            for (int32 Index = 0; Index < Inventory->GetSizeLinear(); ++Index)
            {
                FInventoryStack Stack;
                if (!Inventory->GetStackFromIndex(Index, Stack) || !Stack.HasItems() || Stack.Item.LegacyItemStateActor) continue;
                const UClass* ItemClass = Stack.Item.GetItemClass();
                if (ItemClass && ItemClass->IsChildOf(UFGEquipmentDescriptor::StaticClass()))
                    Items.Add({Inventory, Index, MoveTemp(Stack)});
            }
        }
        if (Items.IsEmpty()) return {TEXT("no_equipment")};
        const FVector Location = Player.GetInventoryDropLocation();
        if (Location.ContainsNaN() || FVector::DistSquared(Location, Player.GetActorLocation()) > FMath::Square(600.0))
            return {TEXT("drop_location_unavailable")};

        const FEquipmentItem& Choice = Items[FMath::RandHelper(Items.Num())];
        FInventoryStack Drop = Choice.Stack;
        Drop.NumItems = 1;
        UWorld* World = Player.GetWorld();
        AFGItemPickup_Spawnable* Pickup = AFGItemPickup_Spawnable::CreateItemDrop(
            World, Drop, Location, FRotator::ZeroRotator, nullptr, World->PersistentLevel);
        if (!IsValid(Pickup)) return {TEXT("drop_failed")};

        Choice.Inventory->RemoveFromIndex(Choice.Index, 1);
        FInventoryStack Remaining;
        Choice.Inventory->GetStackFromIndex(Choice.Index, Remaining);
        if (Remaining.NumItems != Choice.Stack.NumItems - 1)
        {
            Pickup->Destroy();
            return {TEXT("drop_failed")};
        }
        return {TEXT("dropped"), 1};
    }

    bool ProcessPlayerAction(double Now, bool bSlow, bool bBackpackReady, bool bTurnReady, bool bEquipmentDropReady,
        bool bPioneerPopReady, AFactoryLiveBackpack* Backpack, AFGCharacterPlayer* Player, APlayerController& Controller)
    {
        if (!PendingBackpack) return false;
        const bool bTurn = PendingBackpack->Action == TEXT("turn-around");
        const bool bDrop = PendingBackpack->Action == TEXT("equipment-drop");
        const bool bPop = PendingBackpack->Action == TEXT("pioneer-pop");
        const bool bReady = bTurn ? bArmed && bTurnReady :
            bDrop ? bArmed && bEquipmentDropReady : bPop ? bArmed && bPioneerPopReady : bBackpackReady;
        if (!bReady || bSlow || Now < PendingBackpack->RetryAt ||
            (bTurn && Now < NextTurnAround) || (bDrop && Now < NextEquipmentDrop)) return false;
        FFactoryLiveBackpackResult Result{};
        if (bTurn)
        {
            FRotator View = Controller.GetControlRotation();
            View.Yaw = FRotator::NormalizeAxis(View.Yaw + 180.0);
            Controller.SetControlRotation(View);
            NextTurnAround = Now + TurnAroundInterval;
            Result = {TEXT("turned")};
        }
        else if (bDrop)
        {
            Result = DropRandomEquipment(*Player);
            if (FCString::Strcmp(Result.Code, TEXT("dropped")) == 0) NextEquipmentDrop = Now + EquipmentDropInterval;
        }
        else if (bPop)
        {
            // Preserve horizontal momentum and replace Z so boosts cannot build unbounded speed.
            Player->LaunchCharacter(FVector(0.0, 0.0, PendingBackpack->PopVelocity), false, true);
            UE_LOG(LogFactoryLive, Display, TEXT("Pioneer Pop upward launch speed: %.0f cm/s"), PendingBackpack->PopVelocity);
            NextPioneerPop = Now + PioneerPopInterval;
            Result = {TEXT("popped")};
        }
        else
        {
            Result = Backpack->Execute(*Player, PendingBackpack->Action);
        }
        const double Finished = FPlatformTime::Seconds();
        FrameBudget.ReportWork(Finished, Finished - Now);
        const FStringView Code(Result.Code);
        if (Code == TEXT("drop_location_unavailable") || Code == TEXT("drop_failed") || Code == TEXT("inventory_locked") ||
            Code == TEXT("inventory_unavailable"))
        {
            PendingBackpack->RetryAt = Finished + 1.0;
            return false;
        }
        LastBackpackId = MoveTemp(PendingBackpack->Id);
        LastBackpackAction = MoveTemp(PendingBackpack->Action);
        PendingBackpack.Reset();
        LastBackpackCode = Result.Code;
        LastBackpackStacks = Result.Stacks;
        UE_LOG(LogFactoryLive, Display, TEXT("Player action %s: %s (%d stacks)"),
            *LastBackpackAction, *LastBackpackCode, LastBackpackStacks);
        return true;
    }

    void ResolveNobeliskDrop(int32 DropIndex, bool bRetry, double RetryAt)
    {
        const FString Id = FallingNobelisks[DropIndex].JobId;
        FallingNobelisks.RemoveAt(DropIndex, EAllowShrinking::No);
        const int32 JobIndex = Jobs.IndexOfByPredicate([&Id](const FJob& Job) { return Job.Id == Id; });
        if (JobIndex == INDEX_NONE) return; // An explicit disarm has already cleared the job.
        FJob& Job = Jobs[JobIndex];
        if (bRetry)
        {
            ++Job.Remaining;
            Job.bHasFireworkOrigin = false;
            Job.RetryAt = FMath::Max(Job.RetryAt, RetryAt);
        }
        else if (Job.Remaining == 0 && !FallingNobelisks.ContainsByPredicate(
            [&Id](const FFallingNobelisk& Drop) { return Drop.JobId == Id; }))
        {
            UE_LOG(LogFactoryLive, Display, TEXT("Finished all Nobelisk impacts for job %s"), *Id);
            Jobs.RemoveAt(JobIndex);
        }
    }

    bool ProcessNobeliskImpact(double Now)
    {
        for (int32 Index = 0; Index < FallingNobelisks.Num(); ++Index)
        {
            const FFallingNobelisk& Drop = FallingNobelisks[Index];
            AFGStickyExplosive* Actor = Drop.Actor.Get();
            const bool bExploded = Actor && ExplodedFlag->GetPropertyValue_InContainer(Actor);
            const bool bHit = Drop.Impact->HasImpact();
            if (bExploded)
            {
                ++ImpactedNobelisks;
                ResolveNobeliskDrop(Index, false, 0);
                return true;
            }
            if (!Actor || (Now >= Drop.Expires && !bHit))
            {
                if (Actor) Actor->Destroy();
                ++ExpiredNobelisks;
                ResolveNobeliskDrop(Index, true, Now + 0.85);
                return true;
            }
            if (!bHit || (Drop.bFireworks && Now < NextFireworkImpact)) continue;

            const int32 TypeIndex = Drop.TypeIndex;
            const FNobeliskType& Type = NobeliskTypes[TypeIndex];
            const bool bMoreNukesInWave = Drop.bMoreNukesInWave;
            const bool bFireworks = Drop.bFireworks;
            const bool bUseRegularRecovery = !bFireworks || TypeIndex == NukeTypeIndex;
            Actor->TriggerSecondary();
            ++ImpactedNobelisks;
            ResolveNobeliskDrop(Index, false, 0);
            const double Finished = FPlatformTime::Seconds();
            FrameBudget.ReportWork(Finished, Finished - Now);
            if (bFireworks) NextFireworkImpact = Finished + FrameBudget.SpawnDelay(FactoryLiveFireworks::ImpactInterval);
            if (bUseRegularRecovery)
            {
                NextNobelisk = FMath::Max(NextNobelisk, Finished + Type.Recovery);
                if (!bMoreNukesInWave) NextNobeliskType[TypeIndex] = Finished + Type.RepeatInterval;
            }
            return true;
        }
        return false;
    }

    void StartBundledBridge()
    {
        if (bBundledBridgeAttempted || BundledBridgeDirectory.IsEmpty()) return;
        bBundledBridgeAttempted = true;
        const FString Runtime = FPaths::Combine(BundledBridgeDirectory, TEXT("node.exe"));
        const FString Script = FPaths::Combine(BundledBridgeDirectory, TEXT("bridge.mjs"));
        if (!IFileManager::Get().FileExists(*Runtime) || !IFileManager::Get().FileExists(*Script)) return;
        const FString Arguments = FString::Printf(TEXT("\"%s\" serve-host %u"), *Script, FPlatformProcess::GetCurrentProcessId());
        BundledBridge = FPlatformProcess::CreateProc(*Runtime, *Arguments, false, true, true, nullptr, 0, *BundledBridgeDirectory, nullptr);
        if (!BundledBridge.IsValid()) UE_LOG(LogFactoryLive, Warning, TEXT("Could not start the bundled Factory Live bridge"));
    }

    void StopBundledBridge()
    {
        if (BundledBridge.IsValid())
        {
            if (FPlatformProcess::IsProcRunning(BundledBridge)) FPlatformProcess::TerminateProc(BundledBridge);
            FPlatformProcess::CloseProc(BundledBridge);
            BundledBridge.Reset();
        }
        bBundledBridgeAttempted = false;
    }

    bool LoadLink()
    {
        const int64 Size = IFileManager::Get().FileSize(*LinkPath);
        FString Text;
        TSharedPtr<FJsonObject> Json;
        int32 Port = 0;
        FString Token;
        if (Size <= 0 || Size > 4096 || !FFileHelper::LoadFileToString(Text, *LinkPath) || !ReadJson(Text, Json) ||
            !Json->TryGetNumberField(TEXT("port"), Port) || Port < 1024 || Port > 65535 ||
            !Json->TryGetStringField(TEXT("gameToken"), Token) || Token.Len() != 64)
        {
            return false;
        }
        for (const TCHAR Char : Token)
        {
            if (!FChar::IsHexDigit(Char)) return false;
        }
        Endpoint = FString::Printf(TEXT("http://127.0.0.1:%d/v1/game"), Port);
        GameToken = MoveTemp(Token);
        return true;
    }

    void Poll(double Now, bool bReady, bool bSlow, AFactoryLiveMobLedger& Ledger,
        const AFactoryLiveBackpack* Backpack, const AFGCharacterPlayer* Player, bool bBackpackReady, bool bTurnReady,
        bool bEquipmentDropReady, bool bPioneerPopReady)
    {
        NextSync = Now + 0.4;
        if (GameToken.IsEmpty() && !LoadLink())
        {
            NextSync = Now + 2.0;
            return;
        }
        const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("session"), Session);
        Body->SetStringField(TEXT("ack"), LastAccepted);
        Body->SetBoolField(TEXT("ready"), bReady);
        Body->SetBoolField(TEXT("forcePlacementSupported"), true);
        Body->SetBoolField(TEXT("stackedSpawns"), true);
        Body->SetNumberField(TEXT("maxHostileMultiplier"), 1600);
        Body->SetBoolField(TEXT("safeZoneEnabled"), bSafeZoneEnabled);
        Body->SetBoolField(TEXT("waitingForHostileKill"), false);
        if (RespawnGuard.IsHolding(Now)) Body->SetBoolField(TEXT("respawning"), true);
        Body->SetBoolField(TEXT("slow"), bSlow);
        Body->SetBoolField(TEXT("pacedNobelisks"), true);
        const TSharedRef<FJsonObject> Recovery = MakeShared<FJsonObject>();
        Recovery->SetStringField(TEXT("id"), MobRecoveryId);
        Recovery->SetBoolField(TEXT("running"), Ledger.IsRecoveringMobs());
        Recovery->SetBoolField(TEXT("keepArmed"), true);
        Recovery->SetNumberField(TEXT("removed"), Ledger.GetRecoveredMobCount());
        Recovery->SetNumberField(TEXT("failed"), Ledger.GetRecoveryFailureCount());
        Body->SetObjectField(TEXT("mobRecovery"), Recovery);
        Body->SetNumberField(TEXT("free"), MaxJobs - Jobs.Num());
        Body->SetNumberField(TEXT("active"), Ledger.GetAliveCount());
        const FPendingWork Work = GetPendingWork();
        const TSharedRef<FJsonObject> Pending = MakeShared<FJsonObject>();
        Pending->SetNumberField(TEXT("creatures"), Work.Creatures);
        Pending->SetNumberField(TEXT("cluster"), Work.Nobelisks);
        Pending->SetNumberField(TEXT("nuke"), Work.Nukes);
        if (Work.bFireworks) Pending->SetBoolField(TEXT("fireworks"), true);
        Body->SetObjectField(TEXT("pending"), Pending);
        TArray<TSharedPtr<FJsonValue>> CreatureJobs;
        if (Work.Creatures > 0)
        {
            const int32 LivingCost = Ledger.GetLivingCost();
            const int32 OccupiedCost = Ledger.GetOccupiedCost();
            for (const FJob& Job : Jobs)
            {
                if (Job.IsNobelisk()) continue;
                const TCHAR* State = TEXT("running");
                const bool bBruteForce = Job.IsHostile() && (Job.bForcePlacement || Job.Multiplier > 1);
                if (!bReady) State = TEXT("waiting_for_game");
                else if (!bBruteForce && (bWorldCreatureCapacityBlocked ||
                    (Job.IsHatcher() && Ledger.GetLivingHatchers() >= HatcherCapacity) ||
                    !FactoryLiveBudget::HasCreatureCapacity(LivingCost, OccupiedCost, Job.CreatureCost)))
                    State = TEXT("mob_capacity");
                else if (Job.ConsecutiveFailures > 0) State = TEXT("placement");
                CreatureJobs.Add(MakeShared<FJsonValueObject>(MakeCreatureJobStatus(Job, State)));
            }
        }
        Body->SetArrayField(TEXT("creatureJobs"), MoveTemp(CreatureJobs));
        if (LastCreatureJobState)
        {
            Body->SetObjectField(TEXT("lastCreatureJob"), MakeCreatureJobStatus(LastCreatureJob, LastCreatureJobState));
        }
        Body->SetBoolField(TEXT("turnReady"), bTurnReady);
        Body->SetBoolField(TEXT("equipmentDropReady"), bEquipmentDropReady);
        Body->SetBoolField(TEXT("pioneerPopReady"), bPioneerPopReady);
        if (Salute.IsAvailable())
        {
            Body->SetNumberField(TEXT("saluteFree"), FFactoryLiveSalute::MaxQueued - Salute.GetPending());
            Body->SetNumberField(TEXT("saluteHeld"), Salute.GetHeld());
        }
        if (Salute.SupportsShows())
            Body->SetBoolField(TEXT("saluteShows"), true);
        if (const AFactoryLiveBrownout* Brownout = AFactoryLiveBrownout::Get(ActiveWorld.Get());
            Brownout && Brownout->HasActorBegunPlay())
        {
            Body->SetBoolField(TEXT("brownoutReady"), !PendingBrownout && !Brownout->IsActive());
            Body->SetBoolField(TEXT("brownoutActive"), Brownout->IsActive());
        }
        if (LastBrownoutCode)
        {
            const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
            Result->SetStringField(TEXT("id"), LastBrownoutId);
            Result->SetStringField(TEXT("code"), LastBrownoutCode);
            Body->SetObjectField(TEXT("lastBrownout"), Result);
        }
        Body->SetBoolField(TEXT("mixedCreatures"), true);
        TArray<TSharedPtr<FJsonValue>> AvailableCreatures;
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(CreatureTypes); ++Index)
        {
            if (CreatureClasses[Index].IsValid()) AvailableCreatures.Add(MakeShared<FJsonValueString>(CreatureTypes[Index].Name));
        }
        Body->SetArrayField(TEXT("creatureTypes"), MoveTemp(AvailableCreatures));
        if (CreatureClasses[FindCreatureIndex(TEXT("crab-hatcher"))].IsValid() ||
            CreatureClasses[FindCreatureIndex(TEXT("elite-hatcher"))].IsValid())
        {
            const TSharedRef<FJsonObject> Hatchers = MakeShared<FJsonObject>();
            Hatchers->SetNumberField(TEXT("alive"), Ledger.GetLivingHatchers());
            Hatchers->SetNumberField(TEXT("pending"), Work.Hatchers);
            Hatchers->SetNumberField(TEXT("capacity"), HatcherCapacity);
            Body->SetObjectField(TEXT("hatcherTrial"), Hatchers);
        }
        TArray<TSharedPtr<FJsonValue>> Types;
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(NobeliskTypes); ++Index)
        {
            if (NobeliskAmmo[Index].IsValid()) Types.Add(MakeShared<FJsonValueString>(NobeliskTypes[Index].Name));
        }
        if (HasFireworkTypes()) Body->SetBoolField(TEXT("nobeliskChaos"), true);
        Body->SetArrayField(TEXT("nobeliskTypes"), MoveTemp(Types));
        Body->SetNumberField(TEXT("nobeliskCapacity"), FactoryLiveBudget::MaxPendingNobelisks);
        const TSharedRef<FJsonObject> Drops = MakeShared<FJsonObject>();
        Drops->SetNumberField(TEXT("launched"), LaunchedNobelisks);
        Drops->SetNumberField(TEXT("impacted"), ImpactedNobelisks);
        Drops->SetNumberField(TEXT("expired"), ExpiredNobelisks);
        Drops->SetNumberField(TEXT("cancelled"), CancelledNobelisks);
        Drops->SetNumberField(TEXT("inFlight"), FallingNobelisks.Num());
        Body->SetObjectField(TEXT("nobelisks"), Drops);
        const TSharedRef<FJsonObject> Mobs = MakeShared<FJsonObject>();
        Mobs->SetNumberField(TEXT("spawned"), Ledger.GetSpawnedCount());
        Mobs->SetNumberField(TEXT("killed"), Ledger.GetKilledCount());
        Mobs->SetNumberField(TEXT("missing"), Ledger.GetMissingCount());
        Mobs->SetNumberField(TEXT("despawned"), Ledger.GetDespawnedCount());
        Body->SetObjectField(TEXT("mobs"), Mobs);
        if (Backpack || !LastBackpackId.IsEmpty())
        {
            const FString Owner = Player ? AFactoryLiveBackpack::GetPlayerKey(*Player) : FString();
            const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
            Data->SetBoolField(TEXT("ready"), bBackpackReady);
            Data->SetBoolField(TEXT("snapshot"), Backpack && Backpack->HasSnapshot(Owner));
            Data->SetBoolField(TEXT("recovery"), Backpack && Backpack->HasRecovery(Owner));
            if (!LastBackpackId.IsEmpty())
            {
                const TSharedRef<FJsonObject> Last = MakeShared<FJsonObject>();
                Last->SetStringField(TEXT("id"), LastBackpackId);
                Last->SetStringField(TEXT("action"), LastBackpackAction);
                Last->SetStringField(TEXT("code"), LastBackpackCode);
                Last->SetNumberField(TEXT("stacks"), LastBackpackStacks);
                Data->SetObjectField(TEXT("last"), Last);
            }
            Body->SetObjectField(TEXT("backpack"), Data);
        }
        FString Payload;
        FJsonSerializer::Serialize(Body, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Payload));

        Request = FHttpModule::Get().CreateRequest();
        Request->SetURL(Endpoint);
        Request->SetVerb(TEXT("POST"));
        Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
        Request->SetHeader(TEXT("Authorization"), FString(TEXT("Bearer ")) + GameToken);
        Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
        Request->SetTimeout(1.5f);
        Request->SetContentAsString(Payload);
        Request->OnProcessRequestComplete().BindRaw(this, &FFactoryLiveModule::OnSync);
        if (!Request->ProcessRequest()) Request.Reset();
    }

    void OnSync(FHttpRequestPtr Completed, FHttpResponsePtr Response, bool bSuccess)
    {
        if (Completed != Request) return;
        Request.Reset();
        if (!bSuccess || !Response || Response->GetResponseCode() != 200)
        {
            if (!Response || Response->GetResponseCode() == 401) GameToken.Reset();
            return;
        }
        if (Response->GetContent().Num() > 4096) return;
        TSharedPtr<FJsonObject> Json;
        FString NewEpoch;
        bool bRemoteArmed = false;
        if (!ReadJson(Response->GetContentAsString(), Json) ||
            !Json->TryGetBoolField(TEXT("armed"), bRemoteArmed) ||
            !Json->TryGetStringField(TEXT("epoch"), NewEpoch) || NewEpoch.Len() != 36) return;

        LastSync = FPlatformTime::Seconds();
        if (NewEpoch != Epoch)
        {
            ClearQueuedEffects();
            LastAccepted.Reset();
            Epoch = MoveTemp(NewEpoch);
        }
        FString RecoveryRequest;
        FGuid RequestedId;
        AFactoryLiveMobLedger* Ledger = AFactoryLiveMobLedger::Get(ActiveWorld.Get());
        if (Ledger && !Ledger->IsRecoveringMobs() &&
            Json->TryGetStringField(TEXT("recoverMobs"), RecoveryRequest) && RecoveryRequest != MobRecoveryId &&
            FGuid::ParseExact(RecoveryRequest, EGuidFormats::DigitsWithHyphens, RequestedId))
        {
            StartMobRecovery(*Ledger, RecoveryRequest);
        }
        FString RecoveryAck;
        if (bAwaitingRecoveryAck && Json->TryGetStringField(TEXT("recoveryAck"), RecoveryAck) && RecoveryAck == MobRecoveryId)
            bAwaitingRecoveryAck = false;
        if (!bRemoteArmed && bArmed) Disarm();
        if (bAwaitingRecoveryAck || (Ledger && Ledger->IsRecoveringMobs())) return;
        if (bRemoteArmed && !bArmed)
        {
            UE_LOG(LogFactoryLive, Display, TEXT("Stream effects armed"));
            bArmed = true;
        }
        if (RespawnGuard.IsHolding(LastSync)) return;
        const TSharedPtr<FJsonObject>* BackpackCommand = nullptr;
        if (Json->TryGetObjectField(TEXT("backpackCommand"), BackpackCommand) && BackpackCommand &&
            BackpackCommand->IsValid() && !PendingBackpack)
        {
            FBackpackCommand Command;
            if ((*BackpackCommand)->TryGetStringField(TEXT("id"), Command.Id) && Command.Id.Len() == 36 &&
                Command.Id != LastBackpackId && (*BackpackCommand)->TryGetStringField(TEXT("action"), Command.Action) &&
                (Command.Action == TEXT("snapshot") || Command.Action == TEXT("restore") || Command.Action == TEXT("undo") ||
                    (bRemoteArmed && (Command.Action == TEXT("turn-around") || Command.Action == TEXT("equipment-drop") ||
                        Command.Action == TEXT("pioneer-pop")))))
            {
                bool bValid = true;
                if (Command.Action == TEXT("pioneer-pop"))
                {
                    Command.PopVelocity = StandardPioneerPopSpeed;
                    if ((*BackpackCommand)->HasField(TEXT("strength")))
                    {
                        FString Strength;
                        if (!(*BackpackCommand)->TryGetStringField(TEXT("strength"), Strength)) bValid = false;
                        else if (Strength == TEXT("small")) Command.PopVelocity = 950.0;
                        else if (Strength == TEXT("high")) Command.PopVelocity = 2000.0;
                        else if (Strength == TEXT("5x")) Command.PopVelocity = StandardPioneerPopSpeed * 5.0;
                        else if (Strength == TEXT("20x")) Command.PopVelocity = StandardPioneerPopSpeed * 20.0;
                        else bValid = Strength == TEXT("standard");
                    }
                }
                if (bValid) PendingBackpack.Emplace(MoveTemp(Command));
            }
        }
        if (!bRemoteArmed) return;
        const TSharedPtr<FJsonObject>* Job = nullptr;
        if (Json->TryGetObjectField(TEXT("job"), Job) && Job && Job->IsValid())
        {
            ReceiveJob(**Job);
        }
    }

    void ReceiveJob(const FJsonObject& Json)
    {
        FJob Job;
        FString Effect;
        if (!Json.TryGetStringField(TEXT("id"), Job.Id) || Job.Id.Len() != 36 || Job.Id == LastAccepted ||
            !Json.TryGetStringField(TEXT("effect"), Effect)) return;
        if (Effect == TEXT("salute"))
        {
            FString Show = TEXT("mixed");
            if (Json.HasField(TEXT("show")) && !Json.TryGetStringField(TEXT("show"), Show)) return;
            if (Json.TryGetNumberField(TEXT("count"), Job.Remaining) && Salute.Queue(Show, Job.Remaining))
            {
                LastAccepted = Job.Id;
                UE_LOG(LogFactoryLive, Display, TEXT("Accepted Pioneer Salute %s (%d fireworks, %s)"),
                    *Job.Id, Job.Remaining, *Show);
            }
            return;
        }
        if (Effect == TEXT("brownout"))
        {
            FBrownoutRequest Entry;
            if (!PendingBrownout && Json.TryGetStringField(TEXT("switchTag"), Entry.SwitchTag) &&
                !Entry.SwitchTag.IsEmpty() && Entry.SwitchTag.Len() <= 40 &&
                Json.TryGetNumberField(TEXT("durationSeconds"), Entry.DurationSeconds) &&
                Entry.DurationSeconds >= 1 && Entry.DurationSeconds <= 30)
            {
                LastAccepted = Job.Id;
                Entry.Id = MoveTemp(Job.Id);
                PendingBrownout.Emplace(MoveTemp(Entry));
            }
            return;
        }
        if (!Json.TryGetNumberField(TEXT("count"), Job.Remaining) || Job.Remaining < 1) return;
        if (Jobs.Num() >= MaxJobs) return;
        Job.Requested = Job.Remaining;
        const FPendingWork Work = GetPendingWork();
        if (Effect == TEXT("creatures"))
        {
            FString Creature;
            if (!Json.TryGetStringField(TEXT("creature"), Creature) ||
                Job.Remaining > FactoryLiveBudget::MaxPendingCreatures - Work.Creatures) return;
            Job.CreatureIndex = FindCreatureIndex(Creature);
            if (Job.CreatureIndex == INDEX_NONE || !CreatureClasses[Job.CreatureIndex].IsValid()) return;
            if (Json.HasField(TEXT("multiplier")) &&
                (!Json.TryGetNumberField(TEXT("multiplier"), Job.Multiplier) || Job.Multiplier < 1 ||
                 Job.Multiplier > 1600 || !Job.IsHostile())) return;
            Json.TryGetBoolField(TEXT("force"), Job.bForcePlacement);
            if (Job.bForcePlacement && !Job.IsHostile()) return;
            if (Job.IsHatcher() && !Job.bForcePlacement && Job.Multiplier == 1)
            {
                const AFactoryLiveMobLedger* Ledger = AFactoryLiveMobLedger::Get(ActiveWorld.Get());
                if (!Ledger || Job.Remaining > HatcherCapacity - Ledger->GetLivingHatchers() - Work.Hatchers) return;
            }
            const TArray<TSharedPtr<FJsonValue>>* Variants = nullptr;
            if (Json.TryGetArrayField(TEXT("variants"), Variants))
            {
                if (CreatureTypes[Job.CreatureIndex].Kind != ECreatureKind::Hostile || !Variants || Variants->IsEmpty() || Variants->Num() > 8) return;
                for (const TSharedPtr<FJsonValue>& Variant : *Variants)
                {
                    FString Name;
                    if (!Variant.IsValid() || !Variant->TryGetString(Name)) return;
                    const int32 Index = FindCreatureIndex(Name);
                    if (Index == INDEX_NONE || CreatureTypes[Index].Kind != ECreatureKind::Hostile || !CreatureClasses[Index].IsValid()) return;
                    Job.CreatureVariants.AddUnique(Index);
                }
                for (int32 Index = Job.CreatureVariants.Num() - 1; Index > 0; --Index)
                    Job.CreatureVariants.Swap(Index, FMath::RandRange(0, Index));
            }
            Job.CreatureCost = AFactoryLiveMobLedger::GetCreatureCost(FName(CreatureTypes[Job.CurrentCreatureIndex()].Name));
        }
        else
        {
            FString Variant;
            if (Effect == TEXT("cluster")) Variant = TEXT("cluster");
            else if (Effect != TEXT("nobelisk") || !Json.TryGetStringField(TEXT("nobelisk"), Variant)) return;
            if (Variant == TEXT("fireworks"))
            {
                if (Job.Remaining != FactoryLiveFireworks::DropCount || Work.Nobelisks != 0 || !HasFireworkTypes()) return;
                Job.bFireworks = true;
            }
            else
            {
                if (Work.bFireworks || Job.Remaining > FactoryLiveBudget::MaxPendingNobelisks - Work.Nobelisks) return;
                for (int32 Index = 0; Index < UE_ARRAY_COUNT(NobeliskTypes); ++Index)
                {
                    if (Variant == NobeliskTypes[Index].Name) Job.NobeliskIndex = Index;
                }
                if (!Job.IsNobelisk() || !NobeliskAmmo[Job.NobeliskIndex].IsValid()) return;
                if (Job.Remaining > NobeliskTypes[Job.NobeliskIndex].MaxPerJob) return;
                if (Job.IsNuke() && Work.Nukes > 0) return;
            }
        }
        Job.PlacementAngle = FMath::FRandRange(0.0f, 360.0f);
        LastAccepted = Job.Id;
        const TCHAR* Type = TEXT("fireworks");
        if (!Job.bFireworks) Type = Job.IsNobelisk() ? NobeliskTypes[Job.NobeliskIndex].Name : CreatureTypes[Job.CreatureIndex].Name;
        UE_LOG(LogFactoryLive, Display, TEXT("Accepted %s (%s, %s, %d)"), *Job.Id, *Effect, Type, Job.Remaining);
        Jobs.Add(MoveTemp(Job));
    }

    FPendingWork GetPendingWork() const
    {
        FPendingWork Work;
        Work.Nobelisks = FallingNobelisks.Num();
        for (const FFallingNobelisk& Drop : FallingNobelisks)
        {
            if (Drop.TypeIndex == NukeTypeIndex) ++Work.Nukes;
            Work.bFireworks |= Drop.bFireworks;
        }
        for (const FJob& Job : Jobs)
        {
            if (Job.IsNobelisk())
            {
                Work.Nobelisks += Job.Remaining;
                Work.bFireworks |= Job.bFireworks;
                if (Job.bFireworks && Job.Remaining > 0) ++Work.Nukes;
                if (Job.IsNuke()) Work.Nukes += Job.Remaining;
            }
            else
            {
                Work.Creatures += Job.Remaining;
                if (Job.IsHatcher()) Work.Hatchers += Job.Remaining - (Job.CopiesLeft > 0 ? 1 : 0);
            }
        }
        return Work;
    }

    static TSharedRef<FJsonObject> MakeCreatureJobStatus(const FJob& Job, const TCHAR* State)
    {
        const TSharedRef<FJsonObject> Status = MakeShared<FJsonObject>();
        Status->SetStringField(TEXT("id"), Job.Id);
        Status->SetStringField(TEXT("creature"), CreatureTypes[Job.CreatureIndex].Name);
        Status->SetStringField(TEXT("state"), State);
        Status->SetNumberField(TEXT("requested"), Job.Requested);
        Status->SetNumberField(TEXT("spawned"), Job.Requested - Job.Remaining);
        Status->SetNumberField(TEXT("remaining"), Job.Remaining);
        Status->SetNumberField(TEXT("consecutivePlacementFailures"), Job.ConsecutiveFailures);
        return Status;
    }

    void RecordCreatureJobResult(const FJob& Job, const TCHAR* State)
    {
        if (Job.IsNobelisk()) return;
        LastCreatureJob = Job;
        LastCreatureJobState = State;
    }

    bool ProcessNobeliskLaunch(UWorld& World, AFGCharacterPlayer& Player, double Now, bool bSlow)
    {
        if (Now < NextNobelisk) return false;
        const int32 Index = Jobs.IndexOfByPredicate([&](const FJob& Job) {
            if (!Job.IsNobelisk() || Job.Remaining <= 0 || Now < Job.RetryAt) return false;
            if (Job.bFireworks) return Job.Remaining > 1 || Now >= NextNobeliskType[NukeTypeIndex];
            return Now >= NextNobeliskType[Job.NobeliskIndex];
        });
        // Let a heavy drop at the head of the queue start after the standard drops land.
        if (Index == INDEX_NONE || !CanLaunchNobelisk(Jobs[Index], bSlow)) return false;

        FJob& Job = Jobs[Index];
        const bool bLaunched = SpawnNobelisk(World, Player, Job, Now);
        ++Job.PlacementIndex;
        const double Finished = FPlatformTime::Seconds();
        FrameBudget.ReportWork(Finished, Finished - Now);
        if (bLaunched)
        {
            --Job.Remaining;
            Job.ConsecutiveFailures = 0;
        }
        else
        {
            Job.ConsecutiveFailures = FMath::Min(Job.ConsecutiveFailures + 1, MaxPlacementFailures);
            Job.RetryAt = Finished + FrameBudget.PlacementRetryDelay(Job.ConsecutiveFailures);
        }
        if (Job.bFireworks)
        {
            const int32 Launched = Job.Requested - Job.Remaining;
            const double Interval = bLaunched ? FactoryLiveFireworks::DelayAfterLaunch(Launched) : FactoryLiveFireworks::LaunchInterval;
            NextNobelisk = Finished + FrameBudget.SpawnDelay(Interval);
        }
        else NextNobelisk = Finished + (bSlow ? 0.75 : NobeliskLaunchInterval);
        // Keep the job until its last projectile has resolved.
        return true;
    }

    void ProcessCreatureJobs(UWorld& World, AFGCharacterPlayer& Player, AFactoryLiveMobLedger& Ledger, double Now, bool bForceOnly)
    {
        if (Jobs.IsEmpty() || Now < NextCreature) return;
        // When the world is full, recheck at a fixed rate instead of querying AI each frame.
        NextCreature = Now + CreatureCapacityRecheck;
        const int32 OccupiedCost = Ledger.GetOccupiedCost();
        const int32 LivingCost = Ledger.GetLivingCost();
        const bool bHatcherSlotFree = Ledger.GetLivingHatchers() < HatcherCapacity;
        const FVector PlayerLocation = Player.GetActorLocation();
        const uint64 HostileDeaths = Ledger.GetHostileDeaths();
        for (FJob& Job : Jobs)
        {
            if (Job.PlacementBlockedAtDeaths.IsSet() &&
                (Job.PlacementBlockedAtDeaths.GetValue() != HostileDeaths ||
                    FVector::DistSquared(PlayerLocation, Job.PlacementBlockedNear) >= FMath::Square(PlacementRetryMoveDistance)))
                ReleasePlacementBackoff(Job, Now);
        }
        const int32 Index = Jobs.IndexOfByPredicate([&](const FJob& Job) {
            if (Job.IsNobelisk() || Job.Remaining <= 0 || Now < Job.RetryAt) return false;
            const bool bBruteForce = Job.IsHostile() && (Job.bForcePlacement || Job.Multiplier > 1);
            if (Job.CopiesLeft == 0 && !bBruteForce && bForceOnly) return false;
            return (bBruteForce || Job.CopiesLeft > 0 || !Job.IsHatcher() || bHatcherSlotFree) &&
                (Job.Multiplier > 1 || Job.bForcePlacement || FactoryLiveBudget::HasCreatureCapacity(LivingCost, OccupiedCost, Job.CreatureCost));
        });
        if (Index == INDEX_NONE) return;
        const AFGCreatureSubsystem* Population = AFGCreatureSubsystem::Get(&World);
        bWorldCreatureCapacityBlocked = !Population ||
            Population->GetNumActiveCreatures(true) >= FactoryLiveBudget::MaxWorldCreatures;
        const FJob& Candidate = Jobs[Index];
        const bool bBruteForce = Candidate.IsHostile() && (Candidate.bForcePlacement || Candidate.Multiplier > 1);
        if (bWorldCreatureCapacityBlocked && Candidate.CopiesLeft == 0 && !bBruteForce) return;

        FJob Job = MoveTemp(Jobs[Index]);
        Jobs.RemoveAt(Index);
        const bool bContinuingStack = Job.CopiesLeft > 0;
        const bool bSpawned = bContinuingStack || SpawnCreature(World, Player, Ledger, Job);
        if (bSpawned && Job.Multiplier > 1)
        {
            if (!bContinuingStack) Job.CopiesLeft = Job.Multiplier - 1;
            // A forced hostile group runs up to 20 actors per pass, including the base.
            // Unfinished copies stay on the job and retry without recreating earlier actors.
            const bool bHostileStack = Job.IsHostile();
            const int32 CopyLimit = bHostileStack ? (bContinuingStack ? 20 : 19) : 8;
            for (int32 I = 0; I < CopyLimit && Job.CopiesLeft > 0 && !bPendingRespawnPause; ++I)
            {
                if (!bHostileStack && I > 0 && FPlatformTime::Seconds() - Now >= 0.003) break;
                if (!SpawnCreature(World, Player, Ledger, Job))
                {
                    Job.RetryAt = FPlatformTime::Seconds() + 0.18;
                    break;
                }
                --Job.CopiesLeft;
            }
        }
        ++Job.PlacementIndex;
        const double Finished = FPlatformTime::Seconds();
        FrameBudget.ReportWork(Finished, Finished - Now);
        if (bSpawned)
        {
            if (Job.CopiesLeft == 0) --Job.Remaining;
            Job.ConsecutiveFailures = 0;
            if (Job.PlacementBlockedAtDeaths.IsSet())
            {
                ReleasePlacementBackoff(Job, Finished);
                UE_LOG(LogFactoryLive, Display, TEXT("Resumed blocked placement for job %s"), *Job.Id);
            }
            if (!Job.CreatureVariants.IsEmpty() && Job.Remaining > 0)
                Job.CreatureCost = AFactoryLiveMobLedger::GetCreatureCost(FName(CreatureTypes[Job.CurrentCreatureIndex()].Name));
        }
        else
        {
            // The heartbeat represents 32 or more failures as 32.
            Job.ConsecutiveFailures = FMath::Min(Job.ConsecutiveFailures + 1, MaxPlacementFailures);
            Job.RetryAt = Finished + FrameBudget.PlacementRetryDelay(Job.ConsecutiveFailures);
        }
        NextCreature = Finished + FrameBudget.SpawnDelay(FactoryLiveBudget::CreatureSpawnInterval);
        if (!bSpawned && bSafeZoneEnabled && Job.IsHostile() && !Job.bForcePlacement && Job.Multiplier == 1 &&
            Job.ConsecutiveFailures >= MaxPlacementFailures)
        {
            if (!Job.PlacementBlockedAtDeaths.IsSet())
            {
                Job.PlacementBlockedAtDeaths = HostileDeaths;
                Job.PlacementBlockedNear = PlayerLocation;
                UE_LOG(LogFactoryLive, Display, TEXT("Job %s exhausted its placement search; retrying automatically in %.0fs"),
                    *Job.Id, BlockedPlacementRetrySeconds);
            }
            Job.RetryAt = Finished + BlockedPlacementRetrySeconds;
        }
        if (Job.Remaining > 0)
        {
            Jobs.Add(MoveTemp(Job));
        }
        else
        {
            RecordCreatureJobResult(Job, TEXT("completed"));
            UE_LOG(LogFactoryLive, Display, TEXT("Finished spawning for job %s"), *Job.Id);
        }
    }

    static bool TraceCreatureFloor(UWorld& World, const FVector& Candidate, double PlayerFloorZ, float WalkableFloorZ,
        ECollisionChannel Channel, const FCollisionQueryParams& Query, const FCollisionResponseParams& Response, FVector& Floor,
        bool bWideSearch = false)
    {
        const FVector Top(Candidate.X, Candidate.Y, PlayerFloorZ + (bWideSearch ? 800.0 : CreatureGroundProbeUp));
        const FVector Bottom(Candidate.X, Candidate.Y, PlayerFloorZ - (bWideSearch ? 2400.0 : MaxCreatureLandingDrop));
        FHitResult Hit;
        if (!World.LineTraceSingleByChannel(Hit, Top, Bottom, Channel, Query, Response) ||
            !Hit.IsValidBlockingHit() || Cast<APawn>(Hit.GetActor()) || Hit.ImpactNormal.Z < WalkableFloorZ) return false;
        Floor = Hit.ImpactPoint;
        return true;
    }

    bool SpawnHatcher(UWorld& World, AFGCharacterPlayer& Player, AFactoryLiveMobLedger& Ledger, FJob& Job, UClass* Class)
    {
        const UCapsuleComponent* Capsule = Player.GetCapsuleComponent();
        const FVector Origin = Player.GetActorLocation();
        const double PlayerFloorZ = Origin.Z - Capsule->GetScaledCapsuleHalfHeight();
        const double Radius = 600.0 + (Job.PlacementIndex / 2 % 16) * 400.0;
        const FVector Candidate = Origin + PlacementDirection(Job) * Radius;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(FactoryLiveHatcherLanding), false, &Player);
        const FCollisionResponseParams Response(Capsule->GetCollisionResponseToChannels());
        const bool bForceFallback = Job.IsHostile() && (Job.bForcePlacement || Job.Multiplier > 1);
        FVector Floor;
        if (!TraceCreatureFloor(World, Candidate, PlayerFloorZ, Player.GetCharacterMovement()->GetWalkableFloorZ(),
            Capsule->GetCollisionObjectType(), Query, Response, Floor, (!bSafeZoneEnabled || Job.bForcePlacement) && Job.ConsecutiveFailures >= 2))
        {
            if (!bForceFallback) return false;
            Floor = FVector(Candidate.X, Candidate.Y, PlayerFloorZ);
        }

        // Hatchers are stationary actors with a different root, so keep their spawn close to the floor.
        const double Clearance = 12.0 + (Job.ConsecutiveFailures / 4 % 3) * 30.0;
        const FVector Position = Floor + FVector(0, 0, Clearance);
        const FTransform Transform(FRotator(0, (Origin - Position).Rotation().Yaw, 0), Position);
        return CreateHatcher(World, Ledger, Job, Class, Transform, bForceFallback, Floor);
    }

    bool CreateHatcher(UWorld& World, AFactoryLiveMobLedger& Ledger, FJob& Job, UClass* Class,
        const FTransform& Transform, bool bForceFallback, const FVector& Floor)
    {
        const FGuid Id = FGuid::NewGuid();
        FActorSpawnParameters Params;
        Params.Name = AFactoryLiveMobLedger::MakeSavedActorName(Id);
        Params.OverrideLevel = World.PersistentLevel;
        Params.SpawnCollisionHandlingOverride = bForceFallback ? ESpawnActorCollisionHandlingMethod::AlwaysSpawn
            : ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding;
        Params.bDeferConstruction = true;
        AFGCrabHatcher* Hatcher = World.SpawnActor<AFGCrabHatcher>(Class, Transform, Params);
        if (!IsValid(Hatcher)) return false;
        Hatcher->FinishSpawning(Transform);
        if (!IsValid(Hatcher)) return false;
        const FVector Adjusted = Hatcher->GetActorLocation();
        if ((Job.CopiesLeft == 0 && (FVector::DistSquared2D(Adjusted, Floor) > FMath::Square(150.0) ||
            Adjusted.Z < Floor.Z - 30.0 || Adjusted.Z > Floor.Z + 180.0)) ||
            !Ledger.Track(*Hatcher, Id, Params.Name, FName(CreatureTypes[Job.CreatureIndex].Name), Job.Id, Job.CopiesLeft > 0))
        {
            Hatcher->Destroy();
            return false;
        }
        if (Job.CopiesLeft == 0) Job.StackTransform = Hatcher->GetActorTransform();
        if (Job.Multiplier > 1)
            UE_LOG(LogFactoryLive, Display, TEXT("Hatcher placement for job %s at %s"), *Job.Id, *Adjusted.ToString());
        return true;
    }

    bool SpawnCreature(UWorld& World, AFGCharacterPlayer& Player, AFactoryLiveMobLedger& Ledger, FJob& Job)
    {
        const int32 CreatureIndex = Job.CurrentCreatureIndex();
        UClass* Class = CreatureClasses[CreatureIndex].Get();
        if (!Class) return false;
        if (Job.IsHatcher() && Job.CopiesLeft > 0)
        {
            // Rooted hatchers cannot move apart after spawning. Give each shell its own footprint.
            int32 Slot = Job.Multiplier - Job.CopiesLeft - 1;
            int32 Ring = 1;
            while (Slot >= 6 * Ring) { Slot -= 6 * Ring; ++Ring; }
            const int32 SlotsUsed = FMath::Min(6 * Ring, Job.Multiplier - 1 - 3 * Ring * (Ring - 1));
            const double Angle = 2.0 * PI * Slot / SlotsUsed;
            const FVector Center = Job.StackTransform.GetLocation();
            const FVector Candidate = Center + Job.StackTransform.TransformVectorNoScale(
                FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0)) * (800.0 * Ring);
            FTransform Home = Job.StackTransform;
            Home.SetLocation(Candidate);
            return CreateHatcher(World, Ledger, Job, Class, Home, true, Candidate);
        }
        if (Job.IsHatcher()) return SpawnHatcher(World, Player, Ledger, Job, Class);
        const ECreatureKind Kind = CreatureTypes[CreatureIndex].Kind;
        if (Kind == ECreatureKind::FlyingCrab || Kind == ECreatureKind::Manta)
        {
            const bool bManta = Kind == ECreatureKind::Manta;
            FTransform Home = Job.StackTransform;
            if (Job.CopiesLeft <= 0)
            {
                const FVector Heading = PlacementDirection(Job);
                const FVector At = Player.GetActorLocation() + Heading * (bManta ? 5500.0 : 950.0) +
                    FVector(0, 0, bManta ? 7000.0 : 180.0);
                Home = FTransform((-Heading).Rotation(), At);
            }
            AFGSplinePath* Route = nullptr;
            AActor* Actor = FactoryLiveFliers::Spawn(World, Class, Home, Home.GetLocation(), Player, Route,
                Job.CopiesLeft > 0 || (Job.IsHostile() && (Job.bForcePlacement || Job.Multiplier > 1)));
            if (!Actor) return false;
            if (Job.CopiesLeft == 0) Job.StackTransform = Actor->GetActorTransform();
            Ledger.TrackFlier(*Actor, Route, Home, FName(CreatureTypes[CreatureIndex].Name), Job.Id);
            return true;
        }
        if (Job.CopiesLeft > 0) return CreateCreature(World, Ledger, Job, Class, Job.StackTransform, true);
        const FVector Origin = Player.GetActorLocation();
        const double PlayerFloorZ = Origin.Z - Player.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        // Try two headings at each distance before moving farther out.
        const bool bTryPreferredPlacement = Job.ConsecutiveFailures % 2 == 0;
        const bool bTryGround = Job.bPreferGroundPlacement == bTryPreferredPlacement;
        const bool bForceFallback = Job.IsHostile() && (Job.bForcePlacement || Job.Multiplier > 1);
        const bool bWideSearch = (!bSafeZoneEnabled || Job.bForcePlacement) && Job.IsHostile() && Job.ConsecutiveFailures >= 2;
        auto* Navigation = (bTryGround || bForceFallback) ? nullptr : FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
        const double Radius = 900.0 + (Job.PlacementIndex / 2 % 16) * 480.0;
        const FVector Candidate = Origin + PlacementDirection(Job) * Radius;
        const AFGCreature* Defaults = Class->GetDefaultObject<AFGCreature>();
        const UCapsuleComponent* Capsule = Defaults->GetCapsuleComponent();
        if (!Capsule) return false;

        const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
        const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), HalfHeight);
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(FactoryLiveCreatureLanding), false, &Player);
        const FCollisionResponseParams Response(Capsule->GetCollisionResponseToChannels());
        const ECollisionChannel Channel = Capsule->GetCollisionObjectType();
        FVector Floor;
        if (!Navigation)
        {
            if (!TraceCreatureFloor(World, Candidate, PlayerFloorZ, Defaults->GetCharacterMovement()->GetWalkableFloorZ(),
                Channel, Query, Response, Floor, bWideSearch))
            {
                if (!bForceFallback) return false;
                Floor = FVector(Candidate.X, Candidate.Y, PlayerFloorZ);
            }
        }
        else
        {
            FNavLocation NavFloor;
            const FNavAgentProperties& NavAgent = Defaults->GetNavAgentPropertiesRef();
            if (!Navigation->ProjectPointToNavigation(Candidate, NavFloor, FVector(150, 150, 550), &NavAgent)) return false;
            Floor = NavFloor.Location;
        }
        if (!bForceFallback && Floor.Z < PlayerFloorZ - (bWideSearch ? 2400.0 : MaxCreatureLandingDrop)) return false;
        const FVector Landing = Floor + FVector(0, 0, HalfHeight + 12.0);
        FVector Position = Landing;
        Position.Z = FMath::Max(Landing.Z, Origin.Z + CreatureHeightAbovePlayer);
        const double Drop = Position.Z - Landing.Z;
        if (!bForceFallback && (Drop > MaxCreatureLandingDrop ||
            (Drop > 0.0 && World.SweepTestByChannel(Position, Landing, FQuat::Identity, Channel, Shape, Query, Response))))
            Position = Landing;
        if (!bForceFallback && Position.Z == Landing.Z &&
            World.OverlapBlockingTestByChannel(Landing, FQuat::Identity, Channel, Shape, Query, Response)) return false;
        const FRotator Rotation(0, (Origin - Position).Rotation().Yaw, 0);
        const FTransform SpawnTransform(Rotation, Position);
        if (!CreateCreature(World, Ledger, Job, Class, SpawnTransform, bForceFallback)) return false;
        Job.bPreferGroundPlacement = !Navigation;
        return true;
    }
    bool CreateCreature(UWorld& World, AFactoryLiveMobLedger& Ledger, FJob& Job, UClass* Class,
        const FTransform& SpawnTransform, bool bForceFallback)
    {
        const int32 CreatureIndex = Job.CurrentCreatureIndex();
        const FName Species(CreatureTypes[CreatureIndex].Name);
        const bool bDeferAI = Ledger.ShouldDeferCreatureAI(Species);
        const FGuid Id = FGuid::NewGuid();
        FActorSpawnParameters Params;
        Params.Name = AFactoryLiveMobLedger::MakeSavedActorName(Id);
        Params.OverrideLevel = World.PersistentLevel;
        Params.SpawnCollisionHandlingOverride = bForceFallback ? ESpawnActorCollisionHandlingMethod::AlwaysSpawn
            : ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
        Params.bDeferConstruction = true;
        AFGCreature* Creature = World.SpawnActor<AFGCreature>(Class, SpawnTransform, Params);
        if (!IsValid(Creature)) return false;
        const EAutoPossessAI PreviousAutoPossess = Creature->AutoPossessAI;
        if (bDeferAI) Creature->AutoPossessAI = EAutoPossessAI::Disabled;
        Creature->FinishSpawning(SpawnTransform);
        if (!IsValid(Creature)) return false;
        if (bDeferAI) Creature->AutoPossessAI = PreviousAutoPossess;
        if (Job.Multiplier > 1 && Job.CopiesLeft == 0) Job.PerceptionGroupId = FGuid::NewGuid();
        const FGuid GroupId = Job.IsHostile() && Job.Multiplier > 1 ? Job.PerceptionGroupId : FGuid();
        if (!Ledger.Track(*Creature, Id, Params.Name, Species, Job.Id, GroupId, bDeferAI))
        {
            const TWeakObjectPtr<AController> SpawnedController = Creature->GetController();
            if (Creature->Destroy())
            {
                if (AController* AI = SpawnedController.Get(); AI && !AI->IsPlayerController()) AI->Destroy();
            }
            return false;
        }
        if (!bDeferAI && !Creature->GetController()) Creature->SpawnDefaultController();
        if (Job.CopiesLeft == 0) Job.StackTransform = Creature->GetActorTransform();
        return true;
    }

    static FVector PlacementDirection(const FJob& Job)
    {
        const double Angle = FMath::DegreesToRadians(Job.PlacementAngle + Job.PlacementIndex * 137.50776);
        return FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
    }

    bool HasFireworkTypes() const
    {
        if (!ExplodedFlag) return false;
        for (const auto& Ammo : NobeliskAmmo)
        {
            if (!Ammo.IsValid()) return false;
        }
        return true;
    }

    bool CanLaunchNobelisk(const FJob& Job, bool bSlow) const
    {
        if (FallingNobelisks.IsEmpty()) return true;
        if (Job.bFireworks)
        {
            const int32 Limit = bSlow ? FactoryLiveBudget::MaxFlyingNobelisks : FactoryLiveFireworks::MaxInFlight;
            return Job.Remaining > 1 && FallingNobelisks.Num() < Limit;
        }
        return !bSlow && FallingNobelisks.Num() < FactoryLiveBudget::MaxFlyingNobelisks &&
            !NobeliskTypes[Job.NobeliskIndex].bExclusive && !NobeliskTypes[FallingNobelisks[0].TypeIndex].bExclusive;
    }

    bool SpawnNobelisk(UWorld& World, AFGCharacterPlayer& Player, FJob& Job, double Now)
    {
        int32 TypeIndex = Job.NobeliskIndex;
        if (Job.bFireworks) TypeIndex = Job.Remaining == 1 ? NukeTypeIndex : FMath::RandHelper(NukeTypeIndex);
        UFGAmmoTypeProjectile* Descriptor = NobeliskAmmo[TypeIndex].Get();
        UClass* ProjectileClass = Descriptor ? Descriptor->GetProjectileClass().Get() : nullptr;
        if (!ProjectileClass) return false;
        const AFGStickyExplosive* Defaults = ProjectileClass->GetDefaultObject<AFGStickyExplosive>();
        const USphereComponent* DefaultSphere = Defaults->GetCollisionComp();
        if (!DefaultSphere) return false;

        const FVector Direction = PlacementDirection(Job);
        const double Height = 610.0 - (Job.PlacementIndex % 4) * 70.0;
        FVector Position = Player.GetActorLocation() + Direction * 310.0 + FVector(0, 0, Height);
        FVector Velocity = -Direction * 225.0 + FVector(0, 0, -375.0);
        FRotator Rotation = (-Direction).Rotation();
        if (Job.bFireworks)
        {
            const int32 Launched = Job.Requested - Job.Remaining;
            if (!Job.bHasFireworkOrigin || Job.ConsecutiveFailures > 0 || Launched % FactoryLiveFireworks::DropsPerStar == 0)
            {
                Job.FireworkOrigin = Player.GetActorLocation();
                Job.bHasFireworkOrigin = true;
            }
            const double StarAngle = FMath::DegreesToRadians(Job.PlacementAngle + Job.ConsecutiveFailures * 7.0);
            const auto Offset = FactoryLiveFireworks::StarOffset(Launched, StarAngle);
            const FVector Radial(Offset.X, Offset.Y, 0.0);
            const double FireworkHeight = 500.0 + (Launched % 5) * 25.0 + (Job.ConsecutiveFailures % 3) * 120.0;
            Position = Job.FireworkOrigin + Radial * 0.65 + FVector(0, 0, FireworkHeight);
            Velocity = Radial * 0.52 + FVector(0, 0, -475.0);
            Rotation = Radial.Rotation();
        }

        FCollisionResponseContainer Blocking = DefaultSphere->GetCollisionResponseToChannels();
        for (ECollisionChannel Channel : {ECC_WorldStatic, ECC_WorldDynamic, ECC_Pawn, ECC_PhysicsBody, ECC_Vehicle, ECC_Destructible})
        {
            Blocking.SetResponse(Channel, ECR_Block);
        }
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(FactoryLiveNobeliskDrop), false);
        if (World.OverlapBlockingTestByChannel(Position, FQuat::Identity, DefaultSphere->GetCollisionObjectType(),
            FCollisionShape::MakeSphere(DefaultSphere->GetScaledSphereRadius()), Query, FCollisionResponseParams(Blocking)))
        {
            return false;
        }

        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
        AFGStickyExplosive* Bomb = World.SpawnActor<AFGStickyExplosive>(ProjectileClass, Position, Rotation, Params);
        if (!IsValid(Bomb)) return false;
        Bomb->SetSourceAmmoDescriptor(Descriptor);
        USphereComponent* Sphere = Bomb->GetCollisionComp();
        UFGProjectileMovementComponent* Movement = Bomb->GetProjectileMovement();
        if (!Sphere || !Movement)
        {
            Bomb->Destroy();
            return false;
        }

        Bomb->SetCanBeDamaged(false);
        Sphere->SetCollisionResponseToChannels(Blocking);
        for (const FFallingNobelisk& Drop : FallingNobelisks)
        {
            if (AFGStickyExplosive* Other = Drop.Actor.Get())
            {
                Sphere->IgnoreActorWhenMoving(Other, true);
                Other->GetCollisionComp()->IgnoreActorWhenMoving(Bomb, true);
            }
        }
        TStrongObjectPtr<UFactoryLiveNobeliskImpact> Impact(NewObject<UFactoryLiveNobeliskImpact>(Bomb));
        Sphere->OnComponentHit.AddDynamic(Impact.Get(), &UFactoryLiveNobeliskImpact::OnComponentHit);
        Movement->OnProjectileStop.AddDynamic(Impact.Get(), &UFactoryLiveNobeliskImpact::OnProjectileStop);
        Movement->bShouldBounce = false;
        Movement->bSweepCollision = true;
        Movement->ProjectileGravityScale = 1.0f;
        Bomb->SetInitialVelocity(Velocity);
        Bomb->SetAndEnableRotation(1.0f);
        const bool bMoreNukesInWave = Job.IsNuke() && Job.Remaining > 1;
        if (bMoreNukesInWave) NextNobeliskType[TypeIndex] = FPlatformTime::Seconds() + NukeWaveLaunchInterval;
        FallingNobelisks.Add({Job.Id, Bomb, MoveTemp(Impact), TypeIndex, Now + NobeliskFlightTimeout, bMoreNukesInWave, Job.bFireworks});
        ++LaunchedNobelisks;
        return true;
    }

    FDelegateHandle TickHandle;
    FDelegateHandle CleanupHandle;
    IConsoleCommand* MobCommand = nullptr;
    IConsoleCommand* RecoverMobsCommand = nullptr;
    double NextForcedSlowAttempt = 0;
    IConsoleCommand* SafeZoneCommand = nullptr;
    bool bSafeZoneEnabled = true;
    TWeakObjectPtr<UWorld> ActiveWorld;
    TArray<FJob> Jobs;
    TArray<FFallingNobelisk, TInlineAllocator<FactoryLiveFireworks::MaxInFlight>> FallingNobelisks;
    TSharedPtr<FStreamableHandle> AssetLoad;
    TWeakObjectPtr<UClass> CreatureClasses[UE_ARRAY_COUNT(CreatureTypes)];
    TWeakObjectPtr<UFGAmmoTypeProjectile> NobeliskAmmo[UE_ARRAY_COUNT(NobeliskTypes)];
    const FBoolProperty* ExplodedFlag = nullptr;
    FHttpRequestPtr Request;
    FProcHandle BundledBridge;
    FString BundledBridgeDirectory;
    bool bBundledBridgeAttempted = false;
    FString LinkPath;
    FString Endpoint;
    FString GameToken;
    FString Session;
    FString Epoch;
    FString MobRecoveryId;
    bool bAwaitingRecoveryAck = false;
    FString LastAccepted;
    TOptional<FBackpackCommand> PendingBackpack;
    TOptional<FBrownoutRequest> PendingBrownout;
    FString LastBrownoutId;
    const TCHAR* LastBrownoutCode = nullptr;
    FFactoryLiveSalute Salute;
    FString LastBackpackId;
    FString LastBackpackAction;
    FString LastBackpackCode;
    int32 LastBackpackStacks = 0;
    FJob LastCreatureJob;
    const TCHAR* LastCreatureJobState = nullptr;
    bool bWorldCreatureCapacityBlocked = false;
    bool bCancelFallingDrops = false;
    bool bArmed = false;
    bool bCheckedAssets = false;
    bool bAssetsReady = false;
    FactoryLiveBudget::FFrameBudget FrameBudget;
    TStrongObjectPtr<UFactoryLivePioneerDeath> PioneerDeath;
    bool bPendingRespawnPause = false;
    bool bRequeueFallingDrops = false;
    FactoryLiveBudget::FRespawnGuard RespawnGuard;
    int32 LaunchedNobelisks = 0;
    int32 ImpactedNobelisks = 0;
    int32 ExpiredNobelisks = 0;
    int32 CancelledNobelisks = 0;
    double LastSync = 0;
    double NextSync = 0;
    double NextCreature = 0;
    double NextNobelisk = 0;
    double NextFireworkImpact = 0;
    double NextEquipmentDrop = 0;
    double NextTurnAround = 0;
    double NextPioneerPop = 0;
    double NextNobeliskType[UE_ARRAY_COUNT(NobeliskTypes)] = {};
};

IMPLEMENT_MODULE(FFactoryLiveModule, FactoryLive)
