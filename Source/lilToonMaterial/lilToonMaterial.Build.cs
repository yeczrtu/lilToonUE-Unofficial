using UnrealBuildTool;

/** Material graph node of the lilToon host materials. Uncooked only: a cooked material holds its compiled shaders. */
public class lilToonMaterial : ModuleRules
{
	public lilToonMaterial(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "RHI" });
	}
}
