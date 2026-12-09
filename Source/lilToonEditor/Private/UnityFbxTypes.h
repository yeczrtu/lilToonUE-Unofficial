#pragma once

#include "UnityImportReferenceTypes.h"
#include "UnityLocalTransformMapping.h"

/** Raw FBX node state retained in both Unity ModelImporter axis modes. */
struct FUnityModelSourceTransformData
{
	/** uFBX ADJUST_TRANSFORMS converts units on scene-root children only. */
	bool bIsTopLevel = false;
	bool bHasUnbakedLocalTransform = false;
	FVector UnbakedLocalPosition = FVector::ZeroVector;
	FVector4 UnbakedLocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector UnbakedLocalScale = FVector::OneVector;
	FUnityToUnrealLocalTransformMapping UnbakedToUnrealLocalMapping;

	bool bHasBakedLocalTransform = false;
	FVector BakedLocalPosition = FVector::ZeroVector;
	FVector4 BakedLocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector BakedLocalScale = FVector::OneVector;
	FUnityToUnrealLocalTransformMapping BakedToUnrealLocalMapping;

	/** Exact UE 5.8 Interchange joint UID; empty for non-joints. */
	FString ImportedJointUid;
};

/** One exact translated-scene node UID to final UE reference-skeleton binding. */
struct FUnityImportedBoneIdentityBinding
{
	FName BoneName = NAME_None;
	int32 BoneIndex = INDEX_NONE;
	FTransform ImportedNodeLocalTransform = FTransform::Identity;
	bool bHasImportedNodeLocalTransform = false;
	/** Source node pose in the same local/global space used for this UE bone. */
	FTransform ImportedNodeReferenceSpaceTransform = FTransform::Identity;
	/** Parent-global plus pipeline offset; used only for a baked root bone. */
	FTransform ImportedNodeReferenceSpaceParent = FTransform::Identity;
	bool bHasImportedNodeReferenceSpaceTransform = false;
	bool bReferencePoseUsesGlobalTransform = false;
};

/** Exact bindings captured from one imported SkeletalMesh scene graph. */
struct FUnityImportedBoneIdentityMap
{
	FString SourceGuid;
	bool bGraphResolved = false;
	TMap<FString, FUnityImportedBoneIdentityBinding> BindingsByImportedNodeUid;
};

struct FUnityFbxMaterialInfo
{
	FString MaterialName;
	/** Stable uFBX source element identity; repeated node rows share this value. */
	uint32 SourceMaterialElementId = MAX_uint32;
	/** Diffuse/base texture name used by Unity's BasedOnTextureName material naming mode. */
	FString BaseColorTextureName;
	/** Material slot name after UE 5.8 uFBX namespace, sanitation and collision rules. */
	FString ImportedMaterialName;
	/** Imported slot identity when UE's keep-FBX-namespace setting is enabled. */
	FString ImportedMaterialNameWithNamespace;
	FString MaterialLookupKey;
	FString NodeName;
	/** Raw FBX path used for Unity ModelImporter object matching. */
	FString NodePath;
	/** Exact UE 5.8 Interchange scene-node UID owning this slot. */
	FString ImportedNodeUid;
	/** Exact UE 5.8 Interchange mesh-node UID owning this slot. */
	FString MeshUid;
	/** Raw FBX node-material index; never use this as a Prefab array ordinal. */
	int32 NodeMaterialIndex = INDEX_NONE;
	/** Proven compact Unity Renderer.m_Materials ordinal. */
	int32 UnityMaterialIndex = INDEX_NONE;
	EUnityMaterialSemanticFamily SemanticFamily = EUnityMaterialSemanticFamily::None;
	TArray<FString> TextureNames;
	/** Exact canonical Unity ModelImporter Renderer fileID; zero means unresolved. */
	int64 RendererFileId = 0;
};

/** One non-empty uFBX material part in UE mesh-payload polygon-group order. */
struct FUnityFbxMeshMaterialPart
{
	int32 RawMaterialIndex = INDEX_NONE;
	FString ImportedMaterialName;
	FString ImportedMaterialNameWithNamespace;
};

