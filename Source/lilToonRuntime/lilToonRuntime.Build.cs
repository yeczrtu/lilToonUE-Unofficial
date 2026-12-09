using UnrealBuildTool;

public class lilToonRuntime : ModuleRules
{
	public lilToonRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		if (Target.Version.MajorVersion != 5 || Target.Version.MinorVersion < 8 || Target.Version.MinorVersion > 9)
		{
			throw new BuildException("lilToonUE supports Unreal Engine 5.8 and 5.9 only.");
		}

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"DeveloperSettings",
			"RHI",
			"Engine"
		});

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Renderer",
			"RenderCore"
		});
	}
}
