#include "UnityMaterialSlotResolver.h"
#include "UnityModelMaterialDefaults.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "UnityFbxAssetImporter.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityPrefabParser.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "Algo/Reverse.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Fbx/InterchangeFbxTranslator.h"
#include "InterchangeAssetImportData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshModel.h"
#include "StaticMeshAttributes.h"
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

namespace
{
/** Repeats the triangles of a polygon group in a new group named SlotName and returns the group. */
FPolygonGroupID DuplicatePolygonGroup(FMeshDescription& Description, const FPolygonGroupID Source, const FName SlotName)
{
	const FPolygonGroupID Group = Description.CreatePolygonGroup();
	Description.PolygonGroupAttributes().SetAttribute(Group, MeshAttribute::PolygonGroup::ImportedMaterialSlotName, 0, SlotName);
	const TArray<FTriangleID> Triangles(Description.GetPolygonGroupTriangles(Source));
	for (const FTriangleID Triangle : Triangles)
	{
		const TArray<FVertexInstanceID> Corners(Description.GetTriangleVertexInstances(Triangle));
		Description.CreateTriangle(Group, Corners);
	}
	return Group;
}

FName MakeAdditionalSlotName(const FName SlotName, const int32 SlotIndex)
{
	return FName(*FString::Printf(TEXT("%s_Additional%d"), *SlotName.ToString(), SlotIndex));
}

void AddSkeletalSections(FlilToonUnityPackageImportContext& Context, USkeletalMesh& Mesh, const TArray<FUnityAdditionalDrawSlot>& Slots)
{
	const FSkeletalMeshModel* Model = Mesh.GetImportedModel();
	TArray<TMap<int32, int32>> SlotByGroupPerLod;
	{
		FScopedSkeletalMeshPostEditChange Rebuild(&Mesh);
		Mesh.PreEditChange(nullptr);
		TArray<FSkeletalMaterial> Materials = Mesh.GetMaterials();
		for (const FUnityAdditionalDrawSlot& Slot : Slots)
		{
			check(Materials.Num() == Slot.SlotIndex);
			const FName Name = MakeAdditionalSlotName(Materials[Slot.SourceSlotIndex].MaterialSlotName, Slot.SlotIndex);
			Materials.Emplace(GetOrCreateInvisibleMaterial(Context), true, false, Name, Name);
		}
		SlotByGroupPerLod.SetNum(Model->LODModels.Num());
		for (int32 LodIndex = 0; LodIndex < Model->LODModels.Num(); ++LodIndex)
		{
			FMeshDescription* Description = Mesh.HasMeshDescription(LodIndex) ? Mesh.GetMeshDescription(LodIndex) : nullptr;
			const FSkeletalMeshLODInfo* Info = Mesh.GetLODInfo(LodIndex);
			if (!Description || !Info) { continue; }
			for (const FUnityAdditionalDrawSlot& Slot : Slots)
			{
				// A section's material index is the index of its polygon group; the LOD's map gives its slot.
				TSet<int32> Groups;
				const TArray<FSkelMeshSection>& Sections = Model->LODModels[LodIndex].Sections;
				for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
				{
					const int32 Mapped = Info->LODMaterialMap.IsValidIndex(SectionIndex) ? Info->LODMaterialMap[SectionIndex] : INDEX_NONE;
					if ((Mapped != INDEX_NONE ? Mapped : Sections[SectionIndex].MaterialIndex) == Slot.SourceSlotIndex) { Groups.Add(Sections[SectionIndex].MaterialIndex); }
				}
				for (const int32 Group : Groups)
				{
					const FPolygonGroupID Added = DuplicatePolygonGroup(*Description, FPolygonGroupID(Group), Materials[Slot.SlotIndex].ImportedMaterialSlotName);
					SlotByGroupPerLod[LodIndex].Add(Added.GetValue(), Slot.SlotIndex);
				}
			}
			Mesh.CommitMeshDescription(LodIndex);
		}
		Mesh.SetMaterials(Materials);
	}
	// The new groups follow the old ones, so the old sections keep their place in the LOD's map.
	for (int32 LodIndex = 0; LodIndex < SlotByGroupPerLod.Num(); ++LodIndex)
	{
		FSkeletalMeshLODInfo* Info = Mesh.GetLODInfo(LodIndex);
		const TArray<FSkelMeshSection>& Sections = Model->LODModels[LodIndex].Sections;
		for (int32 SectionIndex = 0; Info && SectionIndex < Sections.Num(); ++SectionIndex)
		{
			if (const int32* Slot = SlotByGroupPerLod[LodIndex].Find(Sections[SectionIndex].MaterialIndex))
			{
				while (Info->LODMaterialMap.Num() <= SectionIndex) { Info->LODMaterialMap.Add(INDEX_NONE); }
				Info->LODMaterialMap[SectionIndex] = *Slot;
			}
		}
	}
	Mesh.PostEditChange();
}

void AddStaticSections(FlilToonUnityPackageImportContext& Context, UStaticMesh& Mesh, const TArray<FUnityAdditionalDrawSlot>& Slots)
{
	TArray<FStaticMaterial>& Materials = Mesh.GetStaticMaterials();
	for (const FUnityAdditionalDrawSlot& Slot : Slots)
	{
		check(Materials.Num() == Slot.SlotIndex);
		const FName Name = MakeAdditionalSlotName(Materials[Slot.SourceSlotIndex].MaterialSlotName, Slot.SlotIndex);
		Materials.Emplace(GetOrCreateInvisibleMaterial(Context), Name, Name);
		for (int32 LodIndex = 0; LodIndex < Mesh.GetNumSourceModels(); ++LodIndex)
		{
			FMeshDescription* Description = Mesh.IsMeshDescriptionValid(LodIndex) ? Mesh.GetMeshDescription(LodIndex) : nullptr;
			if (!Description) { continue; }
			const FStaticMeshLODResources& Resource = Mesh.GetRenderData()->LODResources[LodIndex];
			int32 SourceSection = INDEX_NONE;
			for (int32 Index = 0; Index < Resource.Sections.Num(); ++Index)
			{
				if (Resource.Sections[Index].MaterialIndex == Slot.SourceSlotIndex) { SourceSection = Index; }
			}
			if (SourceSection == INDEX_NONE) { continue; }
			// Sections follow the polygon groups that have triangles.
			TArray<FPolygonGroupID> Groups;
			for (const FPolygonGroupID Group : Description->PolygonGroups().GetElementIDs())
			{
				if (Description->GetNumPolygonGroupPolygons(Group) > 0) { Groups.Add(Group); }
			}
			if (!Groups.IsValidIndex(SourceSection)) { continue; }
			DuplicatePolygonGroup(*Description, Groups[SourceSection], Name);
			Mesh.CommitMeshDescription(LodIndex);
			FMeshSectionInfo Section = Mesh.GetSectionInfoMap().Get(LodIndex, SourceSection);
			Section.MaterialIndex = Slot.SlotIndex;
			Mesh.GetSectionInfoMap().Set(LodIndex, Groups.Num(), Section);
			Mesh.GetOriginalSectionInfoMap().Set(LodIndex, Groups.Num(), Section);
		}
	}
	Mesh.PostEditChange();
}
}

