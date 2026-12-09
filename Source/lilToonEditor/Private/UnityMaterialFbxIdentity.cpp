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
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Fbx/InterchangeFbxTranslator.h"
#include "InterchangeAssetImportData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/Paths.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonUnityPackageImportData.h"
#include <initializer_list>

#include "UnityMaterialSlotResolverShared.h"

using namespace UE::lilToon::UnityPackage::Private;

namespace UE::lilToon::UnityPackage::Private
{
bool UnityImportedSlotNameMatchesPart(
	const FName ActualName,
	const FUnityFbxMeshMaterialPart& Part)
{
	const FString Actual = ActualName.ToString();
	// UE names a material-less group NAME_None and renames a repeated name in
	// one LOD to "<name>_Section<group id>" (RemapPolygonGroups).
	auto Matches = [&Actual, ActualName](const FString& Expected)
	{
		const FString Base = Expected.IsEmpty() ? FName(NAME_None).ToString() : Expected;
		if (Expected.IsEmpty() ? ActualName.IsNone() : Actual.Equals(Base, ESearchCase::IgnoreCase))
		{
			return true;
		}
		const FString Prefix = Base + TEXT("_Section");
		if (!Actual.StartsWith(Prefix, ESearchCase::IgnoreCase) || Actual.Len() == Prefix.Len())
		{
			return false;
		}
		for (int32 Index = Prefix.Len(); Index < Actual.Len(); ++Index)
		{
			if (!FChar::IsDigit(Actual[Index]))
			{
				return false;
			}
		}
		return true;
	};
	return Matches(Part.ImportedMaterialName) ||
		Matches(Part.ImportedMaterialNameWithNamespace);
}

const FUnitySkeletalMeshFbxSourceIdentity* FindCapturedFbxSourceIdentity(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || MeshGuid.IsEmpty())
	{
		return nullptr;
	}
	const FUnityImportedSkeletalMeshSourceGraph* SourceGraph =
		Context.ImportedSkeletalMeshSourceGraphsBySkeletalMesh.Find(SkeletalMesh);
	return SourceGraph && SourceGraph->bGraphResolved &&
		SourceGraph->SourceGuid.Equals(MeshGuid, ESearchCase::IgnoreCase)
		? &SourceGraph->SourceIdentity
		: nullptr;
}

bool BuildExactFbxNodeMaterialIndicesFromCapturedImportGraph(
	USkeletalMesh& SkeletalMesh,
	const FUnityImportedSkeletalMeshSourceGraph& ImportGraph,
	const FUnityFbxMaterialMap& MaterialMap,
	TArray<TArray<int32>>& OutIndices,
	FExactFbxSkeletalSectionMap* OutSectionMap = nullptr,
	FString* OutReason = nullptr,
	FString* OutNameNote = nullptr)
{
	if (OutSectionMap)
	{
		*OutSectionMap = FExactFbxSkeletalSectionMap();
	}
	OutIndices.SetNum(SkeletalMesh.GetMaterials().Num());
	for (TArray<int32>& SlotIndices : OutIndices)
	{
		SlotIndices.Reset();
	}
	UInterchangeAssetImportData* ImportData =
		UInterchangeAssetImportData::GetFromObject(&SkeletalMesh);
	if (!ImportGraph.bGraphResolved ||
		!ImportGraph.bHasKeepSectionsSeparate ||
		!ImportGraph.bKeepSectionsSeparate ||
		ImportGraph.ImportedLods.IsEmpty())
	{
		if (OutReason)
		{
			*OutReason = !ImportGraph.bGraphResolved
				? TEXT("The Interchange source graph was not captured.")
				: (ImportGraph.ImportedLods.IsEmpty()
					? TEXT("The captured source graph has no LOD.")
					: TEXT("The mesh was not imported with Keep Sections Separate."));
		}
		return false;
	}
	const UInterchangeFbxTranslatorSettings* TranslatorSettings =
		ImportData
			? Cast<UInterchangeFbxTranslatorSettings>(
				ImportData->GetTranslatorSettings())
			: nullptr;
	if (TranslatorSettings)
	{
		const_cast<UInterchangeFbxTranslatorSettings*>(TranslatorSettings)
			->ClearFlags(RF_Standalone);
	}

	TMap<FString, TMap<int32, TArray<int32>>> RawIndicesByMeshUidAndPart;
	for (int32 RawIndex = 0;
		 RawIndex < MaterialMap.NodeMaterials.Num();
		 ++RawIndex)
	{
		const FUnityFbxMaterialInfo& MaterialInfo =
			MaterialMap.NodeMaterials[RawIndex];
		if (!MaterialInfo.MeshUid.IsEmpty() &&
			MaterialInfo.NodeMaterialIndex != INDEX_NONE)
		{
			RawIndicesByMeshUidAndPart
				.FindOrAdd(MaterialInfo.MeshUid)
				.FindOrAdd(MaterialInfo.NodeMaterialIndex)
				.Add(RawIndex);
		}
	}
	auto FindRawMaterialIndex = [
		&MaterialMap,
		&RawIndicesByMeshUidAndPart](
			const FString& MeshUid,
			int32 RawMaterialIndex,
			const FString& ExactSceneNodeUid) -> int32
	{
		const TMap<int32, TArray<int32>>* RawIndicesByPart =
			RawIndicesByMeshUidAndPart.Find(MeshUid);
		const TArray<int32>* CandidateRawIndices = RawIndicesByPart
			? RawIndicesByPart->Find(RawMaterialIndex)
			: nullptr;
		if (!CandidateRawIndices)
		{
			return INDEX_NONE;
		}

		int32 MatchingRawIndex = INDEX_NONE;
		for (const int32 RawIndex : *CandidateRawIndices)
		{
			if (!MaterialMap.NodeMaterials.IsValidIndex(RawIndex))
			{
				continue;
			}
			const FUnityFbxMaterialInfo& Candidate =
				MaterialMap.NodeMaterials[RawIndex];
			if (!ExactSceneNodeUid.IsEmpty() &&
				(Candidate.ImportedNodeUid.IsEmpty() ||
				 !Candidate.ImportedNodeUid.Equals(
					 ExactSceneNodeUid,
					 ESearchCase::CaseSensitive)))
			{
				continue;
			}

			if (MatchingRawIndex != INDEX_NONE)
			{
				// Multiple scene instances or duplicate source rows cannot be
				// selected by name or traversal order.
				return INDEX_NONE;
			}
			MatchingRawIndex = RawIndex;
		}
		return MatchingRawIndex;
	};

	// UE's skeletal factory appends each LOD mesh entry's payload in entry order,
	// and RemapPolygonGroups (InterchangeMeshHelper.cpp) creates one target
	// polygon group per source group, in order. The uFBX payload has one group
	// per material part with faces, in part order (UfbxMesh.cpp). So the k-th
	// polygon group of a LOD is the k-th (entry, part) pair. Group counts prove
	// the sequence; names only confirm it and never decide it.
	auto AddReason = [OutReason](const FString& Reason)
	{
		if (OutReason)
		{
			if (!OutReason->IsEmpty())
			{
				*OutReason += TEXT(" ");
			}
			*OutReason += Reason;
		}
	};
	bool bValidatedMeshLayout = false;
	bool bSectionInventoryComplete = true;
	const int32 StoredLodCount = ImportGraph.ImportedLods.Num();
	TArray<TArray<TPair<FName, int32>>> ValidatedSlotProvenanceByLod;
	ValidatedSlotProvenanceByLod.SetNum(StoredLodCount);
	for (int32 ActualLodIndex = 0;
		 ActualLodIndex < StoredLodCount;
		 ++ActualLodIndex)
	{
		const FUnityImportedSkeletalMeshLodSourceGraph& ImportedLod =
			ImportGraph.ImportedLods[ActualLodIndex];
		const FMeshDescription* ActualMeshDescription =
			SkeletalMesh.GetMeshDescription(ActualLodIndex);
		if (!ActualMeshDescription)
		{
			// Without the stored layout, an unobserved same-named slot in this LOD
			// can conflict with every otherwise resolved LOD. Preserve the complete
			// imported baseline rather than authorizing a partial global mapping.
			AddReason(FString::Printf(TEXT("LOD %d has no stored MeshDescription."), ActualLodIndex));
			return false;
		}
		static const FName ImportedMaterialSlotNameAttribute(
			TEXT("ImportedMaterialSlotName"));
		if (!ActualMeshDescription->PolygonGroupAttributes().HasAttribute(
				ImportedMaterialSlotNameAttribute))
		{
			AddReason(FString::Printf(TEXT("LOD %d MeshDescription has no ImportedMaterialSlotName attribute."), ActualLodIndex));
			return false;
		}
		const auto ActualPolygonGroupNames =
			ActualMeshDescription->PolygonGroupAttributes()
				.GetAttributesRef<FName>(ImportedMaterialSlotNameAttribute);

		struct FExpectedPolygonGroup
		{
			const FUnityFbxMeshMaterialPart* Part = nullptr;
			const FUnityImportedSkeletalMeshSourceEntry* Entry = nullptr;
		};
		TArray<FExpectedPolygonGroup> ExpectedGroups;
		bool bLodSequenceComplete = true;
		for (const FUnityImportedSkeletalMeshSourceEntry& MeshEntry :
			 ImportedLod.MeshEntries)
		{
			if (!MeshEntry.bHasPayload)
			{
				// BuildMeshReferences() skips these entries without appending a
				// payload, so they add no polygon groups.
				continue;
			}
			const FUnityFbxMeshMaterialLayout* Layout =
				MaterialMap.MeshMaterialLayoutsByMeshUid.Find(MeshEntry.MeshUid);
			if (!Layout || Layout->bAmbiguous)
			{
				AddReason(FString::Printf(
					TEXT("LOD %d: FBX mesh %s has %s material part layout."),
					ActualLodIndex,
					*MeshEntry.MeshUid,
					Layout ? TEXT("an ambiguous") : TEXT("no")));
				bLodSequenceComplete = false;
				break;
			}
			for (const FUnityFbxMeshMaterialPart& Part : Layout->PolygonGroups)
			{
				ExpectedGroups.Add({&Part, &MeshEntry});
			}
		}
		TArray<FPolygonGroupID> ActualGroupIds;
		for (const FPolygonGroupID PolygonGroupId :
			 ActualMeshDescription->PolygonGroups().GetElementIDs())
		{
			ActualGroupIds.Add(PolygonGroupId);
		}
		if (bLodSequenceComplete && ActualGroupIds.Num() != ExpectedGroups.Num())
		{
			AddReason(FString::Printf(
				TEXT("LOD %d has %d polygon groups, but its FBX mesh entries have %d material parts with faces."),
				ActualLodIndex,
				ActualGroupIds.Num(),
				ExpectedGroups.Num()));
			bLodSequenceComplete = false;
		}
		if (!bLodSequenceComplete)
		{
			// This LOD's actual names still participate in the SkeletalMesh-wide
			// material table. They must block a same-named mapping from another LOD.
			bSectionInventoryComplete = false;
			continue;
		}

		TArray<TPair<FName, int32>> LodSlotProvenance;
		for (int32 GroupIndex = 0; GroupIndex < ExpectedGroups.Num(); ++GroupIndex)
		{
			const FName ActualName = ActualPolygonGroupNames[ActualGroupIds[GroupIndex]];
			const FExpectedPolygonGroup& Expected = ExpectedGroups[GroupIndex];
			if (OutNameNote && !UnityImportedSlotNameMatchesPart(ActualName, *Expected.Part))
			{
				*OutNameNote += FString::Printf(
					TEXT(" LOD %d group %d is '%s' where the FBX part name is '%s'."),
					ActualLodIndex,
					GroupIndex,
					*ActualName.ToString(),
					*Expected.Part->ImportedMaterialName);
			}
			const int32 RawIndex = FindRawMaterialIndex(
				Expected.Entry->MeshUid,
				Expected.Part->RawMaterialIndex,
				Expected.Entry->SceneNodeUid);
			if (RawIndex == INDEX_NONE)
			{
				AddReason(FString::Printf(
					TEXT("LOD %d group %d: FBX mesh %s part %d has no single raw material row for scene node %s."),
					ActualLodIndex,
					GroupIndex,
					*Expected.Entry->MeshUid,
					Expected.Part->RawMaterialIndex,
					Expected.Entry->SceneNodeUid.IsEmpty() ? TEXT("(none)") : *Expected.Entry->SceneNodeUid));
			}
			LodSlotProvenance.Emplace(ActualName, RawIndex);
		}

		bValidatedMeshLayout = true;
		ValidatedSlotProvenanceByLod[ActualLodIndex] = LodSlotProvenance;
	}
	if (!bValidatedMeshLayout)
	{
		return false;
	}

	// Map slots through what UE actually draws: a render section keeps its
	// polygon-group index as MaterialIndex and draws LODMaterialMap[section]
	// when set, else that index. Section -> group -> FBX part needs no name.
	const TArray<FSkeletalMaterial>& SkeletalMaterials =
		SkeletalMesh.GetMaterials();
	const FSkeletalMeshRenderData* RenderData =
		SkeletalMesh.GetResourceForRendering();
	if (!RenderData || !RenderData->IsLODDataReady() ||
		RenderData->LODRenderData.Num() != StoredLodCount)
	{
		AddReason(TEXT("The render data does not have one LOD per captured LOD."));
		return false;
	}
	TArray<TArray<int32>> RawIndicesBySlot;
	RawIndicesBySlot.SetNum(SkeletalMaterials.Num());
	TSet<int32> UnprovenSlots;
	FExactFbxSkeletalSectionMap CandidateSectionMap;
	CandidateSectionMap.SectionsByLod.SetNum(StoredLodCount);
	bool bSectionMapComplete = bSectionInventoryComplete;
	for (int32 LodIndex = 0; LodIndex < StoredLodCount; ++LodIndex)
	{
		const TArray<FSkelMeshRenderSection>& Sections =
			RenderData->LODRenderData[LodIndex].RenderSections;
		const FSkeletalMeshLODInfo* LodInfo = SkeletalMesh.GetLODInfo(LodIndex);
		const TArray<TPair<FName, int32>>& LodProvenance =
			ValidatedSlotProvenanceByLod[LodIndex];
		for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
		{
			const int32 Group = Sections[SectionIndex].MaterialIndex;
			int32 Slot = Group;
			if (LodInfo && LodInfo->LODMaterialMap.IsValidIndex(SectionIndex) &&
				LodInfo->LODMaterialMap[SectionIndex] != INDEX_NONE)
			{
				Slot = LodInfo->LODMaterialMap[SectionIndex];
			}
			if (!SkeletalMaterials.IsValidIndex(Slot))
			{
				AddReason(FString::Printf(
					TEXT("LOD %d section %d draws slot %d, which does not exist."),
					LodIndex,
					SectionIndex,
					Slot));
				bSectionMapComplete = false;
				continue;
			}
			const int32 RawIndex = LodProvenance.IsValidIndex(Group)
				? LodProvenance[Group].Value
				: INDEX_NONE;
			if (RawIndex == INDEX_NONE || !MaterialMap.NodeMaterials.IsValidIndex(RawIndex))
			{
				// One slot is drawn by every LOD that uses it, so a single
				// unproven occurrence makes the whole slot unproven.
				UnprovenSlots.Add(Slot);
				bSectionMapComplete = false;
				continue;
			}
			RawIndicesBySlot[Slot].AddUnique(RawIndex);
			CandidateSectionMap.SectionsByLod[LodIndex].Add({Slot, RawIndex});
		}
	}
	for (int32 SlotIndex = 0; SlotIndex < SkeletalMaterials.Num(); ++SlotIndex)
	{
		if (UnprovenSlots.Contains(SlotIndex))
		{
			AddReason(FString::Printf(
				TEXT("Slot %d ('%s') is drawn by a section of an unproven LOD or group."),
				SlotIndex,
				*SkeletalMaterials[SlotIndex].MaterialSlotName.ToString()));
			continue;
		}
		if (RawIndicesBySlot[SlotIndex].IsEmpty())
		{
			AddReason(FString::Printf(
				TEXT("Slot %d ('%s') is drawn by no section."),
				SlotIndex,
				*SkeletalMaterials[SlotIndex].MaterialSlotName.ToString()));
			continue;
		}
		OutIndices[SlotIndex] = MoveTemp(RawIndicesBySlot[SlotIndex]);
	}
	if (OutSectionMap && bSectionMapComplete)
	{
		CandidateSectionMap.bComplete = true;
		*OutSectionMap = MoveTemp(CandidateSectionMap);
	}
	return true;
}

