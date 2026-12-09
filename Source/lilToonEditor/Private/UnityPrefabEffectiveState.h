#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

/**
 * The canonical effective Renderer inventory for one placed Unity ModelPrefab.
 *
 * This is a read-only view over PrefabObjectAliases. It deliberately does not
 * manufacture FUnityPrefabRendererData rows: those rows describe UE component
 * placements, while aliases describe Unity objects and their final inherited
 * state. Mixing the two inventories was the source of lost Prefab differences.
 */
struct FUnityCombinedModelPrefabPlacementState
{
	const FUnityPrefabRendererData* Carrier = nullptr;
	FString AssetGuid;
	FString ModelGuid;
	FString PrefabInstanceIdentity;
	TMap<int64, const FUnityPrefabObjectAliasData*> RendererAliasesByCanonicalFileId;
	TSet<int64> AmbiguousCanonicalRendererFileIds;

	const FUnityPrefabObjectAliasData* FindRendererAlias(
		int64 CanonicalRendererFileId) const;

	TArray<const FUnityPrefabObjectAliasData*> GetRendererAliases() const;

	/** True for every projected row carrying this exact Unity placement. */
	bool IsPlacementCarrier(
		const FUnityPrefabRendererData* Renderer) const;
};

enum class EUnityCombinedModelPrefabPlacementResolution : uint8
{
	Missing,
	Unique,
	Ambiguous
};

/** True only when two aliases describe the same final canonical Renderer state. */
bool AreUnityPrefabRendererAliasesSemanticallyEquivalent(
	const FUnityPrefabObjectAliasData& Left,
	const FUnityPrefabObjectAliasData& Right);

/** Whether an alias carries a composed value rather than structural evidence only. */
bool HasUnityPrefabAliasEffectiveState(
	const FUnityPrefabObjectAliasData& Alias);

/** Exact equality used to coalesce duplicate evidence without parse-order precedence. */
bool AreUnityPrefabAliasEffectiveStatesEquivalent(
	const FUnityPrefabObjectAliasData& Left,
	const FUnityPrefabObjectAliasData& Right);

/** Copies only composed values; canonical identity and hierarchy remain untouched. */
void CopyUnityPrefabAliasEffectiveState(
	const FUnityPrefabObjectAliasData& Source,
	FUnityPrefabObjectAliasData& Destination);

/** Builds an exact alias view for a known whole-model placement carrier. */
bool BuildUnityCombinedModelPrefabPlacementState(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Carrier,
	FUnityCombinedModelPrefabPlacementState& OutState);

/** Selects exactly one carrier from a component's Renderer rows, then builds its alias view. */
EUnityCombinedModelPrefabPlacementResolution ResolveUnityCombinedModelPrefabPlacementState(
	const FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& ModelGuid,
	FUnityCombinedModelPrefabPlacementState& OutState);

/** Resolves final Renderer visibility without consulting a projected Renderer row. */
bool ResolveUnityPrefabAliasFinalVisibility(
	const FUnityPrefabObjectAliasData& Alias,
	bool& bOutVisible);

/** Materializes the final dense Unity m_BlendShapeWeights state of one alias. */
bool BuildUnityPrefabAliasBlendShapeWeights(
	const FUnityPrefabObjectAliasData& Alias,
	TArray<float>& OutWeights);
