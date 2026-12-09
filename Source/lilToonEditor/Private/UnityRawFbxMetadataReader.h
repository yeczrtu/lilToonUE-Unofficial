#pragma once

#include "CoreMinimal.h"
#include "UnityLocalTransformMapping.h"
#include "UnityModelImporterNodeNames.h"

/**
 * Source-only FBX metadata consumed by the Unity package importer.
 *
 * The public shape deliberately contains no uFBX types. This keeps the pinned
 * third-party implementation private to a single translation unit and avoids
 * ABI/symbol conflicts with Unreal's Interchange copy of uFBX.
 */
struct FUnityRawFbxObjectNode
{
	uint32 SourceElementId = MAX_uint32;
	/** Authored FBX node name; Unity names Mesh subassets after it. */
	FString SourceName;
	/**
	 * ModelImporter GameObject name after nodeNameCollisionStrategy uniquing.
	 * Empty when the file or .meta does not prove it.
	 */
	FString Name;
	/**
	 * ModelImporter path below the FBX scene root, built from Name. Empty when
	 * this node's or an ancestor's name is not proven.
	 */
	FString RelativePath;
	/** Direct child of the FBX scene root; used to derive the model component basis. */
	bool bIsTopLevel = false;
	bool bHasMesh = false;
	/** Unity imports this node as a SkinnedMeshRenderer, not a MeshRenderer. */
	bool bUsesSkinnedMeshRenderer = false;
	/** Exact compact Unity Renderer.m_Materials length, including null parts. */
	bool bHasAuthoritativeUnityMaterialArraySize = false;
	int32 UnityMaterialArraySize = 0;
	/** Exact Unity SkinnedMeshRenderer.m_BlendShapeWeights channel count. */
	bool bHasAuthoritativeUnityBlendShapeArraySize = false;
	int32 UnityBlendShapeArraySize = 0;
	/** UE 5.8 Interchange joint classification: Node->bone || IsInSkeleton(*Node). */
	bool bIsImportedJoint = false;

	FVector UnbakedLocalPosition = FVector::ZeroVector;
	FQuat UnbakedLocalRotation = FQuat::Identity;
	FVector UnbakedLocalScale = FVector::OneVector;
	bool bHasFiniteUnbakedLocalTransform = false;
	FUnityToUnrealLocalTransformMapping UnbakedToUnrealLocalMapping;

	FVector BakedLocalPosition = FVector::ZeroVector;
	FQuat BakedLocalRotation = FQuat::Identity;
	FVector BakedLocalScale = FVector::OneVector;
	bool bHasFiniteBakedLocalTransform = false;
	FUnityToUnrealLocalTransformMapping BakedToUnrealLocalMapping;

	/** Exact UE 5.8 Interchange scene-node UID, independent of display labels. */
	FString ImportedNodeUid;
	/** Exact UE 5.8 Interchange mesh-payload UID and its authored FBX name. */
	FString MeshUid;
	FString SourceMeshName;
};

struct FUnityRawFbxTextureReference
{
	FString Name;
	FString AbsoluteFilename;
	FString RelativeFilename;
};

struct FUnityRawFbxMaterialSlot
{
	FString MaterialName;
	/** Stable uFBX source element identity; repeated node rows share this value. */
	uint32 MaterialElementId = MAX_uint32;
	/** Diffuse/base texture name used by Unity's legacy material naming rule. */
	FString BaseColorTextureName;
	/** Material slot name produced by UE 5.8 uFBX sanitation/namespace/collision rules. */
	TOptional<FString> ImportedMaterialName;
	/** The same imported material identity when UE's keep-FBX-namespace setting is enabled. */
	TOptional<FString> ImportedMaterialNameWithNamespace;
	/** Authored FBX node name, as UE's slot naming sees it. */
	FString NodeName;
	/** Authored FBX hierarchy path; Renderer identities use ImportedNodeUid/MeshUid instead. */
	FString NodePath;
	/** Exact UE 5.8 Interchange scene-node UID owning this slot. */
	FString ImportedNodeUid;
	/** Exact UE 5.8 Interchange mesh-node UID owning this slot. */
	FString MeshUid;
	int32 NodeMaterialIndex = INDEX_NONE;
	/**
	 * Unity Renderer.m_Materials ordinal after empty FBX material parts are
	 * compacted in material-part usage order. INDEX_NONE means that the exact
	 * compact layout could not be proven.
	 */
	int32 UnityMaterialIndex = INDEX_NONE;
	/** Matches the legacy skeletal importer: skinned node and referenced by at least one polygon. */
	bool bInSkeletalImportOrder = false;
	/**
	 * Shared by every node slot that references the same FBX material. A single
	 * material is commonly instanced on many nodes, so retaining one immutable
	 * texture graph avoids multiplying both extraction work and cache memory.
	 */
	TSharedPtr<const TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe> TextureReferences;