bool BuildExactFbxNodeMaterialIndicesFromReliableOrder(
	USkeletalMesh& SkeletalMesh,
	const FUnityFbxMaterialMap& MaterialMap,
	const TArray<int32>& OrderedEntryIndices,
	TArray<TArray<int32>>& OutIndices)
{
	OutIndices.Reset();
	const TArray<FSkeletalMaterial>& SkeletalMaterials =
		SkeletalMesh.GetMaterials();
	const int32 SlotCount = SkeletalMaterials.Num();
	if (SlotCount <= 0 ||
		OrderedEntryIndices.Num() != SlotCount)
	{
		return false;
	}
	for (const int32 OrderedEntryIndex : OrderedEntryIndices)
	{
		if (!MaterialMap.NodeMaterialsInSkeletalImportOrder.IsValidIndex(
				OrderedEntryIndex) ||
			!MaterialMap.NodeMaterialIndicesInSkeletalImportOrder.IsValidIndex(
				OrderedEntryIndex) ||
			!MaterialMap.NodeMaterials.IsValidIndex(
				MaterialMap.NodeMaterialIndicesInSkeletalImportOrder[
					OrderedEntryIndex]))
		{
			return false;
		}
	}

	auto ImportedSlotSequenceMatches = [
		&MaterialMap,
		&SkeletalMaterials,
		&OrderedEntryIndices](bool bKeepNamespace)
	{
		TSet<FName> ExistingSlotNames;
		for (int32 SlotIndex = 0;
			 SlotIndex < SkeletalMaterials.Num();
			 ++SlotIndex)
		{
			const FUnityFbxMaterialInfo& MaterialInfo =
				MaterialMap.NodeMaterialsInSkeletalImportOrder[
					OrderedEntryIndices[SlotIndex]];
			const FString& ImportedMaterialName = bKeepNamespace
				? MaterialInfo.ImportedMaterialNameWithNamespace
				: MaterialInfo.ImportedMaterialName;
			if (ImportedMaterialName.IsEmpty())
			{
				return false;
			}

			const FName SourceSlotName(*ImportedMaterialName);
			FName FinalSlotName = SourceSlotName;
			if (ExistingSlotNames.Contains(SourceSlotName))
			{
				FinalSlotName = FName(*(
					SourceSlotName.ToString() +
					TEXT("_Section") +
					FString::FromInt(SlotIndex)));
			}
			ExistingSlotNames.Add(FinalSlotName);

#if WITH_EDITORONLY_DATA
			if (SkeletalMaterials[SlotIndex].ImportedMaterialSlotName !=
					FinalSlotName)
			{
				return false;
			}
#else
			return false;
#endif
		}
		return true;
	};

	// The importer scopes namespace retention off, but accepting either exact
	// sequence keeps the proof valid if that policy changes. No name is used to
	// choose an owner; the whole ordered sequence must match before any row is used.
	if (!ImportedSlotSequenceMatches(false) &&
		!ImportedSlotSequenceMatches(true))
	{
		return false;
	}

	OutIndices.SetNum(SlotCount);
	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		OutIndices[SlotIndex].Add(
			MaterialMap.NodeMaterialIndicesInSkeletalImportOrder[
				OrderedEntryIndices[SlotIndex]]);
	}
	return true;
}

