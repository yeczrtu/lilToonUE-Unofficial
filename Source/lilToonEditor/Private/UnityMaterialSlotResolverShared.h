#pragma once

#include "UnityMaterialSlotResolver.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include <initializer_list>

namespace UE::lilToon::UnityPackage::Private
{
UMaterialInstanceConstant* GetOrCreateInvisibleMaterial(FlilToonUnityPackageImportContext& Context);

TArray<UMaterialInterface*> ResolveRendererMaterials(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer);

UMaterialInterface* ResolveMaterialBySlotName(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer, const FString& SlotName);

UMaterialInterface* ResolveModelMaterialRemapBySlotName(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FString& SlotName,
	FString* OutMaterialGuid = nullptr);

bool ContainsTransparentSlotName(const TArray<FString>& SlotNames);

bool IslilToonMaterialTransparentLike(const UMaterialInterface* Material);

FString BuildSkeletalMeshSlotSectionSummary(const USkeletalMesh* SkeletalMesh, int32 SlotIndex);

UMaterialInterface* FindBestRendererMaterialForSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	int32& OutScore,
	FString& OutSourceLabel,
	bool& bOutSourceActive);

UMaterialInterface* FindModelMaterialRemapForSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	FString& OutSourceLabel,
	bool& bOutSourceActive);

FString FindSkeletalMeshUnityGuid(const FlilToonUnityPackageImportContext& Context, const USkeletalMesh* SkeletalMesh);

FString FindStaticMeshUnityGuid(const FlilToonUnityPackageImportContext& Context, const UStaticMesh* StaticMesh);

UMaterialInterface* ResolveModelMaterialRemapByRendererOrMeshGuid(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer,
	const FString& ImportedMeshGuid,
	const FString& SlotName,
	FString* OutMaterialGuid = nullptr);

UMaterialInterface* FindIndexedRendererMaterialForMeshSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& MeshGuid,
	int32 SlotIndex,
	const TArray<FString>& SlotNames,
	int32& OutScore,
	FString& OutSourceLabel,
	bool& bOutSourceActive);

UMaterialInterface* ResolveSemanticFallbackMaterialForSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	FString& OutReason,
	bool bAllowGenericCostumeFallback = true);

struct FExactFbxSkeletalSectionOccurrence
{
	int32 EffectiveMaterialSlotIndex = INDEX_NONE;
	int32 RawMaterialIndex = INDEX_NONE;
};

struct FExactFbxSkeletalSectionMap
{
	bool bComplete = false;
	TArray<TArray<FExactFbxSkeletalSectionOccurrence>> SectionsByLod;
};

bool BuildExactFbxNodeMaterialIndicesForSkeletalMesh(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh& SkeletalMesh,
	const FUnityFbxMaterialMap& MaterialMap,
	TArray<TArray<int32>>& OutIndices,
	FExactFbxSkeletalSectionMap* OutSectionMap = nullptr);

bool GetExactRendererLocalMaterialIdentity(
	const FUnityFbxMaterialInfo& MaterialInfo,
	FString& OutKey,
	FString& OutNameSuffix);

bool NormalizeExactRendererLocalSkeletalSlots(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh& SkeletalMesh,
	const FUnityFbxMaterialMap& MaterialMap,
	const FExactFbxSkeletalSectionMap& SectionMap,
	const TSet<int32>& RequiredSlotIndices,
	TArray<TArray<int32>>& InOutIndices);

struct FExactFbxSkeletalSlotProvenance
{
	const FUnityFbxMaterialMap* MaterialMap = nullptr;
	const TArray<int32>* RawIndices = nullptr;

	explicit operator bool() const
	{
		return MaterialMap && RawIndices && !RawIndices->IsEmpty();
	}
};

FExactFbxSkeletalSlotProvenance FindExactFbxMaterialProvenanceForSkeletalIndex(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh* SkeletalMesh,
	int32 SlotIndex,
	bool bReportIncompleteProvenance = true);

struct FExactSkeletalRendererMaterialState
{
	const TMap<int32, FUnityObjectRefLite>* MaterialOverrides = nullptr;
	const TMap<int32, int32>* MaterialCopiedSourceIndices = nullptr;
	bool bHasMaterialArraySizeOverride = false;
	int32 MaterialArraySizeOverride = 0;
	FString Label;

