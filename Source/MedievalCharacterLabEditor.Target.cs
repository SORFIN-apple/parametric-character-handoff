using UnrealBuildTool;

public class MedievalCharacterLabEditorTarget : TargetRules
{
    public MedievalCharacterLabEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        ExtraModuleNames.Add("MedievalCharacterDemo");
    }
}