bool BuildExactSkeletalImportOrderEntryIndices(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh& SkeletalMesh,
	const FUnityFbxMaterialMap& MaterialMap,
	TArray<int32>& OutOrderedEntryIndices)
{
	OutOrderedEntryIndices.Reset();
	if (MaterialMap.NodeMaterialsInSkeletalImportOrder.IsEmpty() ||
		MaterialMap.NodeMaterialsInSkeletalImportOrder.Num() !=
			MaterialMap.NodeMaterialIndicesInSkeletalImportOrder.Num())
	{
		return false;
	}

	TArray<USkeletalMesh*> Candidates;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair :
			 Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (USkeletalMesh* Candidate : Pair.Value)
		{
			if (Candidate)
			{
				Candidates.AddUnique(Candidate);
			}
		}
	}
	if (!Candidates.Contains(&SkeletalMesh))
	{
		return false;
	}

	TMap<FString, FString> FirstSourceInstanceByMeshUid;
	TSet<FString> MeshUidsWithMultipleSourceInstances;
	TSet<FString> MeshUidsWithUnresolvedSourceInstances;
	for (const FUnityFbxMaterialInfo& MaterialInfo :
		 MaterialMap.NodeMaterialsInSkeletalImportOrder)
	{
		if (MaterialInfo.MeshUid.IsEmpty())
		{
			continue;
		}
		if (MaterialInfo.RendererFileId == 0 &&
			MaterialInfo.ImportedNodeUid.IsEmpty())
		{
			MeshUidsWithUnresolvedSourceInstances.Add(MaterialInfo.MeshUid);
			continue;
		}
		FString SourceInstance;
		if (MaterialInfo.RendererFileId != 0)
		{
			SourceInstance = FString::Printf(
				TEXT("file:%lld"),
				MaterialInfo.RendererFileId);
		}
		else if (!MaterialInfo.ImportedNodeUid.IsEmpty())
		{
			SourceInstance = TEXT("uid:") + MaterialInfo.ImportedNodeUid;
		}
		if (const FString* FirstSourceInstance =
			FirstSourceInstanceByMeshUid.Find(MaterialInfo.MeshUid))
		{
			if (!FirstSourceInstance->Equals(
					SourceInstance,
					ESearchCase::CaseSensitive))
			{
				MeshUidsWithMultipleSourceInstances.Add(MaterialInfo.MeshUid);
			}
		}
		else
		{
			FirstSourceInstanceByMeshUid.Add(
				MaterialInfo.MeshUid,
				SourceInstance);
		}
	}

	if (Candidates.Num() == 1 &&
		MeshUidsWithMultipleSourceInstances.IsEmpty())
	{
		if (!MaterialMap.bHasReliableSkeletalImportOrder)
		{
			return false;
		}
		for (int32 OrderedEntryIndex = 0;
			 OrderedEntryIndex <
				 MaterialMap.NodeMaterialsInSkeletalImportOrder.Num();
			 ++OrderedEntryIndex)
		{
			OutOrderedEntryIndices.Add(OrderedEntryIndex);
		}
		return true;
	}
	if (Candidates.Num() == 1 &&
		!MaterialMap.bHasReliableSkeletalImportOrder)
	{
		return false;
	}

	struct FCandidateIdentity
	{
		USkeletalMesh* SkeletalMesh = nullptr;
		const FUnitySkeletalMeshFbxSourceIdentity* Identity = nullptr;
	};
	TArray<FCandidateIdentity> CandidateIdentities;
	CandidateIdentities.Reserve(Candidates.Num());
	for (USkeletalMesh* Candidate : Candidates)
	{
		const FUnitySkeletalMeshFbxSourceIdentity* Identity =
			FindCapturedFbxSourceIdentity(Context, MeshGuid, Candidate);
		if (!Identity || !Identity->bMeshUidInventoryComplete ||
			Identity->MeshUids.IsEmpty())
		{
			return false;
		}
		CandidateIdentities.Add({Candidate, Identity});
	}
	TMap<FString, TArray<int32>> CandidateIndicesByMeshUid;
	for (int32 CandidateIndex = 0;
		 CandidateIndex < CandidateIdentities.Num();
		 ++CandidateIndex)
	{
		for (const FString& MeshUid :
			 CandidateIdentities[CandidateIndex].Identity->MeshUids)
		{
			CandidateIndicesByMeshUid.FindOrAdd(MeshUid).Add(CandidateIndex);
		}
	}

	// The raw section stream spans every SkeletalMesh product from this FBX. A
	// translated mesh UID normally selects one product. If the same geometry is
	// placed more than once, only the exact mesh UID + scene-node UID pair may
	// select the product; labels and traversal order are never ownership signals.
	for (int32 OrderedEntryIndex = 0;
		 OrderedEntryIndex <
			 MaterialMap.NodeMaterialsInSkeletalImportOrder.Num();
		 ++OrderedEntryIndex)
	{
		const FUnityFbxMaterialInfo& MaterialInfo =
			MaterialMap.NodeMaterialsInSkeletalImportOrder[OrderedEntryIndex];
		if (MaterialInfo.MeshUid.IsEmpty())
		{
			OutOrderedEntryIndices.Reset();
			return false;
		}

		const TArray<int32>* MeshUidOwners =
			CandidateIndicesByMeshUid.Find(MaterialInfo.MeshUid);
		if (!MeshUidOwners || MeshUidOwners->IsEmpty())
		{
			// Every candidate exposed a complete UID inventory, so this source
			// instance was not retained in any generated product.
			continue;
		}

		const bool bRequiresSceneInstance = MeshUidOwners->Num() > 1 ||
			MeshUidsWithMultipleSourceInstances.Contains(MaterialInfo.MeshUid);
		if (bRequiresSceneInstance &&
			MeshUidsWithUnresolvedSourceInstances.Contains(MaterialInfo.MeshUid))
		{
			OutOrderedEntryIndices.Reset();
			return false;
		}

		int32 OwnerIndex = !bRequiresSceneInstance
			? (*MeshUidOwners)[0]
			: INDEX_NONE;
		if (bRequiresSceneInstance)
		{
			for (const int32 CandidateIndex : *MeshUidOwners)
			{
				const FCandidateIdentity& Candidate =
					CandidateIdentities[CandidateIndex];
				if (!Candidate.Identity->bSceneNodeUidInventoryComplete ||
					MaterialInfo.ImportedNodeUid.IsEmpty())
				{
					OutOrderedEntryIndices.Reset();
					return false;
				}

				const FString* CandidateMeshUid =
					Candidate.Identity->MeshUidBySceneNodeUid.Find(
						MaterialInfo.ImportedNodeUid);
				if (!CandidateMeshUid || !CandidateMeshUid->Equals(
						MaterialInfo.MeshUid,
						ESearchCase::CaseSensitive))
				{
					continue;
				}
				if (OwnerIndex != INDEX_NONE)
				{
					OutOrderedEntryIndices.Reset();
					return false;
				}
				OwnerIndex = CandidateIndex;
			}
		}
		if (!CandidateIdentities.IsValidIndex(OwnerIndex))
		{
			// The complete path inventories prove that this source scene instance
			// was omitted from every generated product.
			continue;
		}
		if (CandidateIdentities[OwnerIndex].SkeletalMesh == &SkeletalMesh)
		{
			OutOrderedEntryIndices.Add(OrderedEntryIndex);
		}
	}
	return !OutOrderedEntryIndices.IsEmpty();
}

bool BuildExactFbxNodeMaterialIndicesForSkeletalMesh(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh& SkeletalMesh,
	const FUnityFbxMaterialMap& MaterialMap,
	TArray<TArray<int32>>& OutIndices,
	FExactFbxSkeletalSectionMap* OutSectionMap)
{
	// Imported names cease to identify all owners after a shared slot is split.
	// Retain the pre-mutation section proof instead of guessing from new names.
	if (const auto* RawLods = Context.NormalizedFbxRawMaterialBySection.Find(&SkeletalMesh))
	{
		const auto* Indices = Context.ExactFbxNodeMaterialIndicesBySkeletalMesh.Find(&SkeletalMesh);
		const auto* Data = SkeletalMesh.GetResourceForRendering();
		if (!Indices || Indices->Num() != SkeletalMesh.GetMaterials().Num() || !Data ||
			Data->LODRenderData.Num() != RawLods->Num()) { return false; }
		FExactFbxSkeletalSectionMap Resolved;
		Resolved.SectionsByLod.SetNum(RawLods->Num());
		for (int32 Lod = 0; Lod < RawLods->Num(); ++Lod)
		{
			const auto* Info = SkeletalMesh.GetLODInfo(Lod);
			const auto& Sections = Data->LODRenderData[Lod].RenderSections;
			if (!Info || Sections.Num() != (*RawLods)[Lod].Num()) { return false; }
			for (int32 Section = 0; Section < Sections.Num(); ++Section)
			{
				int32 Slot = Sections[Section].MaterialIndex;
				if (Info->LODMaterialMap.IsValidIndex(Section) && Info->LODMaterialMap[Section] != INDEX_NONE)
				{ Slot = Info->LODMaterialMap[Section]; }
				const int32 Raw = (*RawLods)[Lod][Section];
				if (!Indices->IsValidIndex(Slot) || !(*Indices)[Slot].Contains(Raw)) { return false; }
				Resolved.SectionsByLod[Lod].Add({Slot, Raw});
			}
		}
		Resolved.bComplete = true;
		OutIndices = *Indices;
		if (OutSectionMap) { *OutSectionMap = MoveTemp(Resolved); }
		return true;
	}
	const FUnityImportedSkeletalMeshSourceGraph* ImportGraph =
		Context.ImportedSkeletalMeshSourceGraphsBySkeletalMesh.Find(
			&SkeletalMesh);
	const bool bCapturedForSource = ImportGraph &&
		ImportGraph->bGraphResolved &&
		ImportGraph->SourceGuid.Equals(MeshGuid, ESearchCase::IgnoreCase);
	TArray<TArray<int32>> CapturedGraphIndices;
	FString CaptureReason = bCapturedForSource
		? FString()
		: FString(TEXT("No Interchange source graph was captured for this mesh."));
	FString NameNote;
	const bool bHasCapturedGraphMapping = bCapturedForSource &&
		BuildExactFbxNodeMaterialIndicesFromCapturedImportGraph(
			SkeletalMesh,
			*ImportGraph,
			MaterialMap,
			CapturedGraphIndices,
			OutSectionMap,
			&CaptureReason,
			&NameNote);
	if (!NameNote.IsEmpty())
	{
		Context.SkeletalSlotProvenanceNameNotes.Add(&SkeletalMesh, NameNote.TrimStart());
	}
	const bool bCapturedGraphMappingComplete = bHasCapturedGraphMapping &&
		CapturedGraphIndices.Num() == SkeletalMesh.GetMaterials().Num() &&
		CapturedGraphIndices.FindByPredicate([](const TArray<int32>& SlotIndices)
		{
			return SlotIndices.IsEmpty();
		}) == nullptr;
	if (bCapturedGraphMappingComplete)
	{
		Context.SkeletalSlotProvenanceIssues.Remove(&SkeletalMesh);
		OutIndices = MoveTemp(CapturedGraphIndices);
		return true;
	}
	Context.SkeletalSlotProvenanceIssues.Add(&SkeletalMesh, CaptureReason);

	TArray<TArray<int32>> OrderedIndices;
	TArray<int32> OrderedEntryIndices;
	if (BuildExactSkeletalImportOrderEntryIndices(
			Context,
			MeshGuid,
			SkeletalMesh,
			MaterialMap,
			OrderedEntryIndices) &&
		BuildExactFbxNodeMaterialIndicesFromReliableOrder(
			SkeletalMesh,
			MaterialMap,
			OrderedEntryIndices,
			OrderedIndices))
	{
		// The ordered-stream fallback proves only the global slot sequence. It
		// cannot authorize per-render-section LODMaterialMap edits. Do not combine
		// its slot rows with a section map produced by a different proof path.
		if (OutSectionMap)
		{
			*OutSectionMap = FExactFbxSkeletalSectionMap();
		}
		OutIndices = MoveTemp(OrderedIndices);
		return true;
	}

	OutIndices = MoveTemp(CapturedGraphIndices);
	return bHasCapturedGraphMapping;
}

bool GetExactRendererLocalMaterialIdentity(
	const FUnityFbxMaterialInfo& MaterialInfo,
	FString& OutKey,
	FString& OutNameSuffix)
{
	OutKey.Reset();
	OutNameSuffix.Reset();
	if (MaterialInfo.RendererFileId == 0)
	{
		return false;
	}

	const bool bHasUnityMaterialIndex =
		MaterialInfo.UnityMaterialIndex != INDEX_NONE;
	const int32 LocalMaterialIndex = bHasUnityMaterialIndex
		? MaterialInfo.UnityMaterialIndex
		: MaterialInfo.NodeMaterialIndex;
	if (LocalMaterialIndex < 0)
	{
		return false;
	}

	const TCHAR* IndexKind = bHasUnityMaterialIndex ? TEXT("U") : TEXT("R");
	OutKey = FString::Printf(
		TEXT("%lld|%s|%d"),
		MaterialInfo.RendererFileId,
		IndexKind,
		LocalMaterialIndex);
	OutNameSuffix = FString::Printf(
		TEXT("R%lld_%s%d"),
		MaterialInfo.RendererFileId,
		IndexKind,
		LocalMaterialIndex);
	return true;
}