void AppendAdditionalDraws(
	FlilToonUnityPackageImportContext& Context,
	UObject& Mesh,
	const int32 MeshSlotCount,
	const TArray<FUnityAdditionalDraw>& Draws,
	TArray<UMaterialInterface*>& InOutMaterials)
{
	TArray<FUnityAdditionalDrawSlot>& Slots = Context.AdditionalDrawSlotsByMesh.FindOrAdd(&Mesh);
	TMap<int32, int32> Used;
	for (const FUnityAdditionalDraw& Draw : Draws)
	{
		for (UMaterialInterface* Material : Draw.Materials)
		{
			// The n-th repeat of a slot is one mesh section, shared by every component of the mesh.
			int32 Skip = Used.FindOrAdd(Draw.SlotIndex)++;
			const FUnityAdditionalDrawSlot* Slot = Slots.FindByPredicate([&](const FUnityAdditionalDrawSlot& Entry) { return Entry.SourceSlotIndex == Draw.SlotIndex && Skip-- == 0; });
			if (!Slot) { Slot = &Slots.Add_GetRef({Draw.SlotIndex, MeshSlotCount + Slots.Num()}); }
			while (InOutMaterials.Num() <= Slot->SlotIndex) { InOutMaterials.Add(nullptr); }
			InOutMaterials[Slot->SlotIndex] = Material && Draw.bVisible ? Material : GetOrCreateInvisibleMaterial(Context);
		}
	}
	if (Slots.IsEmpty()) { Context.AdditionalDrawSlotsByMesh.Remove(&Mesh); }
}

void BuildAdditionalDrawSections(FlilToonUnityPackageImportContext& Context)
{
	for (const TPair<UObject*, TArray<FUnityAdditionalDrawSlot>>& Pair : Context.AdditionalDrawSlotsByMesh)
	{
		FUnityImportStepTimer Timer(TEXT("Mesh.AdditionalSections"));
		if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Pair.Key)) { AddSkeletalSections(Context, *SkeletalMesh, Pair.Value); }
		else if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Pair.Key)) { AddStaticSections(Context, *StaticMesh, Pair.Value); }
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("AdditionalDrawSections"),
			FString::Printf(TEXT("%s: added %d section(s) for materials beyond the submesh count, which Unity draws with the last submesh."), *Pair.Key->GetName(), Pair.Value.Num()),
			FString(), FString(), Pair.Key);
	}
}
