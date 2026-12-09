using UnrealBuildTool;

public class lilToonEditor : ModuleRules
{
	public lilToonEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"ACLPlugin",
			"AnimationCore",
			"AnimGraph",
			"AnimGraphRuntime",
			"AssetTools",
			"AssetRegistry",
			"BlueprintGraph",
			"ContentBrowser",
			"ControlRig",
			"ControlRigDeveloper",
			"ControlRigDynamics",
			"ControlRigEditor",
			"RigVM",
			"RigVMDeveloper",
			"Core",
			"CoreUObject",
			"Engine",
			"ImageCore",
			"ImageWrapper",
			"IKRig",
			"IKRigEditor",
			"InputCore",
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
			"lilToonControlRig",
			"lilToonRuntime",
			"lilToonAnimationEditor",
			"lilToonUfbx",
			"MeshDescription",
			"Niagara",
			"NiagaraEditor",
			"PhysicsUtilities",
			"Projects",
			"PropertyEditor",
			"RenderCore",
			"RHI",
			"Slate",
			"SlateCore",
			"SkeletalMeshUtilitiesCommon",
			"SkeletalMeshDescription",
			"StaticMeshDescription",
			"TextureUtilitiesCommon",
			"ToolMenus",
			"ToolWidgets",
			"UnrealEd"
		});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "FBX");
	}
}
