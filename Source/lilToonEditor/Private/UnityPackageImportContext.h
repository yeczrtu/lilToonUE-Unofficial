#pragma once

#include "UnityPrefabTypes.h"
#include "UnityFbxTypes.h"
#include "UnityAnimationTypes.h"
#include "UnityInitialStateAnimationBuilder.h"
#include "lilToonTypes.h"
#include "lilToonUnityPackageImporter.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"

struct FUnitySceneData;
class UAnimSequence;
class UMaterialInterface;
class UMaterialInstanceConstant;
class UNiagaraSystem;
class USkeletalMesh;
class UStaticMesh;
class UTexture2D;
class UTextureCube;
class UlilToonMaterialInstance;
class UlilToonUnityPackageImportReport;
class UlilToonUnityPackageImportSession;
class UlilToonVrcAvatarDescriptorData;
struct FUnityAnimatorSourceInventory;
struct FUnityAnimatorImportData;
class FUnityAnimationReferenceResolver;
class FUnityExternalReferenceState;

/** Immutable destination selected during preflight for an AssetImportTask output. */
struct FPlannedAssetDestination
{
	FString UnityGuid;
	FString UnityPath;
	FString Role;
	FString PackageName;
	FString ObjectName;
	/** The package name before another file of the package claimed it too; empty when kept. */
	FString RequestedPackageName;
};

inline FString MakePlannedAssetDestinationKey(const FString& UnityGuid, const FString& ObjectName)
{
	return UnityGuid.ToLower() + TEXT("|") + ObjectName.ToLower();
}

/** Source submeshes, independent of bone-chunk render section counts. */
struct FUnitySerializedMeshMaterialLayout
{
	int32 SubMeshCount = 0;
	TArray<TArray<int32>> SubMeshBySectionByLod;
};

/** Bones of a skinned Unity YAML mesh, by Transform fileID of the Prefab or Scene that renders it. */
struct FUnitySerializedMeshBones
{
	FString SourceGuid;
	TMap<int64, FName> BoneNames;
};

struct FlilToonUnityPackageImportContext : public FGCObject
{
	FlilToonUnityPackageImportContext() = default;
	FlilToonUnityPackageImportContext(const FlilToonUnityPackageImportContext&) = delete;
	FlilToonUnityPackageImportContext& operator=(const FlilToonUnityPackageImportContext&) = delete;

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	void TrackCreatedAsset(UObject* Asset);
	/** Discard only a newly allocated, incomplete product, never an imported existing asset. */
	void DiscardIncompleteAsset(UObject* Asset);
	void RecordGeneratedAsset(const FString& Role, const FString& UnityGuid, const FString& UnityPath, UObject* Asset);
	void ResetCreatedAssets(UObject* PreservedAsset = nullptr);
	virtual FString GetReferencerName() const override
	{
		return TEXT("FlilToonUnityPackageImportContext");
	}

	FlilToonUnityPackageImportOptions Options;
	FString SourcePackagePath;
	FString PackageHash;
	FString DestinationRoot;
	/** Requested destination before safe-import isolation; used to retain material selections. */
	FString RequestedDestinationRoot;
	FString UnitySourceRoot;
	FString WorkRoot;

	TObjectPtr<UlilToonUnityPackageImportReport> Report = nullptr;
	TObjectPtr<UlilToonUnityPackageImportSession> Session = nullptr;
	TObjectPtr<UlilToonVrcAvatarDescriptorData> AvatarDescriptor = nullptr;

