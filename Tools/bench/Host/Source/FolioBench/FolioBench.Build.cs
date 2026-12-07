using UnrealBuildTool;

public class FolioBench : ModuleRules
{
	public FolioBench(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "Slate", "SlateCore", "UMG", "RenderCore", "RHI",
			"Folio", "FolioCore", "RmlUiLibrary",
		});
	}
}