bool NormalizeExactRendererLocalSkeletalSlots(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh& SkeletalMesh,
	const FUnityFbxMaterialMap& MaterialMap,
	const FExactFbxSkeletalSectionMap& SectionMap,
	const TSet<int32>& RequiredSlotIndices,
	TArray<TArray<int32>>& InOutIndices)
{
#if !WITH_EDITORONLY_DATA
	return false;
#else
	const TArray<FSkeletalMaterial>& CurrentMaterials =
		SkeletalMesh.GetMaterials();
	const int32 OriginalMaterialCount = CurrentMaterials.Num();
	const FSkeletalMeshRenderData* RenderData =
		SkeletalMesh.GetResourceForRendering();
	if (!SectionMap.bComplete || OriginalMaterialCount <= 0 ||
		InOutIndices.Num() != OriginalMaterialCount || !RenderData ||
		!RenderData->IsLODDataReady() ||
		SectionMap.SectionsByLod.Num() != RenderData->LODRenderData.Num())
	{
		return false;
	}

	struct FSectionBinding
	{
		int32 LodIndex = INDEX_NONE;
		int32 SectionIndex = INDEX_NONE;
		int32 OriginalSlotIndex = INDEX_NONE;
		FString OwnerKey;
	};
	struct FSlotPlan
	{
		int32 OriginalSlotIndex = INDEX_NONE;
		FString OwnerKey;
		FName GeneratedName = NAME_None;
		int32 NewSlotIndex = INDEX_NONE;
		TArray<int32> RawIndices;
	};

	TMap<int32, TSet<FString>> AllOwnerKeysBySlot;
	TMap<int32, TSet<FString>> VisibleOwnerKeysBySlot;
	TMap<int32, FString> OwnerKeyByRawIndex;
	TMap<FString, FString> OwnerNameSuffixByKey;
	TSet<int32> InvalidOwnerSlots;
	for (int32 SlotIndex = 0; SlotIndex < InOutIndices.Num(); ++SlotIndex)
	{
		for (const int32 RawIndex : InOutIndices[SlotIndex])
		{
			if (!MaterialMap.NodeMaterials.IsValidIndex(RawIndex))
			{
				InvalidOwnerSlots.Add(SlotIndex);
				continue;
			}
			FString OwnerKey;
			FString OwnerNameSuffix;
			if (!GetExactRendererLocalMaterialIdentity(
					MaterialMap.NodeMaterials[RawIndex],
					OwnerKey,
					OwnerNameSuffix))
			{
				InvalidOwnerSlots.Add(SlotIndex);
				continue;
			}
			AllOwnerKeysBySlot.FindOrAdd(SlotIndex).Add(OwnerKey);
			OwnerKeyByRawIndex.Add(RawIndex, OwnerKey);
			OwnerNameSuffixByKey.FindOrAdd(OwnerKey) = OwnerNameSuffix;
		}
	}

	TArray<FSectionBinding> SectionBindings;
	for (int32 LodIndex = 0;
		 LodIndex < SectionMap.SectionsByLod.Num();
		 ++LodIndex)
	{
		const TArray<FExactFbxSkeletalSectionOccurrence>& Occurrences =
			SectionMap.SectionsByLod[LodIndex];
		const FSkeletalMeshLODRenderData& LodRenderData =
			RenderData->LODRenderData[LodIndex];
		const FSkeletalMeshLODInfo* LodInfo = SkeletalMesh.GetLODInfo(LodIndex);
		if (!LodInfo || Occurrences.Num() != LodRenderData.RenderSections.Num())
		{
			return false;
		}

		for (int32 SectionIndex = 0;
			 SectionIndex < Occurrences.Num();
			 ++SectionIndex)
		{
			const FExactFbxSkeletalSectionOccurrence& Occurrence =
				Occurrences[SectionIndex];
			int32 CurrentEffectiveSlotIndex =
				LodRenderData.RenderSections[SectionIndex].MaterialIndex;
			if (LodInfo->LODMaterialMap.IsValidIndex(SectionIndex) &&
				LodInfo->LODMaterialMap[SectionIndex] != INDEX_NONE)
			{
				CurrentEffectiveSlotIndex =
					LodInfo->LODMaterialMap[SectionIndex];
			}
			if (CurrentEffectiveSlotIndex !=
					Occurrence.EffectiveMaterialSlotIndex ||
				!CurrentMaterials.IsValidIndex(CurrentEffectiveSlotIndex) ||
				!MaterialMap.NodeMaterials.IsValidIndex(
					Occurrence.RawMaterialIndex) ||
				!InOutIndices[CurrentEffectiveSlotIndex].Contains(
					Occurrence.RawMaterialIndex))
			{
				return false;
			}

			const FString* OwnerKey =
				OwnerKeyByRawIndex.Find(Occurrence.RawMaterialIndex);
			if (!OwnerKey)
			{
				InvalidOwnerSlots.Add(CurrentEffectiveSlotIndex);
				continue;
			}
			VisibleOwnerKeysBySlot
				.FindOrAdd(CurrentEffectiveSlotIndex)
				.Add(*OwnerKey);
			FSectionBinding& Binding = SectionBindings.AddDefaulted_GetRef();
			Binding.LodIndex = LodIndex;
			Binding.SectionIndex = SectionIndex;
			Binding.OriginalSlotIndex = CurrentEffectiveSlotIndex;
			Binding.OwnerKey = *OwnerKey;
		}
	}

	TSet<FName> ReservedSlotNames;
	for (const FSkeletalMaterial& Material : CurrentMaterials)
	{
		if (!Material.MaterialSlotName.IsNone())
		{
			ReservedSlotNames.Add(Material.MaterialSlotName);
		}
		if (!Material.ImportedMaterialSlotName.IsNone())
		{
			ReservedSlotNames.Add(Material.ImportedMaterialSlotName);
		}
	}

	TArray<int32> CandidateSlotIndices;
	AllOwnerKeysBySlot.GetKeys(CandidateSlotIndices);
	CandidateSlotIndices.Sort();
	TArray<FSlotPlan> Plans;
	for (const int32 OriginalSlotIndex : CandidateSlotIndices)
	{
		const TSet<FString>* AllOwnerKeys =
			AllOwnerKeysBySlot.Find(OriginalSlotIndex);
		const TSet<FString>* VisibleOwnerKeys =
			VisibleOwnerKeysBySlot.Find(OriginalSlotIndex);
		if (!RequiredSlotIndices.Contains(OriginalSlotIndex) ||
			!AllOwnerKeys || AllOwnerKeys->Num() <= 1 || !VisibleOwnerKeys ||
			VisibleOwnerKeys->IsEmpty() ||
			InvalidOwnerSlots.Contains(OriginalSlotIndex) ||
			!CurrentMaterials.IsValidIndex(OriginalSlotIndex))
		{
			continue;
		}

		const FName OriginalImportedName =
			CurrentMaterials[OriginalSlotIndex].ImportedMaterialSlotName;
		if (OriginalImportedName.IsNone())
		{
			continue;
		}
		TArray<FString> SortedVisibleOwnerKeys = AllOwnerKeys->Array();
		SortedVisibleOwnerKeys.Sort([&](const FString& A, const FString& B)
		{
			int32 FirstA = MAX_int32, FirstB = MAX_int32;
			for (const int32 Raw : InOutIndices[OriginalSlotIndex])
			{
				if (OwnerKeyByRawIndex.FindRef(Raw) == A) { FirstA = FMath::Min(FirstA, Raw); }
				if (OwnerKeyByRawIndex.FindRef(Raw) == B) { FirstB = FMath::Min(FirstB, Raw); }
			}
			return FirstA < FirstB;
		});
		for (const FString& OwnerKey : SortedVisibleOwnerKeys)
		{
			const FString* OwnerNameSuffix =
				OwnerNameSuffixByKey.Find(OwnerKey);
			if (!OwnerNameSuffix)
			{
				return false;
			}
			const FName GeneratedName(*FString::Printf(
				TEXT("%s__lilUnity_%s_S%d"),
				*OriginalImportedName.ToString(),
				**OwnerNameSuffix,
				OriginalSlotIndex));
			if (GeneratedName.IsNone() ||
				ReservedSlotNames.Contains(GeneratedName))
			{
				return false;
			}
			ReservedSlotNames.Add(GeneratedName);

			FSlotPlan& Plan = Plans.AddDefaulted_GetRef();
			Plan.OriginalSlotIndex = OriginalSlotIndex;
			Plan.OwnerKey = OwnerKey;
			Plan.GeneratedName = GeneratedName;
		}
	}
	if (Plans.IsEmpty())
	{
		return false;
	}

	TArray<FSkeletalMaterial> UpdatedMaterials = CurrentMaterials;
	TArray<TArray<int32>> UpdatedIndices = InOutIndices;
	TMap<int32, TMap<FString, int32>> NewSlotByOriginalAndOwner;
	for (FSlotPlan& Plan : Plans)
	{
		for (const int32 RawIndex : InOutIndices[Plan.OriginalSlotIndex])
		{
			const FString* OwnerKey = OwnerKeyByRawIndex.Find(RawIndex);
			if (OwnerKey && OwnerKey->Equals(
					Plan.OwnerKey,
					ESearchCase::CaseSensitive))
			{
				Plan.RawIndices.AddUnique(RawIndex);
			}
		}
		if (Plan.RawIndices.IsEmpty())
		{
			return false;
		}

		// The first source owner reuses the existing slot. Appending every owner
		// used to leave an unused extra original slot in the mesh asset.
		const bool bReuseOriginal = !NewSlotByOriginalAndOwner.Contains(Plan.OriginalSlotIndex);
		Plan.NewSlotIndex = bReuseOriginal ? Plan.OriginalSlotIndex : UpdatedMaterials.Num();
		if (bReuseOriginal)
		{
			UpdatedIndices[Plan.NewSlotIndex] = Plan.RawIndices;
		}
		else
		{
			FSkeletalMaterial NewMaterial = CurrentMaterials[Plan.OriginalSlotIndex];
			NewMaterial.MaterialSlotName = Plan.GeneratedName;
			NewMaterial.ImportedMaterialSlotName = Plan.GeneratedName;
			UpdatedMaterials.Add(MoveTemp(NewMaterial));
			UpdatedIndices.Add(Plan.RawIndices);
		}
		NewSlotByOriginalAndOwner
			.FindOrAdd(Plan.OriginalSlotIndex)
			.Add(Plan.OwnerKey, Plan.NewSlotIndex);
	}

	TArray<TArray<int32>> UpdatedLodMaterialMaps;
	TArray<FSkeletalMeshLODInfo*> ValidatedLodInfos;
	UpdatedLodMaterialMaps.SetNum(SectionMap.SectionsByLod.Num());
	ValidatedLodInfos.SetNum(SectionMap.SectionsByLod.Num());
	for (int32 LodIndex = 0;
		 LodIndex < UpdatedLodMaterialMaps.Num();
		 ++LodIndex)
	{
		FSkeletalMeshLODInfo* LodInfo = SkeletalMesh.GetLODInfo(LodIndex);
		if (!LodInfo)
		{
			return false;
		}
		ValidatedLodInfos[LodIndex] = LodInfo;
		UpdatedLodMaterialMaps[LodIndex] = LodInfo->LODMaterialMap;
	}

	int32 RemappedSectionCount = 0;
	for (const FSectionBinding& Binding : SectionBindings)
	{
		const TMap<FString, int32>* SlotsByOwner =
			NewSlotByOriginalAndOwner.Find(Binding.OriginalSlotIndex);
		const int32* NewSlotIndex = SlotsByOwner
			? SlotsByOwner->Find(Binding.OwnerKey)
			: nullptr;
		if (!NewSlotIndex)
		{
			continue;
		}
		TArray<int32>& LodMaterialMap =
			UpdatedLodMaterialMaps[Binding.LodIndex];
		while (LodMaterialMap.Num() <= Binding.SectionIndex)
		{
			LodMaterialMap.Add(INDEX_NONE);
		}
		LodMaterialMap[Binding.SectionIndex] = *NewSlotIndex;
		++RemappedSectionCount;
	}
	if (RemappedSectionCount == 0)
	{
		return false;
	}

	// Resolve the established source-material baseline before changing slot names,
	// then mirror it onto the neutral duplicates. The duplicates are an indexing
	// device, not a material change.
	TArray<UMaterialInterface*> UpdatedCanonicalMaterials =
		::ResolveCanonicalSkeletalMeshAssetMaterials(Context, &SkeletalMesh);
	UpdatedCanonicalMaterials.SetNum(OriginalMaterialCount);
	TArray<UMaterialInterface*> UpdatedAssignedMaterials;
	const TArray<UMaterialInterface*>* ExistingAssignedMaterials =
		Context.AssignedSkeletalMeshAssetMaterials.Find(&SkeletalMesh);
	const bool bHadAssignedMaterials = ExistingAssignedMaterials != nullptr;
	if (bHadAssignedMaterials)
	{
		UpdatedAssignedMaterials = *ExistingAssignedMaterials;
		UpdatedAssignedMaterials.SetNum(OriginalMaterialCount);
	}
	// A split slot draws one Renderer-local submesh. Resolve its default from its
	// own rows; the shared slot's value applies only when those rows resolve
	// nothing.
	const TArray<UMaterialInterface*> SharedCanonicalMaterials =
		UpdatedCanonicalMaterials;
	for (const FSlotPlan& Plan : Plans)
	{
		UMaterialInterface* PlanMaterial = ResolveDefaultMaterialForRawRows(
			Context,
			MeshGuid,
			MaterialMap,
			Plan.RawIndices).Material;
		if (!PlanMaterial &&
			SharedCanonicalMaterials.IsValidIndex(Plan.OriginalSlotIndex))
		{
			PlanMaterial = SharedCanonicalMaterials[Plan.OriginalSlotIndex];
		}
		if (Plan.NewSlotIndex < OriginalMaterialCount)
		{
			UpdatedCanonicalMaterials[Plan.NewSlotIndex] = PlanMaterial;
			continue;
		}
		UpdatedCanonicalMaterials.Add(PlanMaterial);
		if (bHadAssignedMaterials)
		{
			UpdatedAssignedMaterials.Add(
				UpdatedAssignedMaterials.IsValidIndex(Plan.OriginalSlotIndex)
					? UpdatedAssignedMaterials[Plan.OriginalSlotIndex]
					: nullptr);
		}
	}

	// Raw rows are emitted in source node/material order. Rebuild the global
	// table in that order, including owners that UE merged across different LODs.
	TArray<int32> OrderedSlots;
	for (int32 Old = 0; Old < OriginalMaterialCount; ++Old)
	{
		OrderedSlots.Add(Old);
		for (const auto& Plan : Plans)
		{
			if (Plan.OriginalSlotIndex == Old && Plan.NewSlotIndex != Old) { OrderedSlots.Add(Plan.NewSlotIndex); }
		}
	}
	OrderedSlots.StableSort([&UpdatedIndices](int32 A, int32 B)
	{
		int32 FirstA = MAX_int32, FirstB = MAX_int32;
		for (int32 Raw : UpdatedIndices[A]) { FirstA = FMath::Min(FirstA, Raw); }
		for (int32 Raw : UpdatedIndices[B]) { FirstB = FMath::Min(FirstB, Raw); }
		return FirstA < FirstB;
	});
	TArray<int32> FinalSlotByOldSlot;
	FinalSlotByOldSlot.SetNum(OrderedSlots.Num());
	for (int32 Final = 0; Final < OrderedSlots.Num(); ++Final) { FinalSlotByOldSlot[OrderedSlots[Final]] = Final; }
	auto Reorder = [&OrderedSlots](auto& Values)
	{
		auto Previous = Values;
		for (int32 Final = 0; Final < OrderedSlots.Num(); ++Final) { Values[Final] = MoveTemp(Previous[OrderedSlots[Final]]); }
	};
	Reorder(UpdatedMaterials);
	Reorder(UpdatedIndices);
	Reorder(UpdatedCanonicalMaterials);
	if (bHadAssignedMaterials) { Reorder(UpdatedAssignedMaterials); }
	for (int32 Lod = 0; Lod < UpdatedLodMaterialMaps.Num(); ++Lod)
	{
		auto& Map = UpdatedLodMaterialMaps[Lod];
		const auto& Sections = RenderData->LODRenderData[Lod].RenderSections;
		while (Map.Num() < Sections.Num()) { Map.Add(INDEX_NONE); }
		for (int32 Section = 0; Section < Sections.Num(); ++Section)
		{
			Map[Section] = FinalSlotByOldSlot[Map[Section] == INDEX_NONE ? Sections[Section].MaterialIndex : Map[Section]];
		}
	}
	SkeletalMesh.Modify();
	SkeletalMesh.SetMaterials(UpdatedMaterials);
	for (int32 LodIndex = 0;
		 LodIndex < UpdatedLodMaterialMaps.Num();
		 ++LodIndex)
	{
		ValidatedLodInfos[LodIndex]->LODMaterialMap =
			MoveTemp(UpdatedLodMaterialMaps[LodIndex]);
	}
	auto& RawLods = Context.NormalizedFbxRawMaterialBySection.FindOrAdd(&SkeletalMesh);
	for (const auto& Lod : SectionMap.SectionsByLod)
	{
		auto& Raw = RawLods.AddDefaulted_GetRef();
		for (const auto& Section : Lod) { Raw.Add(Section.RawMaterialIndex); }
	}
	SkeletalMesh.MarkPackageDirty();
	InOutIndices = MoveTemp(UpdatedIndices);
	TArray<int32>& OriginalSlotBySlot =
		Context.ExactFbxOriginalSlotBySkeletalSlot.FindOrAdd(&SkeletalMesh);
	OriginalSlotBySlot.SetNum(UpdatedMaterials.Num());
	for (int32 SlotIndex = 0;
		 SlotIndex < OriginalMaterialCount;
		 ++SlotIndex)
	{
		OriginalSlotBySlot[FinalSlotByOldSlot[SlotIndex]] = FinalSlotByOldSlot[SlotIndex];
	}
	for (const FSlotPlan& Plan : Plans)
	{
		OriginalSlotBySlot[FinalSlotByOldSlot[Plan.NewSlotIndex]] = FinalSlotByOldSlot[Plan.OriginalSlotIndex];
	}
	Context.CanonicalSkeletalMeshAssetMaterials.Add(
		&SkeletalMesh,
		MoveTemp(UpdatedCanonicalMaterials));
	if (bHadAssignedMaterials)
	{
		Context.AssignedSkeletalMeshAssetMaterials.Add(
			&SkeletalMesh,
			MoveTemp(UpdatedAssignedMaterials));
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("FbxSkeletalRendererLocalSlotsNormalized"),
		FString::Printf(
			TEXT("SkeletalMesh %s mapped %d exact render sections to %d neutral renderer-local material slots without rebuilding mesh geometry."),
			*SkeletalMesh.GetName(),
			RemappedSectionCount,
			Plans.Num()),
		MeshGuid,
		MaterialMap.SourcePath,
		&SkeletalMesh);
	return true;
#endif
}

