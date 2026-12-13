using UnrealBuildTool;

public class MedievalCharacterLab : ModuleRules
{
    public MedievalCharacterLab(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "AnimGraphRuntime" });
        PrivateDependencyModuleNames.AddRange(new[] { "Json", "HairStrandsCore" });
    }
}
