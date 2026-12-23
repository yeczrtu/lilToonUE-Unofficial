#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

class UMaterialInterface;
class USkeletalMesh;
class UMaterialInstanceConstant;

namespace UE::lilToon::UnityPackage::Private
{
struct FUnityAdditionalMaterialReplayPlan
{
	int32 TargetSubMeshIndex = INDEX_NONE;
	TArray<int32> AdditionalMaterialIndices;
};

enum class EUnityAdditionalMaterialReferenceResolution : uint8
{
	Unresolved,
	ExplicitNull,
	Reference
};

/**
 * Unity's renderer rule for a dense material array: every element beyond the
 * authoritative submesh count redraws the final submesh in array order (Unity
 * Manual, Mesh Renderer; checked by rendering in Unity 2022.3).
 */
inline bool BuildUnityAdditionalMaterialReplayPlan(
	const int32 AuthoritativeSubMeshCount,
	const int32 EffectiveMaterialCount,
	FUnityAdditionalMaterialReplayPlan& OutPlan)
{
	OutPlan = FUnityAdditionalMaterialReplayPlan();
	if (AuthoritativeSubMeshCount < 0 || EffectiveMaterialCount < 0)
	{
		return false;
	}
	if (AuthoritativeSubMeshCount == 0 ||
		EffectiveMaterialCount <= AuthoritativeSubMeshCount)
	{
		return true;
	}
	OutPlan.TargetSubMeshIndex = AuthoritativeSubMeshCount - 1;
	OutPlan.AdditionalMaterialIndices.Reserve(
		EffectiveMaterialCount - AuthoritativeSubMeshCount);
	for (int32 MaterialIndex = AuthoritativeSubMeshCount;
		 MaterialIndex < EffectiveMaterialCount;
		 ++MaterialIndex)
	{
		OutPlan.AdditionalMaterialIndices.Add(MaterialIndex);
	}
	return true;
}

/**
 * Resolves the final material-array size directly from one composed Renderer
 * alias. Combined ModelPrefab placements intentionally use this canonical
 * object state instead of requiring a projected component Renderer row.
 */
int32 ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(
	const FUnityPrefabObjectAliasData& Alias);

/**
 * Resolves one dense material element from a composed Renderer alias. Copied
 * inherited elements are followed only through explicit alias provenance;
 * missing or cyclic provenance fails closed.
 */
EUnityAdditionalMaterialReferenceResolution
ResolveUnityPrefabAliasMaterialReferenceForAdditionalDraw(
	const FUnityPrefabObjectAliasData& Alias,
	int32 MaterialIndex,
	FUnityObjectRefLite& OutMaterialReference);

TArray<FString> MakeMaterialSlotLookupKeys(const FString& SlotName);
bool IsTransparentMaterialSlotName(const FString& SlotName);

int32 ScoreSemanticMaterialForSlot(
	const FString& DirectMaterialKey,
	const FString& MaterialKey,
	const FString& SlotKey,
	const TArray<FString>& VariantTokens);

int32 ScoreMaterialForSlot(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer,
	UMaterialInterface* Material,
	const FString& SlotName);

UMaterialInstanceConstant* GetOrCreateInvisibleMaterial(
	FlilToonUnityPackageImportContext& Context);

/** Stands for Unity's built-in default diffuse Material. */
UMaterialInstanceConstant* GetOrCreateUnityDefaultMaterial(
	FlilToonUnityPackageImportContext& Context);

/**
 * Reports, once per slot, a material chosen by the guessing fallback (names,
 * scores, votes, slot order) because Unity's rules did not decide it: a
 * MaterialSlotGuessed Warning in the Import Report and the Output Log.
 */
void ReportUnityMaterialSlotGuessed(
	FlilToonUnityPackageImportContext& Context,
	const FString& OwnerLabel,
	const FString& SlotName,
	const UMaterialInterface* Material,
	const FString& Method,
	const FString& WhyNotByRule,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset);
}