/** Exact UE 5.8 uFBX payload layout for a translated mesh UID. */
struct FUnityFbxMeshMaterialLayout
{
	TArray<FUnityFbxMeshMaterialPart> PolygonGroups;
	bool bAmbiguous = false;
};

struct FUnityFbxMaterialMap
{
	FString SourceGuid;
	FString SourcePath;
	/** Every raw FBX node/material pair, retained for exact Interchange provenance matching. */
	TArray<FUnityFbxMaterialInfo> NodeMaterials;
	TArray<FUnityFbxMaterialInfo> NodeMaterialsInSkeletalImportOrder;
	/** Raw NodeMaterials index for each entry in NodeMaterialsInSkeletalImportOrder. */
	TArray<int32> NodeMaterialIndicesInSkeletalImportOrder;
	/** Payload polygon groups keyed by the exact translated Interchange mesh UID. */
	TMap<FString, FUnityFbxMeshMaterialLayout> MeshMaterialLayoutsByMeshUid;
	/** True only when the flat section stream is proven to represent one generated skeletal mesh. */
	bool bHasReliableSkeletalImportOrder = false;
};

/** One name row serialized by Unity's ModelImporter for a concrete subasset. */
struct FUnityModelExplicitSubassetName
{
	FString Name;
	int32 ClassId = 0;
	bool bHasClassId = false;
	bool bConflict = false;
};

/** Raw-uFBX identity of one canonical Unity ModelPrefab Renderer. */
struct FUnityModelRendererSourceIdentity
{
	FString ImportedNodeUid;
	FString MeshUid;
	bool bSkinned = false;
	bool bAmbiguous = false;
};

/** Exact source entries retained by one imported UE 5.8 SkeletalMesh factory. */
struct FUnitySkeletalMeshFbxSourceIdentity
{
	/** Every FBX mesh entry retained by the factory exposed an exact mesh-node UID. */
	bool bMeshUidInventoryComplete = false;
	/** Every retained FBX mesh entry resolved to one exact translated scene-node UID. */
	bool bSceneNodeUidInventoryComplete = false;
	TSet<FString> MeshUids;
	TSet<FString> SceneNodeUids;
	/** Exact mesh association keyed by namespace-independent scene-node UID. */
	TMap<FString, FString> MeshUidBySceneNodeUid;
};

/** One mesh source consumed by an imported SkeletalMesh LOD. */
struct FUnityImportedSkeletalMeshSourceEntry
{
	FString MeshUid;
	/** Empty when the factory source does not identify one unique scene instance. */
	FString SceneNodeUid;
	/** Matches BuildMeshReferences(): entries without a payload do not add sections. */
	bool bHasPayload = false;
};

/** Exact source sequence for one stored SkeletalMesh LOD. */
struct FUnityImportedSkeletalMeshLodSourceGraph
{
	TArray<FUnityImportedSkeletalMeshSourceEntry> MeshEntries;
};

/**
 * Compact factory/translated-node identity captured before Interchange removes
 * translated nodes from UInterchangeAssetImportData.
 */
struct FUnityImportedSkeletalMeshSourceGraph
{
	FString SourceGuid;
	bool bGraphResolved = false;
	bool bHasKeepSectionsSeparate = false;
	bool bKeepSectionsSeparate = false;
	FUnitySkeletalMeshFbxSourceIdentity SourceIdentity;
	/** Contains only valid factory LODs, in the order stored on USkeletalMesh. */
	TArray<FUnityImportedSkeletalMeshLodSourceGraph> ImportedLods;
};

/**
 * Exact mesh sources of one imported UE 5.8 StaticMesh, captured from its
 * factory node like FUnityImportedSkeletalMeshSourceGraph.
 */
struct FUnityImportedStaticMeshSourceGraph
{
	FString SourceGuid;
	bool bGraphResolved = false;
	/** Translated mesh-node UIDs whose payloads LOD 0 was built from, in factory order. */
	TArray<FString> Lod0MeshUids;
};

