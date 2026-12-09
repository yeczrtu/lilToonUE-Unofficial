#include "UnitySerializedMesh.h"
#include "lilToonUnityPackageImporterInternal.h"
#include "UnityAnimationSequenceBuilder.h"
#include "UnityFbxAssetImporter.h"
#include "UnityImportedReferencePose.h"
#include "UnityInitialStateAnimationBuilder.h"
#include "UnityMaterialSlotResolver.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityPrefabParser.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonSkeletalMeshActor.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"
#include "lilToonUnityPackageImportData.h"

#include "lilToonUnityPackageImporterPrefabInternal.h"

namespace UE::lilToon::UnityPackage::Private
{
FString GetPreviewRendererBaseIdentity(const FUnityPrefabRendererData* Renderer)
{
	if (!Renderer)
	{
		return FString();
	}
	const bool bModelPlacementRenderer =
		Renderer->bSynthesizedFromModelPrefab ||
		Renderer->bModelPrefabRendererSection;
	if (IsPreviewSkeletalRenderer(*Renderer) &&
		bModelPlacementRenderer &&
		!Renderer->PrefabInstanceIdentity.IsEmpty())
	{
		// A ModelPrefab carrier and its canonical section rows describe one exact FBX
		// placement. Their component identity is therefore the model plus the complete
		// placement chain, not the individual Renderer component.
		const FString ModelGuid = GetRendererModelGuid(*Renderer).ToLower();
		return ModelGuid.IsEmpty()
			? FString()
			: TEXT("model-instance:") + ModelGuid + TEXT(":") +
				Renderer->PrefabInstanceIdentity;
	}
	if (IsPreviewSkeletalRenderer(*Renderer) &&
		!bModelPlacementRenderer &&
		Renderer->RootAnimatorComponentFileId != 0)
	{
		// A hierarchy-root Animator is the placement boundary for every direct
		// skeletal Renderer. UE may combine several of those Renderer nodes into one
		// SkeletalMesh. A containing Prefab placement remains part of the identity:
		// two placements or two root Animators must never share one component merely
		// because their renderers reference the same model GUID.
		const FString SourceGuid = Renderer->Source
			? Renderer->Source->UnityGuid.ToLower()
			: FString();
		const FString ModelGuid = GetRendererModelGuid(*Renderer).ToLower();
		if (SourceGuid.IsEmpty() || ModelGuid.IsEmpty())
		{
			return FString();
		}
		const FString PlacementIdentity = Renderer->PrefabInstanceIdentity.IsEmpty()
			? TEXT("direct")
			: Renderer->PrefabInstanceIdentity;
		return FString::Printf(
			TEXT("direct:%s:model:%s:root-animator:%lld:placement:%s"),
			*SourceGuid,
			*ModelGuid,
			Renderer->RootAnimatorComponentFileId,
			*PlacementIdentity);
	}

	if (!IsPreviewSkeletalRenderer(*Renderer) &&
		!Renderer->PrefabInstanceIdentity.IsEmpty())
	{
		// Preserve the existing non-skeletal grouping contract. Skeletal Renderer
		// identity is handled below and never inferred from placement alone.
		return TEXT("instance:") + Renderer->PrefabInstanceIdentity;
	}

	// Retain the exact component identity as the safe baseline. The inventory pass
	// below may aggregate distinct source meshes only after proving that they share
	// one model placement and that no mesh reference is repeated.
	FString SourceGuid = Renderer->Source ? Renderer->Source->UnityGuid : FString();
	const FString PlacementIdentity = Renderer->PrefabInstanceIdentity.IsEmpty()
		? TEXT("direct")
		: TEXT("placement:") + Renderer->PrefabInstanceIdentity;
	if (IsPreviewSkeletalRenderer(*Renderer) &&
		Renderer->CanonicalSourceObject.IsValid() &&
		Renderer->CanonicalSourceObject.FileId != 0)
	{
		return FString::Printf(
			TEXT("renderer:%s:%s:canonical:%s:%lld"),
			*SourceGuid,
			*PlacementIdentity,
			*Renderer->CanonicalSourceObject.Guid,
			Renderer->CanonicalSourceObject.FileId);
	}
	if (Renderer->UnityFileId != 0)
	{
		return FString::Printf(
			TEXT("renderer:%s:%s:local:%lld"),
			*SourceGuid,
			*PlacementIdentity,
			Renderer->UnityFileId);
	}
	if (Renderer->CorrespondingSourceObject.IsValid() &&
		Renderer->CorrespondingSourceObject.FileId != 0)
	{
		return FString::Printf(
			TEXT("renderer:%s:%s:source:%s:%lld"),
			*SourceGuid,
			*PlacementIdentity,
			*Renderer->CorrespondingSourceObject.Guid,
			Renderer->CorrespondingSourceObject.FileId);
	}
	if (Renderer->GameObjectFileId != 0 || Renderer->TransformFileId != 0)
	{
		return FString::Printf(
			TEXT("renderer:%s:%s:gameobject:%lld:transform:%lld"),
			*SourceGuid,
			*PlacementIdentity,
			Renderer->GameObjectFileId,
			Renderer->TransformFileId);
	}

	// Component creation is baseline import behavior. When the serialized
	// component address is unavailable, retain the established deterministic
	// hierarchy/mesh identity so the Renderer itself is not deleted. Exact Prefab
	// differences still require CanonicalSourceObject and never use this fallback.
	const FString RendererLabel = Renderer->RendererPath.IsEmpty()
		? Renderer->Name
		: Renderer->RendererPath;
	if (!RendererLabel.IsEmpty() && Renderer->Mesh.IsValid())
	{
		return FString::Printf(
			TEXT("baseline:%s:%s:path:%s:mesh:%s:%lld"),
			*SourceGuid,
			*PlacementIdentity,
			*RendererLabel,
			*Renderer->Mesh.Guid,
			Renderer->Mesh.FileId);
	}
	// With neither a serialized object address nor a deterministic hierarchy/mesh
	// address, even baseline component identity is unavailable.
	return FString();
}

FPreviewRendererInstanceIdentityMap BuildPreviewRendererInstanceIdentities(
	const TArray<FUnityPrefabRendererData*>& Renderers,
	FlilToonUnityPackageImportContext* Context)
{
	FPreviewRendererInstanceIdentityMap BaseIdentities;
	TMap<FString, int32> ReferenceCounts;
	TMap<FString, bool> BaseHasRepeatedReference;
	auto MakeMeshReferenceKey = [](const FUnityPrefabRendererData& Candidate, const FString& BaseIdentity)
	{
		return FString::Printf(
			TEXT("%s|%s:%lld:%d"),
			*BaseIdentity,
			*GetRendererModelGuid(Candidate).ToLower(),
			Candidate.Mesh.FileId,
			IsPreviewSkeletalRenderer(Candidate) ? 1 : 0);
	};
	auto MakeCombinedModelPlacementKey = [](
		const FUnityPrefabRendererData& Candidate,
		const FString& BaseIdentity)
	{
		return FString::Printf(
			TEXT("%s|%s|%d"),
			*BaseIdentity,
			*GetRendererModelGuid(Candidate).ToLower(),
			IsPreviewSkeletalRenderer(Candidate) ? 1 : 0);
	};

	TSet<FString> CombinedModelPlacements;
	for (const FUnityPrefabRendererData* Candidate : Renderers)
	{
		if (!Candidate)
		{
			continue;
		}
		const FString BaseIdentity = GetPreviewRendererBaseIdentity(Candidate);
		if (BaseIdentity.IsEmpty())
		{
			if (Context)
			{
				AddDiagnostic(
					*Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("UnityPrefabPreviewRendererIdentityUnresolved"),
					FString::Printf(
						TEXT("Renderer '%s' was excluded because neither a serialized component address nor a deterministic baseline hierarchy/mesh identity was available."),
						*(Candidate->RendererPath.IsEmpty()
							? Candidate->Name
							: Candidate->RendererPath)),
					Candidate->Source ? Candidate->Source->UnityGuid : FString(),
					Candidate->Source ? Candidate->Source->UnityPath : FString());
			}
			continue;
		}
		BaseIdentities.Add(Candidate, BaseIdentity);
		if (Candidate->bSynthesizedFromModelPrefab && Candidate->Mesh.IsValid())
		{
			CombinedModelPlacements.Add(
				MakeCombinedModelPlacementKey(*Candidate, BaseIdentity));
		}
	}

	auto IsCombinedModelSection = [
		&BaseIdentities,
		&CombinedModelPlacements,
		&MakeCombinedModelPlacementKey](const FUnityPrefabRendererData& Candidate)
	{
		if (Candidate.bSynthesizedFromModelPrefab ||
			!Candidate.bModelPrefabRendererSection ||
			GetRendererModelGuid(Candidate).IsEmpty())
		{
			return false;
		}

		const FString* BaseIdentity = BaseIdentities.Find(&Candidate);
		return BaseIdentity && CombinedModelPlacements.Contains(
			MakeCombinedModelPlacementKey(Candidate, *BaseIdentity));
	};

	for (const FUnityPrefabRendererData* Candidate : Renderers)
	{
		if (Candidate && BaseIdentities.Contains(Candidate) &&
			!Candidate->bSynthesizedFromModelPrefab &&
			Candidate->Mesh.IsValid() && !IsCombinedModelSection(*Candidate))
		{
			++ReferenceCounts.FindOrAdd(MakeMeshReferenceKey(
				*Candidate,
				BaseIdentities.FindChecked(Candidate)));
		}
	}

	for (const FUnityPrefabRendererData* Candidate : Renderers)
	{
		if (!Candidate || !BaseIdentities.Contains(Candidate) ||
			Candidate->bSynthesizedFromModelPrefab ||
			!Candidate->Mesh.IsValid() || IsCombinedModelSection(*Candidate))
		{
			continue;
		}
		const FString& BaseIdentity = BaseIdentities.FindChecked(Candidate);
		if (ReferenceCounts.FindRef(MakeMeshReferenceKey(*Candidate, BaseIdentity)) > 1 ||
			CombinedModelPlacements.Contains(
				MakeCombinedModelPlacementKey(*Candidate, BaseIdentity)))
		{
			BaseHasRepeatedReference.Add(BaseIdentity, true);
		}
	}

	FPreviewRendererInstanceIdentityMap Identities;
	TMap<FString, int32> NextReferenceOrdinal;
	for (const FUnityPrefabRendererData* Candidate : Renderers)
	{
		if (!Candidate || !BaseIdentities.Contains(Candidate))
		{
			continue;
		}
		const FString& BaseIdentity = BaseIdentities.FindChecked(Candidate);
		if (Candidate->bSynthesizedFromModelPrefab ||
			Candidate->bModelPrefabRendererSection ||
			!Candidate->Mesh.IsValid() ||
			IsCombinedModelSection(*Candidate) ||
			!BaseHasRepeatedReference.FindRef(BaseIdentity))
		{
			Identities.Add(Candidate, BaseIdentity);
			continue;
		}

		const FString ReferenceKey = MakeMeshReferenceKey(*Candidate, BaseIdentity);
		const int32 PlacementOrdinal = ReferenceCounts.FindRef(ReferenceKey) > 1
			? NextReferenceOrdinal.FindOrAdd(ReferenceKey)++
			: 0;
		Identities.Add(
			Candidate,
			FString::Printf(TEXT("%s:placement:%d"), *BaseIdentity, PlacementOrdinal));
	}

	return Identities;
}

TArray<FUnityPrefabRendererData*> GatherPreviewRenderersForInstance(
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FPreviewRendererInstanceIdentityMap& InstanceIdentities,
	const FUnityPrefabRendererData* InstanceRenderer)
{
	TArray<FUnityPrefabRendererData*> Result;
	if (!InstanceRenderer || !InstanceIdentities.Contains(InstanceRenderer))
	{
		return Result;
	}
	const FString InstanceIdentity = InstanceIdentities.FindRef(InstanceRenderer);
	for (FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (Renderer && InstanceIdentities.Contains(Renderer) &&
			InstanceIdentities.FindRef(Renderer) == InstanceIdentity)
		{
			Result.Add(Renderer);
		}
	}
	return Result;
}

TArray<FUnityPrefabRendererData*> GatherPreviewRenderersForInstance(
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* InstanceRenderer)
{
	return GatherPreviewRenderersForInstance(
		Renderers,
		BuildPreviewRendererInstanceIdentities(Renderers),
		InstanceRenderer);
}

TArray<FUnityPrefabRendererData*> GatherPreviewSkeletalRenderersForInstance(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FPreviewRendererInstanceIdentityMap& InstanceIdentities,
	const FUnityPrefabRendererData* InstanceRenderer,
	USkeletalMesh* SkeletalMesh,
	bool* bOutHasCompleteRendererInventory)
{
	TArray<FUnityPrefabRendererData*> Result;
	if (bOutHasCompleteRendererInventory)
	{
		*bOutHasCompleteRendererInventory = true;
	}
	if (!SkeletalMesh)
	{
		if (bOutHasCompleteRendererInventory)
		{
			*bOutHasCompleteRendererInventory = false;
		}
		return Result;
	}
	if (!InstanceRenderer || !InstanceIdentities.Contains(InstanceRenderer))
	{
		if (bOutHasCompleteRendererInventory)
		{
			*bOutHasCompleteRendererInventory = false;
		}
		return Result;
	}

	const FString InstanceIdentity = InstanceIdentities.FindRef(InstanceRenderer);
	for (FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer || !InstanceIdentities.Contains(Renderer) ||
			InstanceIdentities.FindRef(Renderer) != InstanceIdentity)
		{
			continue;
		}

		if (Context.SerializedMeshGuids.Contains(Renderer->Mesh.Guid))
		{
			if (FindUnitySerializedSkeletalMesh(Context, *Renderer) == SkeletalMesh) { Result.Add(Renderer); }
			continue;
		}

		if (Renderer->bSynthesizedFromModelPrefab)
		{
			// Keep the whole-placement state carrier for exact ModelPrefab override
			// lookup, even when one FBX was split into multiple SkeletalMeshes. It
			// must not itself select one of those meshes.
			const TArray<USkeletalMesh*>* GuidMeshes =
				FindUnityGuidMapValue(
					Context.SkeletalMeshesByGuid,
					Renderer->Mesh.Guid);
			if (GuidMeshes && GuidMeshes->Contains(SkeletalMesh))
			{
				Result.Add(Renderer);
			}
			continue;
		}

		if (Renderer->bModelPrefabRendererSection)
		{
			// The canonical Renderer identifies a source FBX node, not every UE
			// SkeletalMesh produced from that FBX. A GUID-only match leaks material,
			// visibility and morph state into sibling import products. Retain the row
			// only when exact raw-uFBX -> Interchange provenance owns this product.
			const EUnitySkeletalMeshFbxNodeMatch Match =
				MatchUnityModelRendererToSkeletalMeshFbxNode(
					Context,
					*Renderer,
					SkeletalMesh);
			if (Match == EUnitySkeletalMeshFbxNodeMatch::Unresolved)
			{
				if (bOutHasCompleteRendererInventory)
				{
					*bOutHasCompleteRendererInventory = false;
				}
				// Preserve the established renderer baseline when it has one unique
				// SkeletalMesh owner. Exact provenance remains mandatory for every
				// material, visibility, and morph difference consumed downstream.
				if (Renderer->bHasBaselineRendererState &&
					FindBestSkeletalMesh(Context, Renderer) == SkeletalMesh)
				{
					Result.Add(Renderer);
				}
			}
			else if (Match == EUnitySkeletalMeshFbxNodeMatch::Match)
			{
				Result.Add(Renderer);
			}
			continue;
		}

		if (!IsPreviewSkeletalRenderer(*Renderer))
		{
			continue;
		}

		// Preserve the three-state result from exact provenance. In particular,
		// Unresolved must not be collapsed into NoMatch by filtering the Renderer
		// out here: the material resolver would later interpret that absence as
		// proof that the FBX node should be invisible.
		const EUnitySkeletalMeshFbxNodeMatch Match =
			MatchUnityMeshSubassetToSkeletalMeshFbxNode(
				Context,
				Renderer->Mesh.Guid,
				Renderer->Mesh.FileId,
				SkeletalMesh);
		if (Match == EUnitySkeletalMeshFbxNodeMatch::Unresolved)
		{
			if (bOutHasCompleteRendererInventory)
			{
				*bOutHasCompleteRendererInventory = false;
			}
			// Exact provenance authorizes Prefab differences; it must not be a
			// prerequisite for the established baseline binding. Retain a renderer
			// that the baseline selector assigns uniquely to this import product.
			// Differential consumers still see the incomplete-inventory flag and
			// each morph/material override performs its own exact authorization.
			if (FindBestSkeletalMesh(Context, Renderer) == SkeletalMesh)
			{
				Result.Add(Renderer);
			}
			continue;
		}
		if (Match == EUnitySkeletalMeshFbxNodeMatch::Match)
		{
			Result.Add(Renderer);
		}
	}
	return Result;
}

