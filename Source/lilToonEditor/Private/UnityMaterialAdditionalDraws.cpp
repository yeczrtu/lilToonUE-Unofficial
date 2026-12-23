#include "UnityMaterialSlotResolver.h"
#include "UnityModelMaterialDefaults.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "UnityFbxAssetImporter.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityPrefabParser.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "Algo/Reverse.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/MeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Fbx/InterchangeFbxTranslator.h"
#include "InterchangeAssetImportData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Paths.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "lilToonMaterialDefinition.h"
#include "Materials/MaterialInstanceConstant.h"
#include "lilToonImportReport.h"
#include <initializer_list>

#include "UnityMaterialSlotResolverShared.h"

using namespace UE::lilToon::UnityPackage::Private;

namespace UE::lilToon::UnityPackage::Private
{
int32 ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(
	const FUnityPrefabObjectAliasData& Alias)
{
	if (Alias.bAmbiguous ||
		Alias.Kind != EUnityPrefabObjectKind::Renderer)
	{
		return INDEX_NONE;
	}
	if (Alias.bHasMaterialArraySizeOverride)
	{
		return FMath::Max(Alias.MaterialArraySizeOverride, 0);
	}
	return Alias.bHasKnownMaterialArrayBaselineSize
		? FMath::Max(Alias.KnownMaterialArrayBaselineSize, 0)
		: INDEX_NONE;
}

EUnityAdditionalMaterialReferenceResolution
ResolveUnityPrefabAliasMaterialReferenceForAdditionalDraw(
	const FUnityPrefabObjectAliasData& Alias,
	const int32 MaterialIndex,
	FUnityObjectRefLite& OutMaterialReference)
{
	OutMaterialReference = FUnityObjectRefLite();
	const int32 EffectiveMaterialCount =
		ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(Alias);
	if (MaterialIndex < 0 || EffectiveMaterialCount == INDEX_NONE ||
		MaterialIndex >= EffectiveMaterialCount)
	{
		return EUnityAdditionalMaterialReferenceResolution::Unresolved;
	}

	int32 CurrentIndex = MaterialIndex;
	bool bFollowingCopiedSource = false;
	TSet<int32> VisitedIndices;
	while (CurrentIndex >= 0 &&
		!VisitedIndices.Contains(CurrentIndex))
	{
		VisitedIndices.Add(CurrentIndex);
		if (const FUnityObjectRefLite* MaterialReference =
			Alias.MaterialOverrides.Find(CurrentIndex))
		{
			OutMaterialReference = *MaterialReference;
			return MaterialReference->IsValid()
				? EUnityAdditionalMaterialReferenceResolution::Reference
				: EUnityAdditionalMaterialReferenceResolution::ExplicitNull;
		}

		const int32* CopiedSourceIndex =
			Alias.MaterialCopiedSourceIndices.Find(CurrentIndex);
		if (!CopiedSourceIndex)
		{
			// An explicit final boundary materializes an unwritten element as
			// Unity null. A baseline-only gap is unresolved because its source
			// material was not proven.
			return Alias.bHasMaterialArraySizeOverride &&
					!bFollowingCopiedSource
				? EUnityAdditionalMaterialReferenceResolution::ExplicitNull
				: EUnityAdditionalMaterialReferenceResolution::Unresolved;
		}
		bFollowingCopiedSource = true;
		CurrentIndex = *CopiedSourceIndex;
	}

	return EUnityAdditionalMaterialReferenceResolution::Unresolved;
}

}

struct FAdditionalSkeletalRawOwner
{
	int64 RendererFileId = 0;
	FString MeshUid;
	FString ImportedNodeUid;
};

const TArray<FUnityObjectRefLite>& GetRendererMaterialBaseline(
	const FUnityPrefabRendererData& Renderer)
{
	return Renderer.bHasBaselineRendererState
		? Renderer.BaselineMaterials
		: Renderer.Materials;
}

