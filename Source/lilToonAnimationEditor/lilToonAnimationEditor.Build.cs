using UnrealBuildTool;
public class lilToonAnimationEditor : ModuleRules
{
 public lilToonAnimationEditor(ReadOnlyTargetRules Target) : base(Target)
 {
  PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
  PublicDependencyModuleNames.AddRange(new[]{"Core", "CoreUObject", "Engine", "AnimGraph", "BlueprintGraph", "lilToonRuntime"});
  PrivateDependencyModuleNames.AddRange(new[]{"UnrealEd", "KismetCompiler"});
 }
}
