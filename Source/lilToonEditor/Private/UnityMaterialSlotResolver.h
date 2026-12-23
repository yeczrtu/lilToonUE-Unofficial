#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

class UMaterialInterface;
class USkeletalMesh;
class UStaticMesh;

enum class EUnitySkeletalMeshFbxNodeMatch : uint8
{
	Unresolved,
	NoMatch,
	Match
};

struct FUnitySkeletalPrefabMaterialSlotRequest
{
	USkeletalMesh* SkeletalMesh = nullptr;
	TArray<FUnityPrefabRendererData*> Renderers;
	bool bHasCompleteRendererInventory = false;
};

TArray<UMaterialInterface*> ResolveStaticMeshMaterials(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer,
	UStaticMesh* StaticMesh);

/**
 * A Scene StaticMesh Renderer's materials by Unity's rules only, never by
 * name. Unresolved slots get the engine default material and a Warning.
 */
TArray<UMaterialInterface*> ResolveSceneStaticMeshMaterials(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	UStaticMesh* StaticMesh);

// Resolves only model-authoritative defaults. Prefab material/active overrides
// belong on components because multiple prefabs can share the same mesh asset.
TArray<UMaterialInterface*> ResolveCanonicalSkeletalMeshAssetMaterials(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh);

// With a Renderer, slots are mapped to the FBX materials of that Renderer's mesh.
TArray<UMaterialInterface*> ResolveCanonicalStaticMeshAssetMaterials(
	FlilToonUnityPackageImportContext& Context,
	UStaticMesh* StaticMesh,
	const FUnityPrefabRendererData* Renderer = nullptr);

TArray<UMaterialInterface*> ResolveSkeletalMeshMaterialsForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	USkeletalMesh* SkeletalMesh,
	bool bHasCompleteRendererInventory);

/** Unity draws the last submesh again with every material beyond the submesh count. */
struct FUnityAdditionalDraw
{
	int32 SlotIndex = INDEX_NONE;
	bool bVisible = true;
	TArray<UMaterialInterface*> Materials;
};

TArray<FUnityAdditionalDraw> ResolveSkeletalAdditionalDraws(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	USkeletalMesh* SkeletalMesh,
	bool bHasCompleteRendererInventory);

TArray<FUnityAdditionalDraw> ResolveStaticAdditionalDraws(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* Renderer,
	UStaticMesh* StaticMesh);

/** Reserves mesh slots for the draws and puts their materials there. BuildAdditionalDrawSections adds the sections later. */
void AppendAdditionalDraws(
	FlilToonUnityPackageImportContext& Context,
	UObject& Mesh,
	int32 MeshSlotCount,
	const TArray<FUnityAdditionalDraw>& Draws,
	TArray<UMaterialInterface*>& InOutMaterials);

/** Adds the reserved sections to the meshes. The exact slot provenance of a mesh ends here, so every component is set up before. */
void BuildAdditionalDrawSections(FlilToonUnityPackageImportContext& Context);

/**
 * Restores independently addressable source submesh slots when FBX import
 * merged their slots. Never leaves redundant, unreferenced original slots.
 * Call once with the complete request inventory before components are
 * configured so slot topology never depends on component traversal order.
 */
void PrepareSkeletalMeshMaterialSlotsForPrefabs(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnitySkeletalPrefabMaterialSlotRequest>& Requests);

/**
 * Tests one canonical ModelPrefab Renderer against the exact FBX scene-node
 * provenance retained by an imported SkeletalMesh. No asset-name fallback is
 * used; incomplete Interchange provenance returns Unresolved.
 */
EUnitySkeletalMeshFbxNodeMatch MatchUnityModelRendererToSkeletalMeshFbxNode(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	USkeletalMesh* SkeletalMesh);

/** Exact canonical Renderer overload used by the Prefab alias graph. */
EUnitySkeletalMeshFbxNodeMatch MatchUnityModelRendererToSkeletalMeshFbxNode(
	FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	int64 CanonicalRendererFileId,
	USkeletalMesh* SkeletalMesh);

/** Matches a direct Prefab Renderer.m_Mesh through Unity's explicit subasset row. */
EUnitySkeletalMeshFbxNodeMatch MatchUnityMeshSubassetToSkeletalMeshFbxNode(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	int64 MeshFileId,
	USkeletalMesh* SkeletalMesh);

FString GetPrefabDisplayName(const TArray<FUnityPrefabRendererData*>& Renderers);
FString GetPrefabUnityGuid(const TArray<FUnityPrefabRendererData*>& Renderers);
FString GetPrefabUnityPath(const TArray<FUnityPrefabRendererData*>& Renderers);
FString GetPrefabAssetHash(const TArray<FUnityPrefabRendererData*>& Renderers);