	TArray<FUnityPackageFileEntry> Entries;
	TMap<FString, FUnityPackageFileEntry*> EntriesByGuid;
	TMap<FString, UObject*> ImportedAssetsByGuid;
	TMap<FString, UTexture2D*> TexturesByGuid;
	TMap<FString, UTextureCube*> TextureCubesByGuid;
	/** Why a Unity Cube texture or Cubemap asset did not become a UTextureCube, by Unity GUID. */
	TMap<FString, FString> TextureCubeIssuesByGuid;
	TMap<FString, TArray<USkeletalMesh*>> SkeletalMeshesByGuid;
	TSet<FString> SerializedMeshGuids;
	TMap<FString, USkeletalMesh*> SerializedMeshesByRenderer;
	TMap<UObject*, FUnitySerializedMeshMaterialLayout> SerializedMeshMaterialLayouts;
	TMap<USkeletalMesh*, TArray<FUnityFbxMorphTargetInfo::FChannel>> SerializedMeshMorphChannels;
	TMap<USkeletalMesh*, TMap<FName, FTransform>> SerializedMeshInitialPoses;
	/** Physics assets generated for Options.bCreateQueryCollision, one per skeletal mesh (null when generation failed). */
	TMap<USkeletalMesh*, class UPhysicsAsset*> QueryCollisionPhysicsAssets;
	/** Initial-state AnimBPs by mesh, shared by the components whose state is identical. */
	TMap<USkeletalMesh*, TArray<FUnityInitialStateAnimation>> InitialStateAnimationsByMesh;
	/** Each YAML mesh has its own skeleton, built from the Transforms its renderer skins. */
	TMap<USkeletalMesh*, FUnitySerializedMeshBones> SerializedMeshBones;

