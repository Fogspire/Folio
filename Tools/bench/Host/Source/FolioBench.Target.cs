using UnrealBuildTool;

public class FolioBenchTarget : TargetRules
{
	public FolioBenchTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("FolioBench");
	}
}
