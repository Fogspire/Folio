using System.IO;
using UnrealBuildTool;

/// <summary>
/// SheenBidi 2.9, the Unicode Bidirectional Algorithm and script itemisation, built as a static
/// library by scripts/build_ue_libs.sh alongside RmlUi and msdfgen. Not in source control, like them.
/// </summary>
public class SheenBidiLibrary : ModuleRules
{
	/// <summary>Subdirectory of lib/ holding the build for the target platform.</summary>
	protected virtual string LibraryPlatform =>
		Target.Platform == UnrealTargetPlatform.Mac ? "Mac"
		: Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) ? "Linux"
		: "Win64";

	/// <summary>
	/// Directory the static library is read from. A platform whose libraries are not distributed
	/// with the plugin overrides this to point outside it.
	/// </summary>
	protected virtual string LibraryDirectory => Path.Combine(ModuleDirectory, "lib", LibraryPlatform);

	/// <summary>File name of a static library, which is not spelled the same way on every platform.</summary>
	protected virtual string StaticLibrary(string BaseName) =>
		Target.IsInPlatformGroup(UnrealPlatformGroup.Windows) ? BaseName + ".lib" : "lib" + BaseName + ".a";

	public SheenBidiLibrary(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		string IncludePath = Path.Combine(ModuleDirectory, "include");
		string Library = Path.Combine(LibraryDirectory, StaticLibrary("sheenbidi"));

		if (!Directory.Exists(IncludePath) || !File.Exists(Library))
		{
			throw new BuildException(
				"SheenBidi has not been built for " + LibraryPlatform + ".\n" +
				"Expected: " + Library + "\n" +
				"Run: Plugins/Folio/scripts/build_ue_libs.sh\n" +
				"It builds RmlUi, msdfgen and SheenBidi together.");
		}

		PublicSystemIncludePaths.Add(IncludePath);
		PublicAdditionalLibraries.Add(Library);
	}
}