FExactFbxSkeletalSlotProvenance FindExactFbxMaterialProvenanceForSkeletalIndex(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh* SkeletalMesh,
	int32 SlotIndex,
	bool bReportIncompleteProvenance)
{
	if (!SkeletalMesh || SlotIndex < 0)
	{
		return {};
	}
	const FUnityFbxMaterialMap* MaterialMap =
		FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
	if (!MaterialMap)
	{
		return {};
	}

	if (!Context.AttemptedExactFbxNodeMaterialMappings.Contains(SkeletalMesh))
	{
		Context.AttemptedExactFbxNodeMaterialMappings.Add(SkeletalMesh);
		TArray<TArray<int32>>& ExactIndices =
			Context.ExactFbxNodeMaterialIndicesBySkeletalMesh.FindOrAdd(
				SkeletalMesh);
		const bool bHasImportGraph =
			BuildExactFbxNodeMaterialIndicesForSkeletalMesh(
				Context,
				MeshGuid,
				*SkeletalMesh,
				*MaterialMap,
				ExactIndices,
				nullptr);
		if (!bHasImportGraph)
		{
			ExactIndices.SetNum(SkeletalMesh->GetMaterials().Num());
			for (TArray<int32>& SlotIndices : ExactIndices)
			{
				SlotIndices.Reset();
			}
		}
	}
	// Every mesh whose slots lack exact provenance is reported once, with the
	// reason, because those slots fall back to the guessing chain.
	(void)bReportIncompleteProvenance;
	if (!Context.ReportedIncompleteFbxProvenanceMeshes.Contains(SkeletalMesh))
	{
		Context.ReportedIncompleteFbxProvenanceMeshes.Add(SkeletalMesh);
		const TArray<TArray<int32>>& ExactIndices =
			Context.ExactFbxNodeMaterialIndicesBySkeletalMesh.FindOrAdd(
				SkeletalMesh);
		int32 ResolvedCount = 0;
		for (const TArray<int32>& SlotIndices : ExactIndices)
		{
			ResolvedCount += !SlotIndices.IsEmpty() ? 1 : 0;
		}
		if (ResolvedCount != ExactIndices.Num())
		{
			const FString* Reason = Context.SkeletalSlotProvenanceIssues.Find(SkeletalMesh);
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("MaterialSlotProvenanceUnavailable"),
				FString::Printf(
					TEXT("%s: %d/%d material slots are mapped to their Unity submesh; the other slots use the guessing fallback (MaterialSlotGuessed). Reason: %s"),
					*SkeletalMesh->GetName(),
					ResolvedCount,
					ExactIndices.Num(),
					Reason && !Reason->IsEmpty() ? **Reason : TEXT("the mapping was not proven.")),
				MeshGuid,
				MaterialMap->SourcePath,
				SkeletalMesh);
		}
		if (const FString* NameNote = Context.SkeletalSlotProvenanceNameNotes.Find(SkeletalMesh))
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("MaterialSlotNameUnconfirmed"),
				FString::Printf(
					TEXT("%s: slots were mapped by polygon-group order, but some UE slot names differ from the FBX material names the importer expects (the order still decides):%s"),
					*SkeletalMesh->GetName(),
					**NameNote),
				MeshGuid,
				MaterialMap->SourcePath,
				SkeletalMesh);
		}
	}

	const TArray<TArray<int32>>* ExactIndices =
		Context.ExactFbxNodeMaterialIndicesBySkeletalMesh.Find(SkeletalMesh);
	if (!ExactIndices || !ExactIndices->IsValidIndex(SlotIndex))
	{
		return {};
	}
	const TArray<int32>& SlotIndices = (*ExactIndices)[SlotIndex];
	if (SlotIndices.IsEmpty())
	{
		return {};
	}
	for (const int32 RawIndex : SlotIndices)
	{
		if (!MaterialMap->NodeMaterials.IsValidIndex(RawIndex))
		{
			return {};
		}
	}
	return {MaterialMap, &SlotIndices};
}

FExactSkeletalRendererMaterialState MakeExactSkeletalRendererMaterialState(
	const FUnityPrefabRendererData* Renderer)
{
	FExactSkeletalRendererMaterialState State;
	if (!Renderer)
	{
		return State;
	}
	State.MaterialOverrides = &Renderer->EffectiveMaterialOverrides;
	State.MaterialCopiedSourceIndices =
		&Renderer->EffectiveMaterialCopiedSourceIndices;
	State.bHasMaterialArraySizeOverride =
		Renderer->bHasEffectiveMaterialArraySizeOverride;
	State.MaterialArraySizeOverride =
		Renderer->EffectiveMaterialArraySizeOverride;
	State.Label = Renderer->RendererPath.IsEmpty()
		? Renderer->Name
		: Renderer->RendererPath;
	return State;
}

FExactSkeletalRendererMaterialState MakeExactSkeletalRendererMaterialState(
	const FUnityPrefabObjectAliasData* Alias)
{
	FExactSkeletalRendererMaterialState State;
	if (!Alias || Alias->bAmbiguous ||
		Alias->Kind != EUnityPrefabObjectKind::Renderer)
	{
		return State;
	}
	State.MaterialOverrides = &Alias->MaterialOverrides;
	State.MaterialCopiedSourceIndices = &Alias->MaterialCopiedSourceIndices;
	State.bHasMaterialArraySizeOverride = Alias->bHasMaterialArraySizeOverride;
	State.MaterialArraySizeOverride = Alias->MaterialArraySizeOverride;
	State.Label = Alias->Path.IsEmpty() ? Alias->Name : Alias->Path;
	return State;
}

