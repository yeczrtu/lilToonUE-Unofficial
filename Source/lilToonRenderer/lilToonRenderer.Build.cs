using System.IO;
using UnrealBuildTool;

/** Draws the lilToon materials over UE's scene color. */
public class lilToonRenderer : ModuleRules
{
	public lilToonRenderer(ReadOnlyTargetRules Target) : base(Target)
	{
		if (Target.Version.MajorVersion != 5 || Target.Version.MinorVersion < 8 || Target.Version.MinorVersion > 9)
		{
			throw new BuildException("lilToonUE supports Unreal Engine 5.8 and 5.9 only.");
		}

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.AddRange(new[] { "CoreUObject", "DeveloperSettings", "Engine", "Projects", "RenderCore", "Renderer", "RHI" });
		PrivateIncludePaths.AddRange(new[]
		{
			Path.Combine(EngineDirectory, "Source/Runtime/Renderer/Internal"),
			Path.Combine(EngineDirectory, "Source/Runtime/Renderer/Private")
		});
	}
}