void AppendPreviewSkeletalMaterialSlotRequests(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	TArray<FUnitySkeletalPrefabMaterialSlotRequest>& OutRequests)
{
	const FPreviewRendererInstanceIdentityMap InstanceIdentities =
		BuildPreviewRendererInstanceIdentities(Renderers);
	TSet<FString> CombinedModelCarrierIdentities;
	for (const TPair<const FUnityPrefabRendererData*, FString>& Pair :
		 InstanceIdentities)
	{
		if (Pair.Key && Pair.Key->bSynthesizedFromModelPrefab &&
			!Pair.Value.IsEmpty())
		{
			CombinedModelCarrierIdentities.Add(Pair.Value);
		}
	}

	TMap<USkeletalMesh*, TSet<FString>> RequestedMeshInstances;
	for (FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer || !IsPreviewSkeletalRenderer(*Renderer) ||
			!HasSkeletalMeshSelectionIdentity(*Renderer) ||
			!InstanceIdentities.Contains(Renderer))
		{
			continue;
		}
		const FString& InstanceIdentity =
			InstanceIdentities.FindChecked(Renderer);
		if (!Renderer->bSynthesizedFromModelPrefab &&
			Renderer->bModelPrefabRendererSection &&
			CombinedModelCarrierIdentities.Contains(InstanceIdentity))
		{
			continue;
		}

		for (USkeletalMesh* SkeletalMesh :
			 GatherSkeletalMeshesForRenderer(Context, Renderer))
		{
			if (!SkeletalMesh ||
				RequestedMeshInstances.FindOrAdd(SkeletalMesh).Contains(
					InstanceIdentity))
			{
				continue;
			}
			RequestedMeshInstances.FindChecked(SkeletalMesh).Add(
				InstanceIdentity);

			FUnitySkeletalPrefabMaterialSlotRequest& Request =
				OutRequests.AddDefaulted_GetRef();
			Request.SkeletalMesh = SkeletalMesh;
			Request.bHasCompleteRendererInventory = true;
			Request.Renderers = GatherPreviewSkeletalRenderersForInstance(
				Context,
				Renderers,
				InstanceIdentities,
				Renderer,
				SkeletalMesh,
				&Request.bHasCompleteRendererInventory);
		}
	}
}