int32 ResolveEffectiveRendererMaterialCountForAdditionalDraw(
	const FUnityPrefabRendererData& Renderer,
	const FUnityPrefabObjectAliasData* Alias)
{
	// A Prefab placement's array-size override is the final value and therefore
	// supersedes its source Renderer. The source effective size is used only when
	// the placement does not replace it.
	if (Alias && Alias->bHasMaterialArraySizeOverride)
	{
		return FMath::Max(Alias->MaterialArraySizeOverride, 0);
	}
	if (Renderer.bHasEffectiveMaterialArraySizeOverride)
	{
		return FMath::Max(Renderer.EffectiveMaterialArraySizeOverride, 0);
	}

	TOptional<int32> BaselineSize;
	auto AddBaselineSize = [&BaselineSize](const bool bKnown, const int32 Size)
	{
		if (!bKnown)
		{
			return true;
		}
		const int32 ClampedSize = FMath::Max(Size, 0);
		if (BaselineSize.IsSet() && BaselineSize.GetValue() != ClampedSize)
		{
			return false;
		}
		BaselineSize = ClampedSize;
		return true;
	};
	const TArray<FUnityObjectRefLite>& Baseline =
		GetRendererMaterialBaseline(Renderer);
	if (!AddBaselineSize(
			Renderer.bHasSerializedMaterials || !Baseline.IsEmpty(),
			Baseline.Num()) ||
		!AddBaselineSize(
			Alias && Alias->bHasKnownMaterialArrayBaselineSize,
			Alias ? Alias->KnownMaterialArrayBaselineSize : 0))
	{
		return INDEX_NONE;
	}
	return BaselineSize.IsSet() ? BaselineSize.GetValue() : INDEX_NONE;
}

bool ResolveAdditionalDrawMaterialReference(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& MaterialRef,
	UMaterialInterface*& OutMaterial)
{
	if (!MaterialRef.IsValid())
	{
		// The presence of the array element proves an explicit Unity null, which
		// Unity skips in an additional draw. Keep the element so the following
		// materials stay at their indices.
		OutMaterial = nullptr;
		return true;
	}
	OutMaterial = FindImportedMaterialByRef(Context, MaterialRef, nullptr, true);
	return OutMaterial != nullptr;
}

bool ResolveEffectiveAdditionalDrawMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabObjectAliasData& Alias,
	const int32 MaterialIndex,
	UMaterialInterface*& OutMaterial)
{
	FUnityObjectRefLite MaterialReference;
	const EUnityAdditionalMaterialReferenceResolution Resolution =
		ResolveUnityPrefabAliasMaterialReferenceForAdditionalDraw(
			Alias,
			MaterialIndex,
			MaterialReference);
	if (Resolution ==
		EUnityAdditionalMaterialReferenceResolution::ExplicitNull)
	{
		// Unity skips a None additional draw.
		OutMaterial = nullptr;
		return true;
	}
	return Resolution ==
			EUnityAdditionalMaterialReferenceResolution::Reference &&
		ResolveAdditionalDrawMaterialReference(
			Context,
			MaterialReference,
			OutMaterial);
}

bool ResolveEffectiveAdditionalDrawMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const FUnityPrefabObjectAliasData* Alias,
	const int32 MaterialIndex,
	UMaterialInterface*& OutMaterial)
{
	OutMaterial = nullptr;
	if (MaterialIndex < 0)
	{
		return false;
	}

	const TArray<FUnityObjectRefLite>& Baseline =
		GetRendererMaterialBaseline(Renderer);
	const FUnityObjectRefLite* MaterialRef = nullptr;
	int32 CopiedSourceIndex = INDEX_NONE;
	bool bHasCopiedSource = false;
	if (Alias)
	{
		MaterialRef = Alias->MaterialOverrides.Find(MaterialIndex);
		if (!MaterialRef)
		{
			if (const int32* SourceIndex =
				Alias->MaterialCopiedSourceIndices.Find(MaterialIndex))
			{
				CopiedSourceIndex = *SourceIndex;
				bHasCopiedSource = true;
			}
		}
	}
	if (!MaterialRef && !bHasCopiedSource)
	{
		MaterialRef = Renderer.EffectiveMaterialOverrides.Find(MaterialIndex);
		if (!MaterialRef)
		{
			if (const int32* SourceIndex =
				Renderer.EffectiveMaterialCopiedSourceIndices.Find(MaterialIndex))
			{
				CopiedSourceIndex = *SourceIndex;
				bHasCopiedSource = true;
			}
		}
	}
	if (bHasCopiedSource)
	{
		if (!Baseline.IsValidIndex(CopiedSourceIndex))
		{
			return false;
		}
		MaterialRef = &Baseline[CopiedSourceIndex];
	}
	if (!MaterialRef)
	{
		// Ordinary Prefab renderer rows are materialized to their final dense
		// array. ModelPrefab section rows intentionally retain their baseline and
		// use the alias differential handled above.
		if (!Renderer.bModelPrefabRendererSection &&
			Renderer.Materials.IsValidIndex(MaterialIndex))
		{
			MaterialRef = &Renderer.Materials[MaterialIndex];
		}
		else if (Baseline.IsValidIndex(MaterialIndex))
		{
			MaterialRef = &Baseline[MaterialIndex];
		}
	}
	if (!MaterialRef &&
		((Alias && Alias->bHasMaterialArraySizeOverride) ||
		 Renderer.bHasEffectiveMaterialArraySizeOverride) &&
		MaterialIndex < ResolveEffectiveRendererMaterialCountForAdditionalDraw(
			Renderer,
			Alias))
	{
		// An explicit final array boundary also materializes otherwise unwritten
		// elements. Preserve those Unity nulls at their exact indices instead of
		// shifting a later dense element or guessing a source material.
		return ResolveAdditionalDrawMaterialReference(
			Context,
			FUnityObjectRefLite(),
			OutMaterial);
	}
	return MaterialRef && ResolveAdditionalDrawMaterialReference(
		Context,
		*MaterialRef,
		OutMaterial);
}

