using UnrealBuildTool;

public class MedievalCharacterLabTarget : TargetRules
{
    public MedievalCharacterLabTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        ExtraModuleNames.Add("MedievalCharacterDemo");
    }
}