	explicit operator bool() const
	{
		return MaterialOverrides && MaterialCopiedSourceIndices;
	}
};

FExactSkeletalRendererMaterialState MakeExactSkeletalRendererMaterialState(
	const FUnityPrefabRendererData* Renderer);

FExactSkeletalRendererMaterialState MakeExactSkeletalRendererMaterialState(
	const FUnityPrefabObjectAliasData* Alias);

const TMap<int64, FString>* FindModelMeshUidsBySubassetFileId(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid);

/** Maps a Renderer's serialized m_Mesh reference to its exact FBX mesh UID. */
bool ResolveDirectRendererMeshUid(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const FString& MeshGuid,
	FString& OutMeshUid);

bool BuildExactDirectRenderersByMeshUid(
	const FlilToonUnityPackageImportContext& Context,
	const TArray<const FUnityPrefabRendererData*>& DirectRenderers,
	const FString& MeshGuid,
	TMap<FString, const FUnityPrefabRendererData*>& OutRenderersByMeshUid);

enum class EUnitySkeletalDefaultMaterialSource : uint8
{
	Unresolved,
	/** Unity's ModelImporter rules for the FBX material (remap, legacy search, embedded, None). */
	ModelRemapExact,
	/** The material most Renderers serialize at the exact Unity submesh. */
	RendererConsensus
};

struct FUnitySkeletalDefaultMaterial
{
	UMaterialInterface* Material = nullptr;
	EUnitySkeletalDefaultMaterialSource Source =
		EUnitySkeletalDefaultMaterialSource::Unresolved;
	/** Renderers that share the mesh serialize different materials here. */
	bool bRendererVotesDisagree = false;
	/** How the ModelImporter rule decided, or why it gave no Material. */
	FString Detail;
};

/**
 * Resolves the default material of the Unity submeshes behind raw FBX
 * node-material rows, never by name. Taking rows rather than a slot index
 * keeps the result valid across renderer-local slot normalization.
 */
FUnitySkeletalDefaultMaterial ResolveDefaultMaterialForRawRows(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FUnityFbxMaterialMap& MaterialMap,
	TConstArrayView<int32> RawIndices);

UMaterialInterface* ResolveExactSkeletalRendererMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FExactSkeletalRendererMaterialState& RendererState,
	const FUnityFbxMaterialInfo* FbxMaterialInfo,
	bool& bOutHasSerializedValue,
	int32& OutCanonicalMaterialIndex,
	FString& OutSourceLabel);

UMaterialInterface* FindCanonicalSkeletalMaterialForRendererIndex(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh* SkeletalMesh,
	int64 RendererFileId,
	int32 UnityMaterialIndex,
	const TArray<UMaterialInterface*>& CanonicalMaterials);

void ApplyUnityModelPrefabSlotVisibilityOverridesToSkeletalMesh(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityCombinedModelPrefabPlacementState& PlacementState,
	USkeletalMesh* SkeletalMesh,
	TArray<UMaterialInterface*>& Materials);

/**
 * Whether a polygon group name UE gave a payload group is the FBX part's
 * imported name (either namespace form), NAME_None for a material-less part,
 * or UE's "<name>_Section<id>" rename of a repeated name. Only confirms a
 * mapping that group order already proves.
 */
bool UnityImportedSlotNameMatchesPart(
	const FName ActualName,
	const FUnityFbxMeshMaterialPart& Part);

/**
 * The Unity submesh index each StaticMesh slot draws, proven by polygon-group
 * order against the Renderer's FBX mesh. False (with the reason) when the
 * order or the mesh does not prove every slot.
 */
bool BuildExactStaticSlotUnityMaterialIndices(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	UStaticMesh& StaticMesh,
	TArray<int32>& OutUnityIndexBySlot,
	FString& OutReason,
	TArray<FString>* OutFbxMaterialNameBySlot = nullptr);
}

FString GetPrefabDisplayName(const TArray<FUnityPrefabRendererData*>& Renderers);
FString GetPrefabUnityGuid(const TArray<FUnityPrefabRendererData*>& Renderers);
FString GetPrefabUnityPath(const TArray<FUnityPrefabRendererData*>& Renderers);
TArray<UMaterialInterface*> ResolveCanonicalSkeletalMeshAssetMaterials(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh);