static void ReportAdditionalMaterialMissing(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers, UObject* Mesh, int32 MaterialIndex)
{
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("AdditionalMaterialReferenceMissing"),
		FString::Printf(TEXT("Material %d is missing or ambiguous; like Unity, it is not drawn (its array position is kept)."), MaterialIndex),
		GetPrefabUnityGuid(Renderers), GetPrefabUnityPath(Renderers), Mesh);
}

bool FindUniqueStaticMeshGuidForAdditionalDraw(
	const FlilToonUnityPackageImportContext& Context,
	const UStaticMesh* StaticMesh,
	FString& OutGuid)
{
	OutGuid.Reset();
	for (const TPair<FString, TArray<UStaticMesh*>>& Pair :
		 Context.StaticMeshesByGuid)
	{
		if (!Pair.Value.Contains(StaticMesh))
		{
			continue;
		}
		if (!OutGuid.IsEmpty() &&
			!OutGuid.Equals(Pair.Key, ESearchCase::IgnoreCase))
		{
			OutGuid.Reset();
			return false;
		}
		OutGuid = Pair.Key;
	}
	return !OutGuid.IsEmpty();
}

TArray<FUnityAdditionalDraw> ResolveSkeletalAdditionalDraws(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	USkeletalMesh* SkeletalMesh,
	const bool bHasCompleteRendererInventory)
{
	TArray<FUnityAdditionalDraw> Result;
	if (!SkeletalMesh || Renderers.IsEmpty())
	{
		return Result;
	}
	const FString MeshGuid = FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	const FUnityFbxMaterialMap* MaterialMap =
		FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
	if (MeshGuid.IsEmpty() || !MaterialMap)
	{
		return Result;
	}

	TArray<TArray<int32>> ExactIndices;
	FExactFbxSkeletalSectionMap SectionMap;
	if (!BuildExactFbxNodeMaterialIndicesForSkeletalMesh(
			Context,
			MeshGuid,
			*SkeletalMesh,
			*MaterialMap,
			ExactIndices,
			&SectionMap) ||
		!SectionMap.bComplete)
	{
		return Result;
	}
	const FSkeletalMeshRenderData* RenderData =
		SkeletalMesh->GetResourceForRendering();
	if (!RenderData || !RenderData->IsLODDataReady() ||
		SectionMap.SectionsByLod.Num() != RenderData->LODRenderData.Num())
	{
		return Result;
	}
	for (int32 LODIndex = 0;
		 LODIndex < SectionMap.SectionsByLod.Num();
		 ++LODIndex)
	{
		if (SectionMap.SectionsByLod[LODIndex].Num() !=
			RenderData->LODRenderData[LODIndex].RenderSections.Num())
		{
			return Result;
		}
	}

	FUnityCombinedModelPrefabPlacementState CombinedPlacement;
	const EUnityCombinedModelPrefabPlacementResolution PlacementResolution =
		ResolveUnityCombinedModelPrefabPlacementState(
			Context,
			Renderers,
			MeshGuid,
			CombinedPlacement);
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Ambiguous)
	{
		return Result;
	}

	TMap<FString, const FUnityPrefabRendererData*> DirectRenderersByMeshUid;
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Missing)
	{
		if (!bHasCompleteRendererInventory)
		{
			return Result;
		}
		TArray<const FUnityPrefabRendererData*> DirectRenderers;
		for (const FUnityPrefabRendererData* Renderer : Renderers)
		{
			if (Renderer && !Renderer->bSynthesizedFromModelPrefab &&
				!Renderer->bModelPrefabRendererSection &&
				Renderer->Mesh.FileId != 0 &&
				Renderer->Mesh.Guid.Equals(
					MeshGuid,
					ESearchCase::IgnoreCase))
			{
				DirectRenderers.Add(Renderer);
			}
		}
		if (DirectRenderers.IsEmpty() ||
			!BuildExactDirectRenderersByMeshUid(
				Context,
				DirectRenderers,
				MeshGuid,
				DirectRenderersByMeshUid))
		{
			return Result;
		}
	}

	TMap<FString, FAdditionalSkeletalRawOwner> OwnersByKey;
	for (const TArray<FExactFbxSkeletalSectionOccurrence>& LOD :
		 SectionMap.SectionsByLod)
	{
		for (const FExactFbxSkeletalSectionOccurrence& Occurrence : LOD)
		{
			if (!MaterialMap->NodeMaterials.IsValidIndex(
					Occurrence.RawMaterialIndex))
			{
				return {};
			}
			const FUnityFbxMaterialInfo& Raw =
				MaterialMap->NodeMaterials[Occurrence.RawMaterialIndex];
			if (Raw.RendererFileId == 0 || Raw.MeshUid.IsEmpty())
			{
				continue;
			}
			const FString OwnerKey = FString::Printf(
				TEXT("%lld|%s|%s"),
				Raw.RendererFileId,
				*Raw.MeshUid,
				*Raw.ImportedNodeUid);
			FAdditionalSkeletalRawOwner& Owner =
				OwnersByKey.FindOrAdd(OwnerKey);
			Owner.RendererFileId = Raw.RendererFileId;
			Owner.MeshUid = Raw.MeshUid;
			Owner.ImportedNodeUid = Raw.ImportedNodeUid;
		}
	}

	TArray<FString> OwnerKeys;
	OwnersByKey.GetKeys(OwnerKeys);
	OwnerKeys.Sort();
	for (const FString& OwnerKey : OwnerKeys)
	{
		const FAdditionalSkeletalRawOwner& Owner =
			OwnersByKey.FindChecked(OwnerKey);
		const FUnityFbxMeshMaterialLayout* Layout =
			MaterialMap->MeshMaterialLayoutsByMeshUid.Find(Owner.MeshUid);
		if (!Layout || Layout->bAmbiguous || Layout->PolygonGroups.IsEmpty())
		{
			continue;
		}

		TArray<int32> RawIndicesBySubMesh;
		RawIndicesBySubMesh.Reserve(Layout->PolygonGroups.Num());
		bool bTopologyProven = true;
		for (int32 SubMeshIndex = 0;
			 SubMeshIndex < Layout->PolygonGroups.Num();
			 ++SubMeshIndex)
		{
			const FUnityFbxMeshMaterialPart& Part =
				Layout->PolygonGroups[SubMeshIndex];
			int32 MatchingRawIndex = INDEX_NONE;
			for (int32 RawIndex = 0;
				 RawIndex < MaterialMap->NodeMaterials.Num();
				 ++RawIndex)
			{
				const FUnityFbxMaterialInfo& Candidate =
					MaterialMap->NodeMaterials[RawIndex];
				if (Candidate.RendererFileId != Owner.RendererFileId ||
					!Candidate.MeshUid.Equals(
						Owner.MeshUid,
						ESearchCase::CaseSensitive) ||
					(!Owner.ImportedNodeUid.IsEmpty() &&
					 !Candidate.ImportedNodeUid.Equals(
						 Owner.ImportedNodeUid,
						 ESearchCase::CaseSensitive)) ||
					Candidate.NodeMaterialIndex != Part.RawMaterialIndex ||
					Candidate.UnityMaterialIndex != SubMeshIndex)
				{
					continue;
				}
				if (MatchingRawIndex != INDEX_NONE)
				{
					bTopologyProven = false;
					break;
				}
				MatchingRawIndex = RawIndex;
			}
			if (!bTopologyProven || MatchingRawIndex == INDEX_NONE)
			{
				bTopologyProven = false;
				break;
			}
			RawIndicesBySubMesh.Add(MatchingRawIndex);
		}
		if (!bTopologyProven)
		{
			continue;
		}

		const FUnityPrefabObjectAliasData* Alias = nullptr;
		const FUnityPrefabRendererData* Renderer = nullptr;
		bool bVisible = true;
		if (PlacementResolution ==
			EUnityCombinedModelPrefabPlacementResolution::Unique)
		{
			Alias = CombinedPlacement.FindRendererAlias(
				Owner.RendererFileId);
			if (!Alias ||
				!ResolveUnityPrefabAliasFinalVisibility(*Alias, bVisible))
			{
				continue;
			}
		}
		else
		{
			const FUnityPrefabRendererData* const* Found =
				DirectRenderersByMeshUid.Find(Owner.MeshUid);
			Renderer = Found ? *Found : nullptr;
			bVisible = Renderer && Renderer->IsVisible();
		}
		if (!Alias && !Renderer)
		{
			continue;
		}

		const int32 SubMeshCount = Layout->PolygonGroups.Num();
		const int32 EffectiveMaterialCount = Alias
			? ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(*Alias)
			: ResolveEffectiveRendererMaterialCountForAdditionalDraw(
				*Renderer,
				nullptr);
		FUnityAdditionalMaterialReplayPlan ReplayPlan;
		if (EffectiveMaterialCount == INDEX_NONE ||
			!BuildUnityAdditionalMaterialReplayPlan(
				SubMeshCount,
				EffectiveMaterialCount,
				ReplayPlan) ||
			ReplayPlan.AdditionalMaterialIndices.IsEmpty())
		{
			continue;
		}

		if (!RawIndicesBySubMesh.IsValidIndex(ReplayPlan.TargetSubMeshIndex))
		{
			continue;
		}
		const int32 LastRawIndex =
			RawIndicesBySubMesh[ReplayPlan.TargetSubMeshIndex];
		// Every section of the last submesh, in every LOD, draws one slot; the extra materials draw it again.
		FUnityAdditionalDraw Draw;
		Draw.bVisible = bVisible;
		bool bOneSlot = true;
		for (const TArray<FExactFbxSkeletalSectionOccurrence>& Occurrences : SectionMap.SectionsByLod)
		{
			for (const FExactFbxSkeletalSectionOccurrence& Occurrence : Occurrences)
			{
				if (Occurrence.RawMaterialIndex != LastRawIndex) { continue; }
				bOneSlot &= Draw.SlotIndex == INDEX_NONE || Draw.SlotIndex == Occurrence.EffectiveMaterialSlotIndex;
				Draw.SlotIndex = Occurrence.EffectiveMaterialSlotIndex;
			}
		}
		if (!bOneSlot || !SkeletalMesh->GetMaterials().IsValidIndex(Draw.SlotIndex))
		{
			continue;
		}

		for (const int32 MaterialIndex :
			 ReplayPlan.AdditionalMaterialIndices)
		{
			UMaterialInterface* Material = nullptr;
			const bool bResolved = Alias
				? ResolveEffectiveAdditionalDrawMaterial(
					Context,
					*Alias,
					MaterialIndex,
					Material)
				: ResolveEffectiveAdditionalDrawMaterial(
					Context,
					*Renderer,
					nullptr,
					MaterialIndex,
					Material);
			if (!bResolved)
			{
				ReportAdditionalMaterialMissing(Context, Renderers, SkeletalMesh, MaterialIndex);
				Material = nullptr;
			}
			Draw.Materials.Add(Material);
		}
		Result.Add(MoveTemp(Draw));
	}
	return Result;
}

