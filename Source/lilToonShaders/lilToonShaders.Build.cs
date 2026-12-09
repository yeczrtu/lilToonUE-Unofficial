using UnrealBuildTool;

public class lilToonShaders : ModuleRules
{
	public lilToonShaders(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"Projects",
			"RenderCore"
		});
	}
}