bool IsAnyPreviewSkeletalRendererVisible(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& InstanceRenderers,
	USkeletalMesh* SkeletalMesh,
	const FUnityPrefabRendererData* FallbackRenderer,
	bool bHasCompleteRendererInventory)
{
	if (Context.SerializedMeshMorphChannels.Contains(SkeletalMesh))
	{
		for (const auto* Renderer : InstanceRenderers)
		{
			if (Renderer && FindUnitySerializedSkeletalMesh(Context, *Renderer) == SkeletalMesh) { return Renderer->IsVisible(); }
		}
		return FallbackRenderer ? FallbackRenderer->IsVisible() : true;
	}

	auto ResolveBaselineVisibility = [&]()
	{
		bool bFoundBaselineRenderer = false;
		for (const FUnityPrefabRendererData* Renderer : InstanceRenderers)
		{
			if (!Renderer || Renderer->bSynthesizedFromModelPrefab ||
				!IsPreviewSkeletalRenderer(*Renderer))
			{
				continue;
			}

			EUnitySkeletalMeshFbxNodeMatch Match =
				EUnitySkeletalMeshFbxNodeMatch::Unresolved;
			if (Renderer->bModelPrefabRendererSection)
			{
				Match = MatchUnityModelRendererToSkeletalMeshFbxNode(
					Context,
					*Renderer,
					SkeletalMesh);
			}
			else
			{
				Match = MatchUnityMeshSubassetToSkeletalMeshFbxNode(
					Context,
					Renderer->Mesh.Guid,
					Renderer->Mesh.FileId,
					SkeletalMesh);
			}
			if (Match == EUnitySkeletalMeshFbxNodeMatch::NoMatch ||
				(Match == EUnitySkeletalMeshFbxNodeMatch::Unresolved &&
				 FindBestSkeletalMesh(Context, Renderer) != SkeletalMesh))
			{
				continue;
			}

			bFoundBaselineRenderer = true;
			const bool bBaselineVisible = Renderer->bHasBaselineRendererState
				? Renderer->bBaselineActive &&
					Renderer->bBaselineRendererEnabled
				: Renderer->IsVisible();
			if (bBaselineVisible)
			{
				return true;
			}
		}
		if (bFoundBaselineRenderer)
		{
			return false;
		}
		return FallbackRenderer
			? (FallbackRenderer->bHasBaselineRendererState
				? FallbackRenderer->bBaselineActive &&
					FallbackRenderer->bBaselineRendererEnabled
				: FallbackRenderer->IsVisible())
			: true;
	};

	bool bHasCombinedModelSection = false;
	for (FUnityPrefabRendererData* Renderer : InstanceRenderers)
	{
		bHasCombinedModelSection |= Renderer &&
			Renderer->bModelPrefabRendererSection;
	}

	FUnityCombinedModelPrefabPlacementState PlacementState;
	const EUnityCombinedModelPrefabPlacementResolution PlacementResolution =
		ResolveUnityCombinedModelPrefabPlacementState(
			Context,
			InstanceRenderers,
			FindUniqueSkeletalMeshSourceGuid(Context, SkeletalMesh),
			PlacementState);
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Ambiguous)
	{
		// Contradictory placement identities cannot authorize hiding the whole
		// component. Preserve the imported visibility in that fail-closed case.
		return true;
	}
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Unique)
	{
		if (PlacementState.Carrier &&
			PlacementState.Carrier->bHasResolvedFinalVisibility &&
			!PlacementState.Carrier->bActive)
		{
			// The placed ModelPrefab root (or one of its exact ancestors) is
			// inactive, so none of the UE products created from that placement can
			// be visible. This proof does not depend on per-renderer FBX section
			// provenance, which may legitimately be absent for a converted or
			// otherwise sectionless skeletal product.
			return false;
		}
		bool bFoundOwnedRenderer = false;
		bool bHasUnresolvedOwnedRenderer =
			!PlacementState.AmbiguousCanonicalRendererFileIds.IsEmpty();
		for (const FUnityPrefabObjectAliasData* Alias :
			 PlacementState.GetRendererAliases())
		{
			if (!Alias)
			{
				bHasUnresolvedOwnedRenderer = true;
				continue;
			}
			const EUnitySkeletalMeshFbxNodeMatch Match =
				MatchUnityModelRendererToSkeletalMeshFbxNode(
					Context,
					PlacementState.ModelGuid,
					Alias->CanonicalFileId,
					SkeletalMesh);
			if (Match == EUnitySkeletalMeshFbxNodeMatch::Unresolved)
			{
				bHasUnresolvedOwnedRenderer = true;
				continue;
			}
			if (Match == EUnitySkeletalMeshFbxNodeMatch::NoMatch)
			{
				continue;
			}

			bFoundOwnedRenderer = true;
			bool bVisible = false;
			if (!ResolveUnityPrefabAliasFinalVisibility(*Alias, bVisible))
			{
				bHasUnresolvedOwnedRenderer = true;
				continue;
			}
			if (bVisible)
			{
				return true;
			}
		}
		if (bFoundOwnedRenderer && !bHasUnresolvedOwnedRenderer)
		{
			// Hiding the whole component is safe only when every canonical
			// SkinnedMeshRenderer owned by this exact UE product has a resolved
			// final state and all of them are hidden.
			return false;
		}
		return ResolveBaselineVisibility();
	}
	if (!bHasCompleteRendererInventory)
	{
		// Preserve the pre-differential component visibility when an exact FBX
		// owner is missing. An unresolved Prefab write cannot make that baseline
		// disappear, but neither should it force a renderer that was already
		// inactive to become visible.
		return ResolveBaselineVisibility();
	}
	if (bHasCombinedModelSection)
	{
		// A section without its unique whole-model carrier, or a direct Renderer
		// is not evidence that the component is absent in Unity. Keep the
		// component visible and let only exact per-section differentials affect
		// its slots.
		return true;
	}

	bool bFoundMeshRenderer = false;
	for (FUnityPrefabRendererData* Renderer : InstanceRenderers)
	{
		if (!Renderer || Renderer->bSynthesizedFromModelPrefab ||
			Renderer->bModelPrefabRendererSection ||
			!IsPreviewSkeletalRenderer(*Renderer))
		{
			continue;
		}
		// GatherPreviewSkeletalRenderersForInstance() already proved the exact
		// Unity mesh-fileID -> uFBX mesh UID -> Interchange product relation.
		// Re-running the heuristic asset selector here can choose another product
		// and incorrectly hide this entire component.
		bFoundMeshRenderer = true;
		if (Renderer->IsVisible())
		{
			return true;
		}
	}
	return bFoundMeshRenderer ? false : (FallbackRenderer ? FallbackRenderer->IsVisible() : true);
}

bool IsAnyPreviewStaticRendererVisible(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& InstanceRenderers,
	UStaticMesh* StaticMesh,
	const FUnityPrefabRendererData* FallbackRenderer)
{
	bool bFoundMeshRenderer = false;
	for (FUnityPrefabRendererData* Renderer : InstanceRenderers)
	{
		if (!Renderer || Renderer->bSkinned || FindBestStaticMesh(Context, Renderer) != StaticMesh)
		{
			continue;
		}
		bFoundMeshRenderer = true;
		if (Renderer->IsVisible())
		{
			return true;
		}
	}
	return bFoundMeshRenderer ? false : (FallbackRenderer ? FallbackRenderer->IsVisible() : true);
}

}