	TSet<USkeletalMesh*> ProcessedHumanoidControlRigMeshes;
	TMap<FString, TArray<UStaticMesh*>> StaticMeshesByGuid;
	TMap<FString, TArray<UAnimSequence*>> AnimationSequencesByGuid;
	TSharedPtr<FUnityAnimatorImportData> AnimatorImportData;
	TSharedPtr<FUnityAnimationReferenceResolver> AnimationReferenceResolver;
	mutable TMap<FString, int64> AnimationLegacySourceTransformsByPath;
	/** Material and texture references outside the package; the material translator resolves them through a const context. */
	mutable TSharedPtr<FUnityExternalReferenceState> ExternalReferences;
	/** lilToon instance of the main Material of each Unity GUID (fileID 2100000 for a .mat). */
	TMap<FString, UlilToonMaterialInstance*> MaterialsByGuid;
	/** lilToon instance by exact Unity object identity, see MakeUnityObjectKey. */
	TMap<FString, UlilToonMaterialInstance*> MaterialsByObjectKey;
	/** Materials Unity's ModelImporter generates (embedded or Default-Material) by model GUID and FBX material name. */
	// A list, not a map: FBX material names are case-sensitive and FString keys are not.
	TMap<FString, TArray<TPair<FString, UlilToonMaterialInstance*>>> ModelGeneratedMaterialsByGuid;
	TMap<FString, UlilToonMaterialInstance*> MaterialsByName;
	TMap<FString, UMaterialInstanceConstant*> UEStandardMaterialsByGuid;
	TMap<UlilToonMaterialInstance*, UMaterialInterface*> UEStandardMaterialsBylilToonMaterial;
	TMap<FString, TMap<FString, FUnityObjectRefLite>> ModelMaterialRemapsByGuid;
	/**
	 * externalObjects Material remaps in .meta order. Unity matches the FBX
	 * material name exactly (ordinal); FString map keys would ignore case.
	 */
	TMap<FString, TArray<FUnityModelMaterialRemap>> ModelExactMaterialRemapsByGuid;
	TMap<FString, TMap<int64, FString>> ModelObjectNamesByGuid;
	TMap<FString, TMap<int64, FString>> ModelObjectPathsByGuid;
	/** Generated ModelImporter fileIDs claimed by more than one exact type/path. */
	TMap<FString, TSet<int64>> ModelAmbiguousObjectFileIdsByGuid;
	/** Explicit ModelImporter rows, kept separate from generated component aliases. */
	TMap<FString, TMap<int64, FUnityModelExplicitSubassetName>> ModelExplicitSubassetNamesByGuid;
	/** Unique m_Mesh fileID -> UE 5.8 Interchange mesh-payload UID mappings. */
	TMap<FString, TMap<int64, FString>> ModelMeshUidsBySubassetFileId;
	/** Canonical Renderer fileID -> exact imported FBX scene-node identity. */
	TMap<FString, TMap<int64, FUnityModelRendererSourceIdentity>> ModelRendererSourceIdentitiesByGuid;
	/** Exact compact Renderer array lengths recovered from raw ModelPrefab data. */
	TMap<FString, TMap<int64, int32>> ModelRendererMaterialArrayBaselineSizesByGuid;
	TMap<FString, TMap<int64, int32>> ModelRendererBlendShapeArrayBaselineSizesByGuid;
	/** Raw ModelPrefab Transform defaults and exact UE 5.8 local mappings. */
	TMap<FString, TMap<int64, FUnityModelSourceTransformData>> ModelSourceTransformsByGuid;
	/** Unique UE 5.8 component-space basis derived from all top-level FBX nodes. */
	TMap<FString, FUnityModelComponentLocalTransformMapping> ModelComponentLocalTransformMappingsByGuid;
	/** Deterministic ModelImporter Transform fileIDs that uFBX identifies as bones. */
	TMap<FString, TSet<int64>> ModelBoneTransformFileIdsByGuid;
	/** Source scene metres-per-unit converted to Unreal centimetres-per-unit. */
	TMap<FString, double> ModelUnitScaleToCentimetersByGuid;
	TMap<FString, FUnityModelImportSettings> ModelImportSettingsByGuid;
	TMap<FString, TArray<FUnityHumanoidSourceJoint>> ModelHumanoidSourceJointsByGuid;
	TMap<FString, FUnityFbxMaterialMap> FbxMaterialMapsByGuid;
	TMap<FString, FUnityFbxMorphTargetMap> FbxMorphTargetMapsByGuid;
	/**
	 * Exact raw FBX material rows contributing to each global SkeletalMesh slot.
	 * A slot can be shared by different mesh payloads across LODs, so retaining a
	 * single row would either choose one LOD or reject an otherwise valid layout.
	 */
	TMap<USkeletalMesh*, TArray<TArray<int32>>> ExactFbxNodeMaterialIndicesBySkeletalMesh;
	/** Original global slot for each source submesh slot after normalization. */
	TMap<USkeletalMesh*, TArray<int32>> ExactFbxOriginalSlotBySkeletalSlot;
	/** Proven raw source identity of every render section, retained across slot remapping. */
	TMap<USkeletalMesh*, TArray<TArray<int32>>> NormalizedFbxRawMaterialBySection;
	TSet<USkeletalMesh*> AttemptedExactFbxNodeMaterialMappings;
	/** Meshes whose incomplete exact FBX provenance has already been reported. */
	TSet<USkeletalMesh*> ReportedIncompleteFbxProvenanceMeshes;
	/** Why exact slot provenance failed for a SkeletalMesh, and name differences that did not block it. */
	TMap<USkeletalMesh*, FString> SkeletalSlotProvenanceIssues;
	TMap<USkeletalMesh*, FString> SkeletalSlotProvenanceNameNotes;
	/** Slots filled by the guessing fallback, each reported once (MaterialSlotGuessed). */
	TSet<FString> ReportedGuessedMaterialSlots;
	/** Mesh, material and ID Mask source combinations whose unavailable input was reported. */
	TSet<FString> ReportedIDMaskInputAvailability;
	/** Exact compact source graph captured while translated Interchange nodes exist. */
	TMap<USkeletalMesh*, FUnityImportedSkeletalMeshSourceGraph> ImportedSkeletalMeshSourceGraphsBySkeletalMesh;
	/** The same capture for StaticMesh products: which FBX meshes each one was built from. */
	TMap<UStaticMesh*, FUnityImportedStaticMeshSourceGraph> ImportedStaticMeshSourceGraphsByStaticMesh;
	/** Renderer bindings that fell back to name scoring, each reported once (MeshBindingGuessed). */
	TSet<FString> ReportedGuessedMeshBindings;
	/** Built once per imported product; used by bone attachments and pose overrides. */
	TMap<USkeletalMesh*, FUnityImportedBoneIdentityMap> ImportedBoneIdentityMapsBySkeletalMesh;
	/**
	 * Immutable material state captured before preview Blueprints replace the
	 * shared SkeletalMesh asset assignments with UE-standard render materials.
	 * Every prefab instance must compose its differential state from this same
	 * baseline; reading the asset again would make the result depend on which
	 * Blueprint happened to be created first.
	 */
	TMap<USkeletalMesh*, TArray<UMaterialInterface*>> CanonicalSkeletalMeshAssetMaterials;
	TMap<USkeletalMesh*, TArray<UMaterialInterface*>> AssignedSkeletalMeshAssetMaterials;
	TMap<UStaticMesh*, TArray<UMaterialInterface*>> AssignedStaticMeshAssetMaterials;
	/** Materials finalized for rendering in this import; the importer does not change them afterwards. */
	TSet<UMaterialInterface*> FinalizedRenderMaterials;
	TObjectPtr<UlilToonMaterialInstance> InvisibleMaterial = nullptr;
	/** Stands for Unity's built-in default diffuse Material (Material Creation Mode None, built-in references). */
	TObjectPtr<UlilToonMaterialInstance> UnityDefaultMaterial = nullptr;
	TArray<FUnityMaterialData> UnityMaterials;
	/** Shader assets below Options.UnityShaderSearchDirectories by GUID: absolute file and Unity-style path. Built on first use. */
	TMap<FString, TPair<FString, FString>> SearchDirectoryShadersByGuid;
	bool bSearchDirectoryShadersIndexed = false;
	TArray<FUnityAnimationClipData> UnityAnimationClips;
	TSharedPtr<FUnityAnimatorSourceInventory> UnityAnimatorSources;
	TMap<FString, UStaticMesh*> SerializedStaticMeshesByReference;
	/** Independently resolved scene hierarchies; these never enter the Blueprint output pass. */
	TArray<TSharedPtr<FUnitySceneData>> Scenes;
	TArray<FUnityPrefabRendererData> PrefabRenderers;
	TArray<FUnityParticleSystemData> ParticleSystems;
	TMap<FString, UNiagaraSystem*> NiagaraSystemsByParticleKey;
	TArray<FUnityPrefabVariantData> PrefabVariants;
	/** Raw local/stripped object identities captured from Prefab YAML. */
	TArray<FUnityPrefabObjectAliasData> PrefabSerializedObjects;
	/** Final forward-composed identities for every acyclic Prefab placement. */
	TArray<FUnityPrefabObjectAliasData> PrefabObjectAliases;
	/** Dependency-ordered raw PrefabVariant indices; cyclic assets are omitted. */
	TArray<int32> PrefabVariantExpansionOrder;
	TArray<UObject*> CreatedAssets;
	/**
	 * Undo steps for edits to assets that a rollback does not delete. Run in reverse order
	 * before created assets are deleted.
	 */
	TArray<TFunction<void()>> RollbackActions;
	/** GUID + requested object name -> preflight-fixed AssetImportTask destination. */
	TMap<FString, FPlannedAssetDestination> PlannedImportedAssetDestinations;
	ElilToonRenderPipeline ProjectRenderPipeline = ElilToonRenderPipeline::BuiltIn;
	float ReferenceIlluminanceLux = 3.14f;
	ElilToonMaterialRenderPipeline SourceRenderPipeline = ElilToonMaterialRenderPipeline::ProjectDefault;
	bool bSourceLightsUseLinearIntensity = false;
	bool bSourceLightsUseLinearIntensityDetected = false;
	FString SourceRenderPipelineAssetGuid;
	FString SourceRenderPipelineDetection;
	ElilToonSourceUnityColorSpace SourceUnityColorSpace = ElilToonSourceUnityColorSpace::Linear;
	bool bPreferGammaFallbackWhenProjectSettingsMissing = false;
	bool bSourceUnityColorSpaceDetectedFromProjectSettings = false;
};

namespace UE::lilToon::UnityPackage
{
/**
 * Validated, asset-free preflight state. The context is heap allocated because
 * FGCObject instances must never move while registered with the collector.
 */
struct FImportPlan
{
	FImportPlan() = default;
	FImportPlan(const FImportPlan&) = delete;
	FImportPlan& operator=(const FImportPlan&) = delete;
	/** Deletes the files the plan staged; a plan can outlive the call that parsed it. */
	~FImportPlan();

	FImportRequest Request;
	TUniquePtr<FlilToonUnityPackageImportContext> Context;
	FString RequestedDestinationRoot;
	TMap<FString, FPlannedAssetDestination> PlannedImportedAssetDestinations;
	bool bUsesIsolatedSafeDestinationRoot = false;
	FString ValidationError;
	/** Start of the import and of its current "ImportStep Prepare" step, less any time an import dialog was open. */
	double PrepareStart = 0.0;
	double PrepareStepStart = 0.0;
	/** When PrepareImport returned the plan to its caller. */
	double PausedAt = 0.0;
};
}

using FlilToonImportProgress = TFunctionRef<bool(float, const FText&)>;
