using UnrealBuildTool;

public class lilToonEditor : ModuleRules
{
	public lilToonEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"AnimGraph",
			"AnimGraphRuntime",
			"AssetTools",
			"AssetRegistry",
			"BlueprintGraph",
			"Core",
			"CoreUObject",
			"DeveloperSettings",
			"Engine",
			"ImageCore",
			"ImageWrapper",
			"InterchangeCommonParser",
			"InterchangeCore",
			"InterchangeEngine",
			"InterchangeFbxParser",
			"InterchangeFactoryNodes",
			"InterchangeImport",
			"InterchangeNodes",
			"InterchangePipelines",
			"Json",
			"KismetCompiler",
			"lilToonMaterial",
			"lilToonRenderer",
			"lilToonUfbx",
			"MeshDescription",
			"Projects",
			"RenderCore",
			"RHI",
			"Slate",
			"SlateCore",
			"SkeletalMeshUtilitiesCommon",
			"SkeletalMeshDescription",
			"StaticMeshDescription",
			"TextureUtilitiesCommon",
			"UnrealEd"
		});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "FBX");
	}
}
