using System.IO;
using UnrealBuildTool;

public class lilToonRenderer : ModuleRules
{
	public lilToonRenderer(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"lilToonRuntime",
			"RenderCore",
			"Renderer",
			"RHI",
			"lilToonShaders"
		});

		PrivateIncludePaths.AddRange(new[]
		{
			Path.Combine(EngineDirectory, "Source/Runtime/Renderer/Internal"),
			Path.Combine(EngineDirectory, "Source/Runtime/Renderer/Private")
		});
	}
}