const TMap<int64, FString>* FindModelMeshUidsBySubassetFileId(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid)
{
	if (const TMap<int64, FString>* MeshUids =
		Context.ModelMeshUidsBySubassetFileId.Find(MeshGuid))
	{
		return MeshUids;
	}
	for (const TPair<FString, TMap<int64, FString>>& Pair :
		 Context.ModelMeshUidsBySubassetFileId)
	{
		if (Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

bool ResolveDirectRendererMeshUid(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const FString& MeshGuid,
	FString& OutMeshUid)
{
	OutMeshUid.Reset();
	if (Renderer.Mesh.FileId == 0 ||
		!Renderer.Mesh.Guid.Equals(MeshGuid, ESearchCase::IgnoreCase))
	{
		return false;
	}
	const TMap<int64, FString>* MeshUidsByFileId =
		FindModelMeshUidsBySubassetFileId(Context, MeshGuid);
	const FString* MeshUid = MeshUidsByFileId
		? MeshUidsByFileId->Find(Renderer.Mesh.FileId)
		: nullptr;
	if (!MeshUid || MeshUid->IsEmpty())
	{
		return false;
	}
	OutMeshUid = *MeshUid;
	return true;
}

bool BuildExactDirectRenderersByMeshUid(
	const FlilToonUnityPackageImportContext& Context,
	const TArray<const FUnityPrefabRendererData*>& DirectRenderers,
	const FString& MeshGuid,
	TMap<FString, const FUnityPrefabRendererData*>& OutRenderersByMeshUid)
{
	OutRenderersByMeshUid.Reset();
	if (!FindModelMeshUidsBySubassetFileId(Context, MeshGuid) ||
		DirectRenderers.IsEmpty())
	{
		return false;
	}

	for (const FUnityPrefabRendererData* Renderer : DirectRenderers)
	{
		FString MeshUid;
		if (!Renderer ||
			!ResolveDirectRendererMeshUid(Context, *Renderer, MeshGuid, MeshUid) ||
			OutRenderersByMeshUid.Contains(MeshUid))
		{
			// Two Renderer objects owning one translated mesh need two components.
			// If grouping could not separate them, do not merge their state here.
			return false;
		}
		OutRenderersByMeshUid.Add(MeshUid, Renderer);
	}
	return OutRenderersByMeshUid.Num() == DirectRenderers.Num();
}

FUnitySkeletalDefaultMaterial ResolveDefaultMaterialForRawRows(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FUnityFbxMaterialMap& MaterialMap,
	TConstArrayView<int32> RawIndices)
{
	FUnitySkeletalDefaultMaterial Result;
	if (RawIndices.IsEmpty())
	{
		return Result;
	}
	for (const int32 RawIndex : RawIndices)
	{
		if (!MaterialMap.NodeMaterials.IsValidIndex(RawIndex))
		{
			return Result;
		}
	}

	// Unity gives every Renderer that keeps the model's material what its
	// ModelImporter rules (remap, legacy search, embedded, None) produce for that
	// FBX material, so that is the model default.
	UMaterialInterface* ModelMaterial = nullptr;
	bool bModelMaterialsDisagree = false;
	TArray<FString> Details;
	for (const int32 RawIndex : RawIndices)
	{
		FString Detail;
		UMaterialInterface* Material = FindUnityModelDefaultMaterial(
			Context,
			MeshGuid,
			MaterialMap.NodeMaterials[RawIndex].MaterialName,
			&Detail);
		Details.AddUnique(MoveTemp(Detail));
		if (!Material)
		{
			ModelMaterial = nullptr;
			break;
		}
		if (ModelMaterial && ModelMaterial != Material)
		{
			bModelMaterialsDisagree = true;
			break;
		}
		ModelMaterial = Material;
	}
	Result.Detail = FString::Join(Details, TEXT(" "));
	if (ModelMaterial && !bModelMaterialsDisagree)
	{
		Result.Material = ModelMaterial;
		Result.Source = EUnitySkeletalDefaultMaterialSource::ModelRemapExact;
		return Result;
	}
	if (bModelMaterialsDisagree)
	{
		Result.Detail += TEXT(" The LOD rows behind this slot have different model defaults.");
	}

	// Otherwise use what the Renderers drawing these submeshes serialize at the
	// exact Unity submesh index. Each Renderer object votes once with its
	// authored array: Variant and placement copies share that array and must
	// not outvote the source Prefab.
	struct FVote
	{
		UMaterialInterface* Material = nullptr;
		int32 Tier = MAX_int32;
		FString SortKey;
	};
	TMap<FString, FVote> VotesByRendererRow;
	for (const FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (Renderer.bRemoved || !Renderer.Source ||
			Renderer.bSynthesizedFromModelPrefab ||
			Renderer.bModelPrefabRendererSection)
		{
			continue;
		}
		FString MeshUid;
		if (!ResolveDirectRendererMeshUid(Context, Renderer, MeshGuid, MeshUid))
		{
			continue;
		}

		const TArray<FUnityObjectRefLite>& AuthoredMaterials =
			Renderer.bHasBaselineRendererState
				? Renderer.BaselineMaterials
				: Renderer.Materials;
		const bool bAuthoredVisible = Renderer.bHasBaselineRendererState
			? Renderer.bBaselineActive && Renderer.bBaselineRendererEnabled
			: Renderer.IsVisible();
		const int32 Tier =
			Renderer.Source->Extension.Equals(TEXT("unity"), ESearchCase::IgnoreCase)
				? 2
				: (bAuthoredVisible ? 0 : 1);
		const FUnityObjectRefLite& RendererObject =
			Renderer.CanonicalSourceObject.IsValid() &&
				Renderer.CanonicalSourceObject.FileId != 0
				? Renderer.CanonicalSourceObject
				: FUnityObjectRefLite{
					Renderer.UnityFileId,
					Renderer.Source->UnityGuid,
					0};
		const FString RendererKey = FString::Printf(
			TEXT("%s:%lld"),
			*RendererObject.Guid.ToLower(),
			RendererObject.FileId);
		const FString SortKey = FString::Printf(
			TEXT("%s|%s|%020lld"),
			*Renderer.Source->UnityPath,
			*Renderer.RendererPath,
			Renderer.UnityFileId);

		for (const int32 RawIndex : RawIndices)
		{
			const FUnityFbxMaterialInfo& Info = MaterialMap.NodeMaterials[RawIndex];
			if (!Info.MeshUid.Equals(MeshUid, ESearchCase::CaseSensitive) ||
				!AuthoredMaterials.IsValidIndex(Info.UnityMaterialIndex))
			{
				continue;
			}
			const FUnityObjectRefLite& MaterialRef =
				AuthoredMaterials[Info.UnityMaterialIndex];
			UMaterialInterface* Material = MaterialRef.IsValid()
				? FindImportedMaterialByRef(Context, MaterialRef)
				: nullptr;
			if (!Material)
			{
				continue;
			}
			FVote& Vote = VotesByRendererRow.FindOrAdd(
				FString::Printf(TEXT("%s|%d"), *RendererKey, RawIndex));
			if (Tier < Vote.Tier ||
				(Tier == Vote.Tier && SortKey < Vote.SortKey))
			{
				Vote.Material = Material;
				Vote.Tier = Tier;
				Vote.SortKey = SortKey;
			}
		}
	}
	if (VotesByRendererRow.IsEmpty())
	{
		return Result;
	}

	int32 BestTier = MAX_int32;
	for (const TPair<FString, FVote>& Pair : VotesByRendererRow)
	{
		BestTier = FMath::Min(BestTier, Pair.Value.Tier);
	}
	struct FTally
	{
		int32 Count = 0;
		FString FirstSortKey;
	};
	TMap<UMaterialInterface*, FTally> Tallies;
	for (const TPair<FString, FVote>& Pair : VotesByRendererRow)
	{
		if (Pair.Value.Tier != BestTier)
		{
			continue;
		}
		FTally& Tally = Tallies.FindOrAdd(Pair.Value.Material);
		if (Tally.Count == 0 || Pair.Value.SortKey < Tally.FirstSortKey)
		{
			Tally.FirstSortKey = Pair.Value.SortKey;
		}
		++Tally.Count;
	}
	const FTally* BestTally = nullptr;
	for (const TPair<UMaterialInterface*, FTally>& Pair : Tallies)
	{
		if (!BestTally || Pair.Value.Count > BestTally->Count ||
			(Pair.Value.Count == BestTally->Count &&
			 Pair.Value.FirstSortKey < BestTally->FirstSortKey))
		{
			BestTally = &Pair.Value;
			Result.Material = Pair.Key;
		}
	}
	Result.Source = EUnitySkeletalDefaultMaterialSource::RendererConsensus;
	Result.bRendererVotesDisagree = Tallies.Num() > 1;
	return Result;
}

UMaterialInterface* ResolveExactSkeletalRendererMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FExactSkeletalRendererMaterialState& RendererState,
	const FUnityFbxMaterialInfo* FbxMaterialInfo,
	bool& bOutHasSerializedValue,
	int32& OutCanonicalMaterialIndex,
	FString& OutSourceLabel)
{
	bOutHasSerializedValue = false;
	OutCanonicalMaterialIndex = INDEX_NONE;
	OutSourceLabel.Reset();
	if (!RendererState || !FbxMaterialInfo)
	{
		return nullptr;
	}

	const int32 LocalMaterialIndex = FbxMaterialInfo->UnityMaterialIndex;
	if (LocalMaterialIndex == INDEX_NONE)
	{
		// Unity compacts unused FBX material parts before serializing
		// Renderer.m_Materials. A raw FBX index is therefore not a safe
		// substitute when the compact ordinal could not be proven.
		return nullptr;
	}

	const int32 EffectiveMaterialIndex = LocalMaterialIndex;
	if (RendererState.bHasMaterialArraySizeOverride &&
		EffectiveMaterialIndex >= RendererState.MaterialArraySizeOverride)
	{
		// Unity draws submesh i with m_Materials[i] only; a submesh past the end
		// of a shortened array is not drawn (checked by rendering in
		// Unity 2022.3).
		bOutHasSerializedValue = true;
		OutSourceLabel = FString::Printf(
			TEXT("%s / Unity m_Materials has %d element(s), so submesh %d is not drawn"),
			*RendererState.Label,
			FMath::Max(RendererState.MaterialArraySizeOverride, 0),
			LocalMaterialIndex);
		return GetOrCreateInvisibleMaterial(Context);
	}
	const FUnityObjectRefLite* MaterialRef =
		RendererState.MaterialOverrides->Find(
			EffectiveMaterialIndex);
	if (!MaterialRef)
	{
		if (const int32* CopiedSourceIndex =
			RendererState.MaterialCopiedSourceIndices->Find(
				EffectiveMaterialIndex))
		{
			if (*CopiedSourceIndex < 0)
			{
				return nullptr;
			}
			bOutHasSerializedValue = true;
			OutCanonicalMaterialIndex = *CopiedSourceIndex;
			OutSourceLabel = FString::Printf(
				TEXT("%s / Unity Array.size copied inherited material index %d to %d"),
				*RendererState.Label,
				*CopiedSourceIndex,
				EffectiveMaterialIndex);
			return nullptr;
		}

		return nullptr;
	}

	if (!MaterialRef->IsValid())
	{
		// An explicit None element: Unity draws the submesh with its missing-
		// material shader. It is not a visibility value, so never the invisible
		// material; the engine default material stands for it.
		bOutHasSerializedValue = true;
		OutSourceLabel = FString::Printf(
			TEXT("%s / Unity m_Materials[%d] is None"),
			*RendererState.Label,
			EffectiveMaterialIndex);
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}

	UlilToonMaterialInstance* ResolvedMaterial =
		FindImportedMaterialByRef(Context, *MaterialRef);
	if (!ResolvedMaterial)
	{
		// A non-null but unresolved dependency is not proof that Unity cleared
		// this slot. Preserve the ordinary fallback and report it elsewhere.
		return nullptr;
	}

	bOutHasSerializedValue = true;
	OutSourceLabel = FString::Printf(
		TEXT("%s / exact Unity Prefab material index %d"),
		*RendererState.Label,
		EffectiveMaterialIndex);
	return ResolvedMaterial;
}

UMaterialInterface* FindCanonicalSkeletalMaterialForRendererIndex(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh* SkeletalMesh,
	int64 RendererFileId,
	int32 UnityMaterialIndex,
	const TArray<UMaterialInterface*>& CanonicalMaterials)
{
	if (!SkeletalMesh || RendererFileId == 0 || UnityMaterialIndex < 0)
	{
		return nullptr;
	}

	UMaterialInterface* MatchingMaterial = nullptr;
	bool bFound = false;
	const int32 SlotCount = FMath::Min(
		SkeletalMesh->GetMaterials().Num(),
		CanonicalMaterials.Num());
	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		const FExactFbxSkeletalSlotProvenance Provenance =
			FindExactFbxMaterialProvenanceForSkeletalIndex(
				Context,
				MeshGuid,
				SkeletalMesh,
				SlotIndex);
		if (!Provenance)
		{
			continue;
		}
		bool bSlotMatches = false;
		for (const int32 RawIndex : *Provenance.RawIndices)
		{
			const FUnityFbxMaterialInfo& Candidate =
				Provenance.MaterialMap->NodeMaterials[RawIndex];
			if (Candidate.RendererFileId == RendererFileId &&
				Candidate.UnityMaterialIndex == UnityMaterialIndex)
			{
				bSlotMatches = true;
				break;
			}
		}
		if (!bSlotMatches)
		{
			continue;
		}

		UMaterialInterface* CandidateMaterial = CanonicalMaterials[SlotIndex];
		if (!CandidateMaterial)
		{
			return nullptr;
		}
		if (bFound && MatchingMaterial != CandidateMaterial)
		{
			// One renderer-local Unity element cannot select two different
			// canonical UE materials. Preserve the destination slot rather than
			// choosing by LOD or section traversal order.
			return nullptr;
		}
		MatchingMaterial = CandidateMaterial;
		bFound = true;
	}
	return bFound ? MatchingMaterial : nullptr;
}

void ApplyUnityModelPrefabSlotVisibilityOverridesToSkeletalMesh(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityCombinedModelPrefabPlacementState& PlacementState,
	USkeletalMesh* SkeletalMesh,
	TArray<UMaterialInterface*>& Materials)
{
	if (!SkeletalMesh || Materials.Num() == 0)
	{
		return;
	}

	const FString SkeletalMeshGuid = FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	if (SkeletalMeshGuid.IsEmpty())
	{
		return;
	}

	const TArray<FSkeletalMaterial>& SkeletalMaterials = SkeletalMesh->GetMaterials();
	UMaterialInterface* InvisibleMaterial = nullptr;
	for (int32 SlotIndex = 0; SlotIndex < SkeletalMaterials.Num() && SlotIndex < Materials.Num(); ++SlotIndex)
	{
		const FExactFbxSkeletalSlotProvenance Provenance =
			FindExactFbxMaterialProvenanceForSkeletalIndex(
				Context,
				SkeletalMeshGuid,
				SkeletalMesh,
				SlotIndex);
		if (!Provenance)
		{
			continue;
		}

		bool bAllOwnersHidden = true;
		TSet<const FUnityPrefabObjectAliasData*> ExactOwners;
		for (const int32 RawIndex : *Provenance.RawIndices)
		{
			const FUnityFbxMaterialInfo& FbxMaterialInfo =
				Provenance.MaterialMap->NodeMaterials[RawIndex];
			const FUnityPrefabObjectAliasData* RendererAlias =
				PlacementState.FindRendererAlias(
					FbxMaterialInfo.RendererFileId);
			bool bVisible = true;
			if (!RendererAlias ||
				!ResolveUnityPrefabAliasFinalVisibility(
					*RendererAlias,
					bVisible))
			{
				bAllOwnersHidden = false;
				break;
			}
			ExactOwners.Add(RendererAlias);
			if (bVisible)
			{
				bAllOwnersHidden = false;
				break;
			}
		}
		if (!bAllOwnersHidden || ExactOwners.IsEmpty())
		{
			continue;
		}

		if (!InvisibleMaterial)
		{
			InvisibleMaterial = GetOrCreateInvisibleMaterial(Context);
		}
		if (!InvisibleMaterial)
		{
			return;
		}
		if (Materials[SlotIndex] == InvisibleMaterial)
		{
			continue;
		}

		Materials[SlotIndex] = InvisibleMaterial;
		const FString SectionSummary = BuildSkeletalMeshSlotSectionSummary(SkeletalMesh, SlotIndex);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("MaterialSlotHiddenByInactiveRenderer"),
			FString::Printf(
				TEXT("%s / slot %d %s%s -> %s (%d exact Renderer owner(s) inactive)"),
				*GetPrefabDisplayName(Renderers),
				SlotIndex,
				*SkeletalMaterials[SlotIndex].MaterialSlotName.ToString(),
				*SectionSummary,
				*InvisibleMaterial->GetName(),
				ExactOwners.Num()),
			GetPrefabUnityGuid(Renderers),
			GetPrefabUnityPath(Renderers),
			InvisibleMaterial);
	}

}

