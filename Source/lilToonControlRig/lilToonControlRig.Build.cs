using UnrealBuildTool;

public class lilToonControlRig : ModuleRules
{
	public lilToonControlRig(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"ControlRig",
			"Core",
			"CoreUObject",
			"Engine",
			"RigVM"
		});
	}
}