struct FUnityFbxMorphTargetInfo
{
	FString NodeName;
	FString NodePath;
	/** Exact UE 5.8 Interchange scene-node UID; empty means unresolved. */
	FString ImportedNodeUid;
	/** Exact UE 5.8 Interchange mesh-node UID; empty means unresolved. */
	FString MeshUid;
	TArray<FString> BlendShapeNames;

	struct FChannel
	{
		FString ChannelName;
		/** UE imported MorphTarget name for every FBX target frame, in frame order. */
		TArray<FString> ImportedTargetNames;
		/** FBX target frame full weights in Unity's serialized 0..100-style units. */
		TArray<float> FullWeights;
	};

	/** One entry per Unity/FBX blend-shape channel. */
	TArray<FChannel> BlendShapeChannels;
};

struct FUnityFbxMorphTargetMap
{
	FString SourceGuid;
	FString SourcePath;
	TArray<FUnityFbxMorphTargetInfo> Meshes;
};

struct FUnityHumanLimit
{
	bool bUseDefaultValues = true;
	FVector Min = FVector::ZeroVector;
	FVector Max = FVector::ZeroVector;
	FVector Center = FVector::ZeroVector;
};

struct FUnityHumanSkeletonBone
{
	FString Name;
	FString ParentName;
	FVector Position = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
	FVector Scale = FVector::OneVector;
};

struct FUnityModelImportSettings
{
	/** Exact ModelImporter.humanDescription.human assignments; never inferred from UE names. */
	TMap<FString, FString> HumanBoneNames;
	TMap<FString, FUnityHumanLimit> HumanLimits;
	TArray<FUnityHumanSkeletonBone> HumanSkeleton;
	FUnityObjectRefLite SourceAvatar;
	double UpperArmTwist = 0.5;
	double LowerArmTwist = 0.5;
	double UpperLegTwist = 0.5;
	double LowerLegTwist = 0.5;
	bool bHasTranslationDoF = false;
	bool bInvalidHumanDescription = false;
	bool bInvalidHumanBoneMapping = false;
	bool bHasFileIdsGeneration = false;
	int32 FileIdsGeneration = 0;
	/** ModelImporter serializedVersion; sets the default for a missing nodeNameCollisionStrategy. */
	bool bHasSerializedVersion = false;
	int32 SerializedVersion = 0;
	bool bHasNodeNameCollisionStrategy = false;
	int32 NodeNameCollisionStrategy = 0;
	bool bHasBakeAxisConversion = false;
	bool bBakeAxisConversion = false;
	bool bHasGlobalScale = false;
	double GlobalScale = 1.0;
	bool bHasUseFileScale = false;
	bool bUseFileScale = true;
	bool bHasImportBlendShapes = false;
	bool bImportBlendShapes = true;
	bool bHasAnimationType = false;
	bool bHasAvatarSetup = false;
	bool bHasNormalImportMode = false;
	bool bHasTangentImportMode = false;
	bool bHasNormalCalculationMode = false;
	bool bHasMaterialImportMode = false;
	bool bHasImportMaterials = false;
	bool bImportMaterials = true;
	bool bHasMaterialName = false;
	bool bHasMaterialSearch = false;
	bool bHasMaterialLocation = false;
	int32 MaterialImportMode = 1;
	/** remapMaterialsIfMaterialImportModeIsNone: externalObjects still apply when Material Creation Mode is None. */
	bool bRemapMaterialsIfMaterialImportModeIsNone = false;
	int32 MaterialName = 0;
	int32 MaterialSearch = 1;
	int32 MaterialLocation = 1;
	int32 NormalImportMode = 0;
	int32 TangentImportMode = 3;
	int32 NormalCalculationMode = 4;
	int32 AnimationType = 0;
	int32 AvatarSetup = 0;
};

/** Raw source names retained before fileID/path filtering, including ambiguous rows. */
struct FUnityHumanoidSourceJoint
{
	FString Name;
	FString ImportedJointUid;
};

/** Exact SourceAssetIdentifier(Material, name) remap serialized by ModelImporter. */
struct FUnityModelMaterialRemap
{
	/** FBX material name exactly as serialized (decoded, case-sensitive). */
	FString FbxMaterialName;
	FUnityObjectRefLite Material;
	bool bConflict = false;
};