TArray<FUnityAdditionalDraw> ResolveStaticAdditionalDraws(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* Renderer,
	UStaticMesh* StaticMesh)
{
	TArray<FUnityAdditionalDraw> Result;
	if (!Renderer || !StaticMesh || Renderer->bSkinned)
	{
		return Result;
	}
	FString MeshGuid;
	if (!FindUniqueStaticMeshGuidForAdditionalDraw(
			Context,
			StaticMesh,
			MeshGuid) ||
		!Renderer->Mesh.Guid.Equals(MeshGuid, ESearchCase::IgnoreCase) ||
		Renderer->Mesh.FileId == 0)
	{
		return Result;
	}
	const TMap<int64, FString>* MeshUids =
		FindModelMeshUidsBySubassetFileId(Context, MeshGuid);
	const FString* MeshUid = MeshUids
		? MeshUids->Find(Renderer->Mesh.FileId)
		: nullptr;
	const FUnityFbxMaterialMap* MaterialMap =
		FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
	const FUnityFbxMeshMaterialLayout* Layout =
		MaterialMap && MeshUid
			? MaterialMap->MeshMaterialLayoutsByMeshUid.Find(*MeshUid)
			: nullptr;
	if (!MeshUid || MeshUid->IsEmpty() || !Layout || Layout->bAmbiguous ||
		Layout->PolygonGroups.IsEmpty())
	{
		return Result;
	}

	const int32 SubMeshCount = Layout->PolygonGroups.Num();
	const int32 EffectiveMaterialCount =
		ResolveEffectiveRendererMaterialCountForAdditionalDraw(
			*Renderer,
			nullptr);
	FUnityAdditionalMaterialReplayPlan ReplayPlan;
	if (EffectiveMaterialCount == INDEX_NONE ||
		!BuildUnityAdditionalMaterialReplayPlan(
			SubMeshCount,
			EffectiveMaterialCount,
			ReplayPlan) ||
		ReplayPlan.AdditionalMaterialIndices.IsEmpty())
	{
		return Result;
	}
	FUnityAdditionalDraw Draw;
	const FStaticMeshRenderData* RenderData = StaticMesh->GetRenderData();
	for (int32 LODIndex = 0; RenderData && LODIndex < RenderData->LODResources.Num(); ++LODIndex)
	{
		const auto& Sections = RenderData->LODResources[LODIndex].Sections;
		if (Sections.Num() != SubMeshCount) { return Result; }
		const int32 SlotIndex = Sections[ReplayPlan.TargetSubMeshIndex].MaterialIndex;
		if (Draw.SlotIndex != INDEX_NONE && Draw.SlotIndex != SlotIndex) { return Result; }
		Draw.SlotIndex = SlotIndex;
	}
	if (!StaticMesh->GetStaticMaterials().IsValidIndex(Draw.SlotIndex)) { return Result; }

	for (const int32 MaterialIndex : ReplayPlan.AdditionalMaterialIndices)
	{
		UMaterialInterface* Material = nullptr;
		if (!ResolveEffectiveAdditionalDrawMaterial(
				Context,
				*Renderer,
				nullptr,
				MaterialIndex,
				Material))
		{
			ReportAdditionalMaterialMissing(Context, Renderers, StaticMesh, MaterialIndex);
			Material = nullptr;
		}
		Draw.Materials.Add(Material);
	}
	Result.Add(MoveTemp(Draw));
	return Result;
}

void ApplyAdditionalDraws(FlilToonUnityPackageImportContext& Context, UMeshComponent& Component, const TArray<FUnityAdditionalDraw>& Draws, const FString& ReportLabel)
{
	for (const FUnityAdditionalDraw& Draw : Draws)
	{
		// A slot takes one overlay material, which draws its sections once more.
		int32 Skipped = 0;
		bool bUsed = false;
		for (UMaterialInterface* Material : Draw.Materials)
		{
			if (!Material || !Draw.bVisible) { continue; }
			if (bUsed) { ++Skipped; continue; }
			Component.SetOverlayMaterial(Material, true, Draw.SlotIndex);
			bUsed = true;
		}
		if (Skipped > 0)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("AdditionalMaterialsSkipped"),
				FString::Printf(TEXT("%s: Unity draws the last submesh %d more time(s) than an overlay material can; those materials are not drawn."), *ReportLabel, Skipped));
		}
	}
}
