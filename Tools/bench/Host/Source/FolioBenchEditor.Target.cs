using UnrealBuildTool;

public class FolioBenchEditorTarget : TargetRules
{
	public FolioBenchEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("FolioBench");
	}
}