EUnitySkeletalMeshFbxNodeMatch MatchUniqueMeshUidOwner(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FString& MeshUid,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || MeshGuid.IsEmpty() || MeshUid.IsEmpty())
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	TArray<USkeletalMesh*> Candidates;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair :
		 Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (USkeletalMesh* Candidate : Pair.Value)
		{
			if (Candidate)
			{
				Candidates.AddUnique(Candidate);
			}
		}
	}
	if (!Candidates.Contains(SkeletalMesh))
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	// When one FBX produced exactly one SkeletalMesh, a raw-uFBX mesh UID in the
	// skeletal section stream is already an exact ownership proof. This remains
	// usable when Interchange no longer retains its translated node container.
	if (Candidates.Num() == 1)
	{
		const FUnityFbxMaterialMap* MaterialMap =
			FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
		if (MaterialMap && MaterialMap->bHasReliableSkeletalImportOrder)
		{
			for (const FUnityFbxMaterialInfo& MaterialInfo :
					 MaterialMap->NodeMaterialsInSkeletalImportOrder)
			{
				if (MaterialInfo.MeshUid.Equals(
						MeshUid,
						ESearchCase::CaseSensitive))
				{
					return EUnitySkeletalMeshFbxNodeMatch::Match;
				}
			}
		}
	}

	USkeletalMesh* UniqueOwner = nullptr;
	bool bHasIncompleteNonOwner = false;
	for (USkeletalMesh* Candidate : Candidates)
	{
		const FUnitySkeletalMeshFbxSourceIdentity* Identity =
			FindCapturedFbxSourceIdentity(Context, MeshGuid, Candidate);
		if (!Identity)
		{
			bHasIncompleteNonOwner = true;
			continue;
		}
		if (Identity->MeshUids.Contains(MeshUid))
		{
			if (UniqueOwner && UniqueOwner != Candidate)
			{
				return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
			}
			UniqueOwner = Candidate;
		}
		else if (!Identity->bMeshUidInventoryComplete)
		{
			bHasIncompleteNonOwner = true;
		}
	}
	if (bHasIncompleteNonOwner)
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	if (!UniqueOwner)
	{
		return EUnitySkeletalMeshFbxNodeMatch::NoMatch;
	}
	return UniqueOwner == SkeletalMesh
		? EUnitySkeletalMeshFbxNodeMatch::Match
		: EUnitySkeletalMeshFbxNodeMatch::NoMatch;
}

EUnitySkeletalMeshFbxNodeMatch MatchUniqueSceneNodeUidOwner(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FUnityModelRendererSourceIdentity& SourceIdentity,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || MeshGuid.IsEmpty() ||
		SourceIdentity.ImportedNodeUid.IsEmpty())
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	TArray<USkeletalMesh*> Candidates;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair :
		 Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (USkeletalMesh* Candidate : Pair.Value)
		{
			if (Candidate)
			{
				Candidates.AddUnique(Candidate);
			}
		}
	}
	if (!Candidates.Contains(SkeletalMesh))
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	USkeletalMesh* UniqueOwner = nullptr;
	bool bHasIncompleteCandidate = false;
	for (USkeletalMesh* Candidate : Candidates)
	{
		const FUnitySkeletalMeshFbxSourceIdentity* CandidateIdentity =
			FindCapturedFbxSourceIdentity(Context, MeshGuid, Candidate);
		if (!CandidateIdentity)
		{
			bHasIncompleteCandidate = true;
			continue;
		}

		if (CandidateIdentity->SceneNodeUids.Contains(
				SourceIdentity.ImportedNodeUid))
		{
			if (UniqueOwner && UniqueOwner != Candidate)
			{
				return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
			}
			UniqueOwner = Candidate;
		}
		else if (!CandidateIdentity->bSceneNodeUidInventoryComplete)
		{
			bHasIncompleteCandidate = true;
		}
	}
	if (bHasIncompleteCandidate)
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	if (!UniqueOwner)
	{
		return EUnitySkeletalMeshFbxNodeMatch::NoMatch;
	}
	return UniqueOwner == SkeletalMesh
		? EUnitySkeletalMeshFbxNodeMatch::Match
		: EUnitySkeletalMeshFbxNodeMatch::NoMatch;
}

EUnitySkeletalMeshFbxNodeMatch MatchUniqueMeshUidAndSceneNodeUidOwner(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FString& MeshUid,
	const FUnityModelRendererSourceIdentity& SourceIdentity,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || MeshGuid.IsEmpty() || MeshUid.IsEmpty() ||
		SourceIdentity.ImportedNodeUid.IsEmpty())
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	TArray<USkeletalMesh*> Candidates;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair :
		 Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (USkeletalMesh* Candidate : Pair.Value)
		{
			if (Candidate)
			{
				Candidates.AddUnique(Candidate);
			}
		}
	}
	if (!Candidates.Contains(SkeletalMesh))
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	USkeletalMesh* UniqueOwner = nullptr;
	bool bHasIncompleteCandidate = false;
	for (USkeletalMesh* Candidate : Candidates)
	{
		const FUnitySkeletalMeshFbxSourceIdentity* Identity =
			FindCapturedFbxSourceIdentity(Context, MeshGuid, Candidate);
		if (!Identity || !Identity->bMeshUidInventoryComplete)
		{
			bHasIncompleteCandidate = true;
			continue;
		}
		if (!Identity->MeshUids.Contains(MeshUid))
		{
			continue;
		}
		if (!Identity->bSceneNodeUidInventoryComplete)
		{
			bHasIncompleteCandidate = true;
			continue;
		}

		const FString* CandidateMeshUid =
			Identity->MeshUidBySceneNodeUid.Find(
				SourceIdentity.ImportedNodeUid);
		if (CandidateMeshUid && CandidateMeshUid->Equals(
				MeshUid,
				ESearchCase::CaseSensitive))
		{
			if (UniqueOwner && UniqueOwner != Candidate)
			{
				return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
			}
			UniqueOwner = Candidate;
		}
	}
	if (bHasIncompleteCandidate)
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	if (!UniqueOwner)
	{
		return EUnitySkeletalMeshFbxNodeMatch::NoMatch;
	}
	return UniqueOwner == SkeletalMesh
		? EUnitySkeletalMeshFbxNodeMatch::Match
		: EUnitySkeletalMeshFbxNodeMatch::NoMatch;
}

}

EUnitySkeletalMeshFbxNodeMatch MatchUnityModelRendererToSkeletalMeshFbxNode(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	USkeletalMesh* SkeletalMesh)
{
	if (!Renderer.bModelPrefabRendererSection ||
		Renderer.CanonicalSourceObject.FileId == 0 ||
		Renderer.CanonicalSourceObject.Guid.IsEmpty())
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	return MatchUnityModelRendererToSkeletalMeshFbxNode(
		Context,
		Renderer.CanonicalSourceObject.Guid,
		Renderer.CanonicalSourceObject.FileId,
		SkeletalMesh);
}

