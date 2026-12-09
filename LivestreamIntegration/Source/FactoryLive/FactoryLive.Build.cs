using UnrealBuildTool;

public class FactoryLive : ModuleRules
{
    public FactoryLive(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(new[]
        {
            "AIModule", "Core", "CoreOnline", "CoreUObject", "Engine", "FactoryGame", "SML", "HTTP", "Json", "NavigationSystem", "Niagara", "PhysicsCore", "Projects", "Slate", "SlateCore"
        });
    }
}
