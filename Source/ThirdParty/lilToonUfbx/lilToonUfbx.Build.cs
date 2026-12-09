using System.IO;
using UnrealBuildTool;

public class lilToonUfbx : ModuleRules
{
	public lilToonUfbx(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.Platform != UnrealTargetPlatform.Win64)
		{
			throw new BuildException("lilToonUfbx currently supports Win64 only.");
		}

		string UfbxDirectory = Path.Combine(PluginDirectory, "ThirdParty", "uFBX", "0.21.2");
		// Expose only the small opaque C bridge so the large vendor header and
		// implementation never become part of normal Editor unity compilation.
		PublicSystemIncludePaths.Add(Path.Combine(UfbxDirectory, "bridge", "include"));
		PublicAdditionalLibraries.Add(Path.Combine(UfbxDirectory, "lib", "Win64", "ufbx.lib"));
	}
}