EUnitySkeletalMeshFbxNodeMatch MatchUnityModelRendererToSkeletalMeshFbxNode(
	FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	int64 CanonicalRendererFileId,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || ModelGuid.IsEmpty() || CanonicalRendererFileId == 0)
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	const FString MeshGuid = FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	if (MeshGuid.IsEmpty() ||
		!ModelGuid.Equals(
			MeshGuid,
			ESearchCase::IgnoreCase))
	{
		return EUnitySkeletalMeshFbxNodeMatch::NoMatch;
	}

	const TMap<int64, FUnityModelRendererSourceIdentity>* SourceIdentities =
		Context.ModelRendererSourceIdentitiesByGuid.Find(MeshGuid);
	if (!SourceIdentities)
	{
		for (const TPair<
				 FString,
				 TMap<int64, FUnityModelRendererSourceIdentity>>& Pair :
			 Context.ModelRendererSourceIdentitiesByGuid)
		{
			if (Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
			{
				SourceIdentities = &Pair.Value;
				break;
			}
		}
	}
	const FUnityModelRendererSourceIdentity* SourceIdentity = SourceIdentities
		? SourceIdentities->Find(CanonicalRendererFileId)
		: nullptr;
	if (!SourceIdentity || SourceIdentity->bAmbiguous ||
		(SourceIdentity->MeshUid.IsEmpty() &&
		 SourceIdentity->ImportedNodeUid.IsEmpty()))
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	if (!SourceIdentity->MeshUid.IsEmpty())
	{
		int32 SourceInstanceCount = 0;
		for (const TPair<int64, FUnityModelRendererSourceIdentity>& Pair :
			 *SourceIdentities)
		{
			if (Pair.Value.MeshUid.Equals(
					SourceIdentity->MeshUid,
					ESearchCase::CaseSensitive) &&
				++SourceInstanceCount > 1)
			{
				break;
			}
		}
		if (SourceInstanceCount > 1)
		{
			// A geometry UID identifies the payload, not one of its scene
			// placements. Reused geometry must match the exact scene-node UID
			// even when this FBX happened to generate only one SkeletalMesh.
			return MatchUniqueMeshUidAndSceneNodeUidOwner(
				Context,
				MeshGuid,
				SourceIdentity->MeshUid,
				*SourceIdentity,
				SkeletalMesh);
		}

		const EUnitySkeletalMeshFbxNodeMatch MeshUidMatch =
			MatchUniqueMeshUidOwner(
				Context,
				MeshGuid,
				SourceIdentity->MeshUid,
				SkeletalMesh);
		if (MeshUidMatch != EUnitySkeletalMeshFbxNodeMatch::Unresolved ||
			SourceIdentity->ImportedNodeUid.IsEmpty())
		{
			return MeshUidMatch;
		}
		return MatchUniqueMeshUidAndSceneNodeUidOwner(
			Context,
			MeshGuid,
			SourceIdentity->MeshUid,
			*SourceIdentity,
			SkeletalMesh);
	}
	return MatchUniqueSceneNodeUidOwner(
		Context,
		MeshGuid,
		*SourceIdentity,
		SkeletalMesh);
}

EUnitySkeletalMeshFbxNodeMatch MatchUnityMeshSubassetToSkeletalMeshFbxNode(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	int64 MeshFileId,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || MeshGuid.IsEmpty() || MeshFileId == 0)
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}
	const FString ImportedMeshGuid =
		FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	if (ImportedMeshGuid.IsEmpty() ||
		!ImportedMeshGuid.Equals(MeshGuid, ESearchCase::IgnoreCase))
	{
		return EUnitySkeletalMeshFbxNodeMatch::NoMatch;
	}

	const TMap<int64, FString>* MeshUidsByFileId =
		Context.ModelMeshUidsBySubassetFileId.Find(MeshGuid);
	if (!MeshUidsByFileId)
	{
		for (const TPair<FString, TMap<int64, FString>>& Pair :
			 Context.ModelMeshUidsBySubassetFileId)
		{
			if (Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
			{
				MeshUidsByFileId = &Pair.Value;
				break;
			}
		}
	}
	const FString* MeshUid = MeshUidsByFileId
		? MeshUidsByFileId->Find(MeshFileId)
		: nullptr;
	if (!MeshUid || MeshUid->IsEmpty())
	{
		return EUnitySkeletalMeshFbxNodeMatch::Unresolved;
	}

	return MatchUniqueMeshUidOwner(
		Context,
		MeshGuid,
		*MeshUid,
		SkeletalMesh);
}

namespace UE::lilToon::UnityPackage::Private
{
bool BuildExactStaticSlotUnityMaterialIndices(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	UStaticMesh& StaticMesh,
	TArray<int32>& OutUnityIndexBySlot,
	FString& OutReason,
	TArray<FString>* OutFbxMaterialNameBySlot)
{
	const TArray<FStaticMaterial>& StaticMaterials = StaticMesh.GetStaticMaterials();
	OutUnityIndexBySlot.Init(INDEX_NONE, StaticMaterials.Num());
	if (OutFbxMaterialNameBySlot)
	{
		OutFbxMaterialNameBySlot->Init(FString(), StaticMaterials.Num());
	}
	OutReason.Reset();
	const FString& MeshGuid = Renderer.Mesh.Guid;
	if (MeshGuid.IsEmpty() || Renderer.Mesh.FileId == 0)
	{
		OutReason = TEXT("The Renderer has no FBX Mesh reference.");
		return false;
	}
	const TMap<int64, FString>* MeshUids = FindModelMeshUidsBySubassetFileId(Context, MeshGuid);
	const FString* MeshUid = MeshUids ? MeshUids->Find(Renderer.Mesh.FileId) : nullptr;
	if (!MeshUid || MeshUid->IsEmpty())
	{
		OutReason = FString::Printf(TEXT("Mesh fileID %lld maps to no single FBX mesh."), Renderer.Mesh.FileId);
		return false;
	}
	const FUnityFbxMaterialMap* MaterialMap = FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
	const FUnityFbxMeshMaterialLayout* Layout = MaterialMap
		? MaterialMap->MeshMaterialLayoutsByMeshUid.Find(*MeshUid)
		: nullptr;
	if (!Layout || Layout->bAmbiguous)
	{
		OutReason = FString::Printf(TEXT("FBX mesh %s has %s material part layout."), **MeshUid, Layout ? TEXT("an ambiguous") : TEXT("no"));
		return false;
	}
	// The captured Interchange factory input proves which FBX mesh the StaticMesh
	// was built from. Without it the part layout and names below are the only
	// (weaker) evidence.
	const FUnityImportedStaticMeshSourceGraph* SourceGraph =
		Context.ImportedStaticMeshSourceGraphsByStaticMesh.Find(&StaticMesh);
	const bool bSourceProven = SourceGraph && SourceGraph->bGraphResolved &&
		SourceGraph->SourceGuid.Equals(MeshGuid, ESearchCase::IgnoreCase) &&
		SourceGraph->Lod0MeshUids.Num() == 1 &&
		SourceGraph->Lod0MeshUids[0].Equals(*MeshUid, ESearchCase::CaseSensitive);
	if (SourceGraph && SourceGraph->bGraphResolved && !bSourceProven)
	{
		OutReason = FString::Printf(
			TEXT("The StaticMesh was built from FBX mesh(es) [%s], not from this Renderer's mesh %s."),
			*FString::Join(SourceGraph->Lod0MeshUids, TEXT(", ")),
			**MeshUid);
		return false;
	}
#if WITH_EDITORONLY_DATA
	const FMeshDescription* MeshDescription = StaticMesh.GetMeshDescription(0);
	static const FName ImportedMaterialSlotNameAttribute(TEXT("ImportedMaterialSlotName"));
	if (!MeshDescription ||
		!MeshDescription->PolygonGroupAttributes().HasAttribute(ImportedMaterialSlotNameAttribute))
	{
		OutReason = TEXT("LOD 0 has no stored MeshDescription with imported slot names.");
		return false;
	}
	const auto GroupNames =
		MeshDescription->PolygonGroupAttributes().GetAttributesRef<FName>(ImportedMaterialSlotNameAttribute);
	TArray<FPolygonGroupID> GroupIds;
	for (const FPolygonGroupID GroupId : MeshDescription->PolygonGroups().GetElementIDs())
	{
		GroupIds.Add(GroupId);
	}
	// One uFBX payload: one polygon group per material part with faces, in
	// part order (UfbxMesh.cpp). The k-th group is the k-th part.
	if (GroupIds.Num() != Layout->PolygonGroups.Num())
	{
		OutReason = FString::Printf(
			TEXT("LOD 0 has %d polygon groups, but FBX mesh %s has %d material parts with faces (the StaticMesh may not be built from this Renderer's mesh)."),
			GroupIds.Num(),
			**MeshUid,
			Layout->PolygonGroups.Num());
		return false;
	}
	// UE builds LOD 0 section k from polygon group k and draws the slot named by
	// SectionInfoMap(0, k) (FStaticMeshRenderData::ResolveSectionInfo), so slots
	// are mapped through what UE draws, never through slot names.
	const FMeshSectionInfoMap& SectionInfoMap = StaticMesh.GetSectionInfoMap();
	for (int32 GroupIndex = 0; GroupIndex < GroupIds.Num(); ++GroupIndex)
	{
		const FName GroupName = GroupNames[GroupIds[GroupIndex]];
		const FUnityFbxMeshMaterialPart& Part = Layout->PolygonGroups[GroupIndex];
		if (!bSourceProven && !UnityImportedSlotNameMatchesPart(GroupName, Part))
		{
			OutReason = FString::Printf(
				TEXT("Polygon group %d is '%s' where the FBX part name is '%s' (the StaticMesh may not be built from this Renderer's mesh)."),
				GroupIndex,
				*GroupName.ToString(),
				*Part.ImportedMaterialName);
			return false;
		}
		const int32 SlotIndex = SectionInfoMap.IsValidSection(0, GroupIndex)
			? SectionInfoMap.Get(0, GroupIndex).MaterialIndex
			: INDEX_NONE;
		if (!StaticMaterials.IsValidIndex(SlotIndex))
		{
			OutReason = FString::Printf(TEXT("LOD 0 section %d ('%s') draws no valid slot."), GroupIndex, *GroupName.ToString());
			return false;
		}
		int32 UnityIndex = INDEX_NONE;
		FString FbxMaterialName;
		for (const FUnityFbxMaterialInfo& Row : MaterialMap->NodeMaterials)
		{
			if (Row.MeshUid.Equals(*MeshUid, ESearchCase::CaseSensitive) &&
				Row.NodeMaterialIndex == Part.RawMaterialIndex)
			{
				FbxMaterialName = Row.MaterialName;
				if (Row.UnityMaterialIndex == INDEX_NONE ||
					(UnityIndex != INDEX_NONE && UnityIndex != Row.UnityMaterialIndex))
				{
					UnityIndex = INDEX_NONE;
					break;
				}
				UnityIndex = Row.UnityMaterialIndex;
			}
		}
		if (UnityIndex == INDEX_NONE)
		{
			OutReason = FString::Printf(
				TEXT("Polygon group %d ('%s') has no proven Unity submesh index."),
				GroupIndex,
				*GroupName.ToString());
			return false;
		}
		if (OutUnityIndexBySlot[SlotIndex] != INDEX_NONE && OutUnityIndexBySlot[SlotIndex] != UnityIndex)
		{
			OutReason = FString::Printf(TEXT("Slot %d draws two different Unity submeshes."), SlotIndex);
			return false;
		}
		OutUnityIndexBySlot[SlotIndex] = UnityIndex;
		if (OutFbxMaterialNameBySlot)
		{
			(*OutFbxMaterialNameBySlot)[SlotIndex] = FbxMaterialName;
		}
	}
	return true;
#else
	OutReason = TEXT("Editor-only mesh data is unavailable.");
	return false;
#endif
}
}
