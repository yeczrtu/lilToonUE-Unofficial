#pragma once

#include "CoreMinimal.h"
#include "lilToonSecondaryMotion.h"

class UObject;
class UPackage;
class UlilToonUnityPackageImportReport;

struct FlilToonUnityPackageImportOptions
{
	FString DestinationRoot;
	bool bImportMorphTargets = true;
	bool bTranslateMaterials = true;
	bool bCreatePreviewBlueprint = true;
	/** Independent of preview Blueprint and AnimationClip generation. */
	bool bCreateHumanoidRetargetAssets = false;
	/** Independent of retarget, preview Blueprint and AnimationClip generation. */
	bool bCreateHumanoidControlRig = true;
	/** Converts each imported secondary motion asset with SecondaryMotionConverter and assigns the result to its meshes. */
	bool bCreateSecondaryMotionControlRig = true;
	ElilToonSecondaryMotionConverter SecondaryMotionConverter = ElilToonSecondaryMotionConverter::ControlRigDynamics;
	/**
	 * Gives each preview skeletal component a generated physics asset and query-only collision that
	 * ignores every trace channel, so object-type traces (editor eyedroppers, actor placement) hit it.
	 */
	bool bCreateQueryCollision = false;
	bool bImportUnityAnimationClips = true;
	bool bImportUnityAnimatorGraphs = true;
	/** Generate and compile Animator/Copy Pose AnimBPs; standalone BlendSpaces remain independent. */
	bool bCreateUnityAnimatorBlueprints = false;
	bool bImportUnityParticleSystems = true;
	/** Unity project folders searched for shaders the package does not bundle. */
	TArray<FString> UnityShaderSearchDirectories;
	/**
	 * Binds material and texture references whose GUID is not in the package to
	 * an earlier import's asset, or to a placeholder below UnityReferenceRoot that a
	 * later import replaces with a redirector. The factory takes this from project settings.
	 */
	bool bResolveReferencesAcrossImports = false;
	FString UnityReferenceRoot;
};

class FlilToonUnityPackageImporter;

namespace UE::lilToon::UnityPackage
{
struct FImportPlan;

/**
 * The options that may still change between PrepareImport and ExecuteImport: nothing reads
 * them before the first asset is created. An import dialog offers exactly these.
 */
inline constexpr bool FlilToonUnityPackageImportOptions::* DeferredImportOptions[] = {
	&FlilToonUnityPackageImportOptions::bImportUnityAnimatorGraphs,
	&FlilToonUnityPackageImportOptions::bCreateUnityAnimatorBlueprints,
	&FlilToonUnityPackageImportOptions::bCreateHumanoidControlRig,
	&FlilToonUnityPackageImportOptions::bCreateHumanoidRetargetAssets,
	&FlilToonUnityPackageImportOptions::bCreateSecondaryMotionControlRig,
	&FlilToonUnityPackageImportOptions::bCreateQueryCollision,
};

enum class EImportStatus : uint8
{
	Succeeded,
	PartiallySucceeded,
	Canceled,
	Failed
};

/** Immutable inputs to a single import attempt. */
struct FImportRequest
{
	FString SourcePackagePath;
	UObject* ImportParent = nullptr;
	FName ImportName = NAME_None;
	FlilToonUnityPackageImportOptions Options;
};

/** Explicit outcome; callers no longer have to infer failure from a report asset. */
struct FImportResult
{
	EImportStatus Status = EImportStatus::Failed;
	UObject* PrimaryAsset = nullptr;
	UlilToonUnityPackageImportReport* Report = nullptr;
	TArray<UObject*> CreatedAssets;
	/** Placeholder and redirector packages below the Unity reference root that this import created or changed. */
	TArray<UPackage*> ModifiedReferencePackages;
	FString Error;
	/** True when a rollback could not delete every asset this import created. */
	bool bMayHaveModifiedExistingAssets = false;

	bool IsSuccess() const { return Status == EImportStatus::Succeeded || Status == EImportStatus::PartiallySucceeded; }
	bool WasCanceled() const { return Status == EImportStatus::Canceled; }
};

/** What a parsed package holds and where it will be imported; known before any asset is created. */
struct FImportPreview
{
	FString SourceFileName;
	/** The folder an import started now creates its assets in; empty when none could be reserved. */
	FString DestinationRoot;
	/** True when existing assets occupy the requested folder, so the import uses a folder of its own. */
	bool bDestinationIsolated = false;
	int32 Prefabs = 0;
	int32 Scenes = 0;
	int32 Models = 0;
	int32 Materials = 0;
	int32 Textures = 0;
	int32 AnimationClips = 0;
	int32 AnimatorControllers = 0;
	/** Models whose Animation Type is Humanoid. The rig builders can still skip one. */
	int32 HumanoidModels = 0;
	/** Prefabs and Scenes with a PhysBone or DynamicBone component. */
	int32 SecondaryMotionSources = 0;
	/** Materials whose shader a Unity Shader Search Directory could supply. */
	int32 MissingShaderMaterials = 0;
};

/** A parsed package that has created no asset. Destroying it deletes the files it staged. */
class FPreparedImport
{
public:
	FPreparedImport();
	~FPreparedImport();
	FPreparedImport(FPreparedImport&& Other);
	FPreparedImport& operator=(FPreparedImport&& Other);

	bool IsValid() const { return Plan.IsValid(); }
	const FImportPreview& GetPreview() const { return Preview; }

private:
	friend class ::FlilToonUnityPackageImporter;
	TUniquePtr<FImportPlan> Plan;
	FImportPreview Preview;
};
}

class FlilToonUnityPackageImporter
{
public:
	UE::lilToon::UnityPackage::FImportResult ImportUnityPackage(
		const UE::lilToon::UnityPackage::FImportRequest& Request);

	/**
	 * Reads and parses the package without creating an asset, so a caller can show what it
	 * holds first. An invalid result leaves the failure or cancellation in OutResult.
	 */
	UE::lilToon::UnityPackage::FPreparedImport PrepareImport(
		const UE::lilToon::UnityPackage::FImportRequest& Request,
		UE::lilToon::UnityPackage::FImportResult& OutResult);

	/** Imports a prepared package, taking the DeferredImportOptions from Options. */
	UE::lilToon::UnityPackage::FImportResult ExecuteImport(
		UE::lilToon::UnityPackage::FPreparedImport&& Prepared,
		const FlilToonUnityPackageImportOptions& Options);
};