	TConstArrayView<FUnityRawFbxTextureReference> GetTextureReferences() const
	{
		return TextureReferences.IsValid()
			? TConstArrayView<FUnityRawFbxTextureReference>(*TextureReferences)
			: TConstArrayView<FUnityRawFbxTextureReference>();
	}
};

/** One polygon group emitted by the UE 5.8 uFBX mesh payload translator. */
struct FUnityRawFbxMeshMaterialPart
{
	/** Index into ufbx_mesh::material_parts / materials before empty parts are removed. */
	int32 RawMaterialIndex = INDEX_NONE;
	/** UE material-slot identity for both translator namespace settings. */
	FString ImportedMaterialName;
	FString ImportedMaterialNameWithNamespace;
};

/** Exact polygon-group stream for one translated uFBX mesh payload. */
struct FUnityRawFbxMeshMaterialLayout
{
	FString MeshUid;
	TArray<FUnityRawFbxMeshMaterialPart> PolygonGroups;
	/** False when the exact UE payload layout could not be reproduced safely. */
	bool bComplete = false;
};

struct FUnityRawFbxMorphTargetFrame
{
	FString ShapeName;
	/** Shape element name after UE 5.8 uFBX sanitation and collision handling. */
	TOptional<FString> ImportedShapeName;
	/** Raw uFBX normalized channel weight (1.0 corresponds to Unity/FBX 100). */
	double TargetWeight = 0.0;
};

struct FUnityRawFbxMorphTargetChannel
{
	FString DeformerName;
	FString ChannelName;
	/** Channel index within its owning blend deformer, matching UE's fallback-name scope. */
	int32 DeformerChannelIndex = INDEX_NONE;
	TOptional<FString> ImportedDeformerName;
	TOptional<FString> ImportedChannelName;
	TArray<FUnityRawFbxMorphTargetFrame> Frames;
};

struct FUnityRawFbxMorphTargetMesh
{
	/** ModelImporter GameObject name; empty when not proven. */
	FString NodeName;
	/** ModelImporter path starting at RootNode; empty when any name on it is not proven. */
	FString NodePath;
	/** Exact UE 5.8 Interchange scene-node UID owning this morph payload. */
	FString ImportedNodeUid;
	/** Exact UE 5.8 Interchange mesh-node UID retained from the owning FBX mesh. */
	FString MeshUid;
	TArray<FUnityRawFbxMorphTargetChannel> Channels;
};

struct FUnityRawFbxMetadata
{
	/** Stable cache key derived from the exact source bytes. */
	FString ContentHash;
	/** Number of metres represented by one source FBX scene unit. */
	double UnitMeters = 0.0;
	/** Rule used for the ModelImporter names in ObjectNodes and MorphTargetMeshes. */
	EUnityNodeNameCollisionStrategy NodeNameCollisionStrategy = EUnityNodeNameCollisionStrategy::Unknown;
	TArray<FUnityRawFbxObjectNode> ObjectNodes;
	/** Ordered to match the material traversal of UE's legacy FBX importer. */
	TArray<FUnityRawFbxMaterialSlot> MaterialSlots;
	/** Ordered per mesh exactly as UE 5.8 creates payload polygon groups. */
	TArray<FUnityRawFbxMeshMaterialLayout> MeshMaterialLayouts;
	TArray<FUnityRawFbxMorphTargetMesh> MorphTargetMeshes;
};

struct FUnityRawFbxMetadataReadResult
{
	TSharedPtr<const FUnityRawFbxMetadata, ESPMode::ThreadSafe> Metadata;
	FString Error;
	bool bCacheHit = false;
	double FileReadAndHashSeconds = 0.0;
	double ParseSeconds = 0.0;

	bool IsSuccess() const
	{
		return Metadata.IsValid();
	}
};

/**
 * Reads and parses an FBX once, producing every source-metadata view required
 * by material, model-object and morph resolution. Node names and paths follow
 * the ModelImporter's NodeNameCollisionStrategy for this FBX's .meta.
 *
 * KnownContentHash is trusted only in canonical `blake3-160:` plus 40 hex
 * form. Any other value is ignored and recomputed from the loaded bytes.
 * Successful and failed parses share a bounded, thread-safe in-process cache
 * keyed by that canonical content hash and the naming strategy.
 */
FUnityRawFbxMetadataReadResult ReadUnityRawFbxMetadata(
	const FString& Filename,
	const FString& KnownContentHash,
	EUnityNodeNameCollisionStrategy NodeNameCollisionStrategy);
