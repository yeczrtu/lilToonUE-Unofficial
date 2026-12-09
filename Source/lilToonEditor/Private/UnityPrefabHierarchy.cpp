#include "UnityPrefabParser.h"

#include "UnityModelMetaParser.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityYamlPrimitives.h"
#include "Misc/Paths.h"

#include <initializer_list>

#include "UnityPrefabInternal.h"

void ResizeUnityPrefabMaterialArray(
	FUnityPrefabRendererData& Renderer,
	int32 ArraySize)
{
	ArraySize = FMath::Max(ArraySize, 0);
	const int32 PreviousSize = Renderer.Materials.Num();
	Renderer.Materials.SetNum(ArraySize);
	for (auto It = Renderer.SerializedMaterialIndices.CreateIterator(); It; ++It)
	{
		if (*It >= ArraySize)
		{
			It.RemoveCurrent();
		}
	}
	for (int32 Index = PreviousSize; Index < ArraySize; ++Index)
	{
		// A loaded Prefab override that only grows Array.size leaves the new
		// elements null; only the editor's SerializedProperty resize copies the
		// last element, and Unity then writes those copies as data entries.
		// Measured in Unity 2022.3.
		Renderer.Materials[Index] = FUnityObjectRefLite();
		Renderer.SerializedMaterialIndices.Add(Index);
	}
	Renderer.bHasSerializedMaterials = true;
}

void ResizeUnityPrefabBlendShapeArray(
	FUnityPrefabRendererData& Renderer,
	int32 ArraySize)
{
	ArraySize = FMath::Max(ArraySize, 0);
	const int32 PreviousSize = Renderer.BlendShapeWeights.Num();
	Renderer.BlendShapeWeights.SetNum(ArraySize);
	for (int32 Index = PreviousSize; Index < ArraySize; ++Index)
	{
		// Grown elements are 0, like every other size-only array growth
		// (measured in Unity 2022.3).
		Renderer.BlendShapeWeights[Index] = 0.0f;
	}
	Renderer.bHasSerializedBlendShapeWeights = true;
}

void ApplyUnityPrefabBlendShapeOverride(TArray<float>& Weights, int32 BlendShapeIndex, float Weight)
{
	if (BlendShapeIndex < 0)
	{
		return;
	}

	while (Weights.Num() <= BlendShapeIndex)
	{
		Weights.Add(0.0f);
	}
	Weights[BlendShapeIndex] = Weight;
}

FString MakeUnityPrefabAliasPlacementLookupKey(
	const FString& AssetGuid,
	const FString& PrefabInstanceIdentity)
{
	return AssetGuid.ToLower() + TEXT("|") + PrefabInstanceIdentity.ToLower();
}

bool IsUnityPrefabPlacementIdentityAncestorOf(
	const FString& AncestorIdentity,
	const FString& DescendantIdentity)
{
	if (AncestorIdentity.IsEmpty())
	{
		return true;
	}
	return DescendantIdentity.Equals(
			AncestorIdentity,
			ESearchCase::IgnoreCase) ||
		DescendantIdentity.EndsWith(
			TEXT(">") + AncestorIdentity,
			ESearchCase::IgnoreCase);
}

FString MakeUnityPrefabCanonicalObjectPlacementLookupKey(
	const FString& AssetGuid,
	const FUnityObjectRefLite& CanonicalObject,
	const FString& PrefabInstanceIdentity)
{
	const FString ObjectKey = MakeUnityPrefabTargetKey(CanonicalObject);
	if (AssetGuid.IsEmpty() || ObjectKey.IsEmpty())
	{
		return FString();
	}
	return AssetGuid.ToLower() + TEXT("|") +
		PrefabInstanceIdentity.ToLower() + TEXT("|") + ObjectKey.ToLower();
}

const FUnityPrefabObjectAliasData* ResolveUniqueUnityPrefabRendererAlias(
	const FUnityPrefabRendererData& Renderer,
	const TArray<const FUnityPrefabObjectAliasData*>& PlacementAliases)
{
	TArray<FString, TInlineAllocator<2>> SourceTargetKeys;
	auto AddSourceTargetKey = [&SourceTargetKeys](
		const FUnityObjectRefLite& SourceObject)
	{
		const FString TargetKey = MakeUnityPrefabTargetKey(SourceObject);
		if (!TargetKey.IsEmpty())
		{
			SourceTargetKeys.AddUnique(TargetKey);
		}
	};
	AddSourceTargetKey(Renderer.CanonicalSourceObject);
	AddSourceTargetKey(Renderer.CorrespondingSourceObject);

	TArray<const FUnityPrefabObjectAliasData*, TInlineAllocator<2>> Matches;
	for (const FUnityPrefabObjectAliasData* Alias : PlacementAliases)
	{
		if (!Alias || Alias->bAmbiguous ||
			Alias->Kind != EUnityPrefabObjectKind::Renderer)
		{
			continue;
		}
		for (const FString& SourceTargetKey : SourceTargetKeys)
		{
			if (Alias->TargetKeys.Contains(SourceTargetKey))
			{
				Matches.AddUnique(Alias);
				break;
			}
		}
	}
	if (!Matches.IsEmpty())
	{
		const FUnityPrefabObjectAliasData* Representative = Matches[0];
		for (int32 Index = 1; Index < Matches.Num(); ++Index)
		{
			const FUnityPrefabObjectAliasData* Candidate = Matches[Index];
			if (!Representative || !Candidate ||
				Representative->CanonicalFileId != Candidate->CanonicalFileId ||
				!Representative->CanonicalGuid.Equals(
					Candidate->CanonicalGuid,
					ESearchCase::IgnoreCase) ||
				!AreUnityPrefabRendererAliasesSemanticallyEquivalent(
					*Representative,
					*Candidate))
			{
				return nullptr;
			}
		}
		return Representative;
	}

	// Unity local fileIDs are scoped to one serialized asset. An inherited
	// renderer keeps its source fileID until it is bound to the alias graph, so a
	// numeric match alone can silently select an unrelated object in the outer
	// prefab. Admit the local address only when this exact object was explicitly
	// serialized in the renderer's current asset/placement.
	if (Renderer.UnityFileId == 0)
	{
		return nullptr;
	}
	for (const FUnityPrefabObjectAliasData* Alias : PlacementAliases)
	{
		if (!Alias || Alias->bAmbiguous ||
			Alias->Kind != EUnityPrefabObjectKind::Renderer ||
			!Alias->bExplicitSerializedMapping ||
			Alias->LocalFileId != Renderer.UnityFileId)
		{
			continue;
		}
		if (!Matches.IsEmpty() &&
			(Matches[0]->CanonicalFileId != Alias->CanonicalFileId ||
			 !Matches[0]->CanonicalGuid.Equals(
				 Alias->CanonicalGuid,
				 ESearchCase::IgnoreCase) ||
			 !AreUnityPrefabRendererAliasesSemanticallyEquivalent(
				 *Matches[0],
				 *Alias)))
		{
			return nullptr;
		}
		Matches.AddUnique(Alias);
	}
	return Matches.IsEmpty() ? nullptr : Matches[0];
}

const FUnityPrefabObjectAliasData* ResolveUniqueUnityPrefabAnimatorAlias(
	const FUnityPrefabRendererData& Renderer,
	const TArray<const FUnityPrefabObjectAliasData*>& AssetAliases)
{
	const FUnityPrefabObjectAliasData* Representative = nullptr;
	for (const FUnityPrefabObjectAliasData* Alias : AssetAliases)
	{
		if (!Alias || Alias->bAmbiguous ||
			Alias->Kind != EUnityPrefabObjectKind::Animator ||
			!Alias->bHasAnimatorAvatarOverride ||
			!IsUnityPrefabPlacementIdentityAncestorOf(
				Alias->PrefabInstanceIdentity,
				Renderer.PrefabInstanceIdentity))
		{
			continue;
		}
		bool bMatchesTarget = false;
		for (const FString& TargetKey : Alias->TargetKeys)
		{
			if (Renderer.RootAnimatorTargetKeys.Contains(TargetKey))
			{
				bMatchesTarget = true;
				break;
			}
		}
		if (!bMatchesTarget)
		{
			continue;
		}

		if (!Representative)
		{
			Representative = Alias;
			continue;
		}
		if (Representative->CanonicalFileId != Alias->CanonicalFileId ||
			!Representative->CanonicalGuid.Equals(
				Alias->CanonicalGuid,
				ESearchCase::IgnoreCase) ||
			!Representative->AnimatorAvatarGuid.Equals(
				Alias->AnimatorAvatarGuid,
				ESearchCase::IgnoreCase))
		{
			return nullptr;
		}
	}
	return Representative;
}

void ApplyFinalUnityPrefabAliasStatesToRenderers(
	FlilToonUnityPackageImportContext& Context)
{
	TMap<FString, TArray<const FUnityPrefabObjectAliasData*>> AliasesByPlacement;
	TMap<FString, TArray<const FUnityPrefabObjectAliasData*>> AliasesByAsset;
	TMap<FString, const FUnityPrefabObjectAliasData*> GameObjectsByPlacement;
	TSet<FString> AmbiguousGameObjectPlacements;
	for (FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		Alias.bHasResolvedHierarchyActive = false;
		Alias.bHierarchyActive = true;
		Alias.bHierarchyHasPrefabActiveOverride = false;
		if (Alias.bAmbiguous)
		{
			continue;
		}

		AliasesByAsset.FindOrAdd(Alias.AssetGuid.ToLower()).Add(&Alias);
		AliasesByPlacement.FindOrAdd(
			MakeUnityPrefabAliasPlacementLookupKey(
				Alias.AssetGuid,
				Alias.PrefabInstanceIdentity)).Add(&Alias);
		if (Alias.Kind != EUnityPrefabObjectKind::GameObject ||
			!Alias.CanonicalGameObject.IsValid())
		{
			continue;
		}

		const FString GameObjectPlacementKey =
			MakeUnityPrefabCanonicalObjectPlacementLookupKey(
				Alias.AssetGuid,
				Alias.CanonicalGameObject,
				Alias.PrefabInstanceIdentity);
		if (GameObjectPlacementKey.IsEmpty())
		{
			continue;
		}
		if (const FUnityPrefabObjectAliasData* const* Existing =
			GameObjectsByPlacement.Find(GameObjectPlacementKey))
		{
			const bool bSameParent = *Existing &&
				(*Existing)->bCanonicalParentResolved ==
					Alias.bCanonicalParentResolved &&
				(*Existing)->CanonicalParentGameObject.FileId ==
					Alias.CanonicalParentGameObject.FileId &&
				(*Existing)->CanonicalParentGameObject.Guid.Equals(
					Alias.CanonicalParentGameObject.Guid,
					ESearchCase::IgnoreCase) &&
				(*Existing)->CanonicalParentPrefabInstanceIdentity.Equals(
					Alias.CanonicalParentPrefabInstanceIdentity,
					ESearchCase::IgnoreCase);
			const bool bSameFinalActiveState = *Existing &&
				(*Existing)->bActive == Alias.bActive &&
				(*Existing)->bHasActiveOverride == Alias.bHasActiveOverride &&
				(*Existing)->bHasPrefabActiveOverride ==
					Alias.bHasPrefabActiveOverride;
			if (!bSameParent || !bSameFinalActiveState)
			{
				GameObjectsByPlacement.Remove(GameObjectPlacementKey);
				AmbiguousGameObjectPlacements.Add(GameObjectPlacementKey);
			}
		}
		else if (!AmbiguousGameObjectPlacements.Contains(GameObjectPlacementKey))
		{
			GameObjectsByPlacement.Add(GameObjectPlacementKey, &Alias);
		}
	}

	auto ResolveHierarchyActive = [
		&GameObjectsByPlacement,
		&AmbiguousGameObjectPlacements](
			const FUnityPrefabObjectAliasData& OwningObject,
			bool& bOutActive,
			bool& bOutHasPrefabActiveOverride) -> bool
	{
		if (!OwningObject.CanonicalGameObject.IsValid())
		{
			return false;
		}

		bOutActive = true;
		bOutHasPrefabActiveOverride = false;
		FUnityObjectRefLite CurrentGameObject = OwningObject.CanonicalGameObject;
		FString CurrentIdentity = OwningObject.PrefabInstanceIdentity;
		TSet<FString> VisitedGameObjects;
		while (CurrentGameObject.IsValid())
		{
			const FString PlacementKey =
				MakeUnityPrefabCanonicalObjectPlacementLookupKey(
					OwningObject.AssetGuid,
					CurrentGameObject,
					CurrentIdentity);
			if (PlacementKey.IsEmpty() ||
				VisitedGameObjects.Contains(PlacementKey) ||
				AmbiguousGameObjectPlacements.Contains(PlacementKey))
			{
				return false;
			}
			VisitedGameObjects.Add(PlacementKey);

			const FUnityPrefabObjectAliasData* const* GameObjectAlias =
				GameObjectsByPlacement.Find(PlacementKey);
			if (!GameObjectAlias || !*GameObjectAlias)
			{
				return false;
			}
			bOutHasPrefabActiveOverride |=
				(*GameObjectAlias)->bHasPrefabActiveOverride;
			bOutActive &= (*GameObjectAlias)->bActive;
			if (!bOutActive)
			{
				// Inactive is definitive even if a more distant ancestor is not
				// present in the package; no ancestor can reactivate this object.
				return true;
			}
			if (!(*GameObjectAlias)->bCanonicalParentResolved)
			{
				// Conversely, active=true is not enough to prove visibility when
				// the parent is unknown.
				return false;
			}
			CurrentGameObject = (*GameObjectAlias)->CanonicalParentGameObject;
			CurrentIdentity =
				(*GameObjectAlias)->CanonicalParentPrefabInstanceIdentity;
		}
		return true;
	};

	// activeInHierarchy is part of the canonical effective object state. Resolve
	// it once here and let every consumer read the same result; projecting it into
	// independently filtered Renderer rows can otherwise lose a valid outer
	// Prefab override.
	for (FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.bAmbiguous || !Alias.CanonicalGameObject.IsValid())
		{
			continue;
		}
		Alias.bHasResolvedHierarchyActive = ResolveHierarchyActive(
			Alias,
			Alias.bHierarchyActive,
			Alias.bHierarchyHasPrefabActiveOverride);
	}

	for (FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		// Keep baseline Renderer state immutable. Consumers first reproduce the
		// pre-alias material result from this snapshot, then apply only exact
		// canonical-object differences from the fields below.
		Renderer.BaselineMaterials = Renderer.Materials;
		Renderer.BaselineBlendShapeWeights = Renderer.BlendShapeWeights;
		Renderer.bHasBaselineRendererState = true;
		Renderer.bBaselineActive = Renderer.bActive;
		Renderer.bBaselineRendererEnabled = Renderer.bRendererEnabled;
		Renderer.bHasResolvedFinalVisibility = false;
		Renderer.EffectiveMaterialOverrides.Reset();
		Renderer.EffectiveMaterialCopiedSourceIndices.Reset();
		Renderer.bHasEffectiveMaterialArraySizeOverride = false;
		Renderer.EffectiveMaterialArraySizeOverride = 0;
		if (!Renderer.Source)
		{
			continue;
		}

		// A Unity ModelPrefab can become one combined SkeletalMesh in Unreal. Its
		// per-renderer morph and Animator values therefore cannot be applied while
		// individual prefab levels are expanded. Apply the one canonical effective
		// state for this exact placement after dependency expansion has completed.
		const bool bCombinedModelRenderer =
			Renderer.bSynthesizedFromModelPrefab &&
			!Renderer.Mesh.Guid.IsEmpty() &&
			!Renderer.PrefabInstanceIdentity.IsEmpty();
		if (bCombinedModelRenderer)
		{
			// Only a source-model root may control the whole combined component.
			// Descendant active/enabled changes are applied to exact FBX-node slots
			// by the material resolver and must not hide the entire mesh.
			const TArray<const FUnityPrefabObjectAliasData*>* AssetAliases =
				AliasesByAsset.Find(Renderer.Source->UnityGuid.ToLower());
			bool bFoundModelRoot = false;
			bool bAllModelRootsResolved = true;
			bool bAnyModelRootActive = false;
			if (AssetAliases)
			{
				for (const FUnityPrefabObjectAliasData* AliasPtr : *AssetAliases)
				{
					if (!AliasPtr || AliasPtr->Kind != EUnityPrefabObjectKind::GameObject ||
						!AliasPtr->CanonicalGuid.Equals(
							Renderer.Mesh.Guid,
							ESearchCase::IgnoreCase) ||
						!AliasPtr->PrefabInstanceIdentity.Equals(
							Renderer.PrefabInstanceIdentity,
							ESearchCase::IgnoreCase) ||
						!AliasPtr->bCanonicalParentResolved)
					{
						continue;
					}
					const bool bInternalModelParent =
						AliasPtr->CanonicalParentGameObject.IsValid() &&
						AliasPtr->CanonicalParentGameObject.Guid.Equals(
							Renderer.Mesh.Guid,
							ESearchCase::IgnoreCase) &&
						AliasPtr->CanonicalParentPrefabInstanceIdentity.Equals(
							AliasPtr->PrefabInstanceIdentity,
							ESearchCase::IgnoreCase);
					if (bInternalModelParent)
					{
						continue;
					}

					bFoundModelRoot = true;
					if (!AliasPtr->bHasResolvedHierarchyActive)
					{
						bAllModelRootsResolved = false;
						break;
					}
					bAnyModelRootActive |= AliasPtr->bHierarchyActive;
				}
			}
			if (bFoundModelRoot && bAllModelRootsResolved)
			{
				Renderer.bActive = bAnyModelRootActive;
				Renderer.bHasResolvedFinalVisibility = true;
			}

			if (AssetAliases)
			{
				if (const FUnityPrefabObjectAliasData* AnimatorAlias =
					ResolveUniqueUnityPrefabAnimatorAlias(
						Renderer,
						*AssetAliases))
				{
					Renderer.AnimatorAvatarGuid =
						AnimatorAlias->AnimatorAvatarGuid;
				}
			}

			// This row represents the whole imported FBX and has no serialized
			// Renderer-component identity. Per-node enabled/material/active state is
			// consumed by the exact ModelPrefab slot resolver, so it must never fall
			// through to ordinary Renderer matching by a coincidentally equal fileID.
			continue;
		}

		const TArray<const FUnityPrefabObjectAliasData*>* PlacementAliases =
			AliasesByPlacement.Find(
				MakeUnityPrefabAliasPlacementLookupKey(
					Renderer.Source->UnityGuid,
					Renderer.PrefabInstanceIdentity));
		if (!PlacementAliases)
		{
			continue;
		}

		if (const FUnityPrefabObjectAliasData* RendererAlias =
			ResolveUniqueUnityPrefabRendererAlias(
				Renderer,
				*PlacementAliases))
		{
			const FUnityPrefabObjectAliasData& Alias = *RendererAlias;
			const TArray<FUnityObjectRefLite> InheritedMaterials =
				Renderer.Materials;
			Renderer.UnityFileId = Alias.LocalFileId;
			Renderer.CanonicalSourceObject.Guid = Alias.CanonicalGuid;
			Renderer.CanonicalSourceObject.FileId = Alias.CanonicalFileId;
			if (Renderer.bModelPrefabRendererSection &&
				Renderer.Mesh.Guid.IsEmpty() &&
				IsUnityModelSourceGuidForPrefabSynthesis(
					Context,
					Alias.CanonicalGuid))
			{
				// A stripped ModelPrefab Renderer has no serialized m_Mesh, but its
				// canonical component belongs to the exact imported FBX. Carry only
				// that proven model GUID; the Renderer component fileID must never be
				// repurposed as a mesh-subasset fileID.
				Renderer.Mesh.Guid = Alias.CanonicalGuid;
				Renderer.Mesh.Type = 3;
			}
			Renderer.bRendererEnabled = Alias.bRendererEnabled;
			Renderer.EffectiveMaterialCopiedSourceIndices =
				Alias.MaterialCopiedSourceIndices;
			if (Alias.bHasMaterialArraySizeOverride)
			{
				Renderer.bHasEffectiveMaterialArraySizeOverride = true;
				Renderer.EffectiveMaterialArraySizeOverride =
					Alias.MaterialArraySizeOverride;
				if (!Renderer.bModelPrefabRendererSection)
				{
					ResizeUnityPrefabMaterialArray(
						Renderer,
						Alias.MaterialArraySizeOverride);
				}
			}
			if (!Renderer.bModelPrefabRendererSection)
			{
				for (const TPair<int32, int32>& Pair :
					 Alias.MaterialCopiedSourceIndices)
				{
					if (!Renderer.Materials.IsValidIndex(Pair.Key) ||
						!InheritedMaterials.IsValidIndex(Pair.Value))
					{
						continue;
					}
					Renderer.Materials[Pair.Key] =
						InheritedMaterials[Pair.Value];
					Renderer.SerializedMaterialIndices.Add(Pair.Key);
				}
			}
			if (Alias.bHasBlendShapeArraySizeOverride)
			{
				ResizeUnityPrefabBlendShapeArray(
					Renderer,
					Alias.BlendShapeArraySizeOverride);
			}
			for (const TPair<int32, FUnityObjectRefLite>& Pair : Alias.MaterialOverrides)
			{
				Renderer.EffectiveMaterialOverrides.Add(Pair.Key, Pair.Value);
				if (!Renderer.bModelPrefabRendererSection)
				{
					ApplyUnityPrefabMaterialOverride(Renderer, Pair.Key, Pair.Value);
				}
			}
			for (const TPair<int32, float>& Pair : Alias.BlendShapeOverrides)
			{
				ApplyUnityPrefabBlendShapeOverride(
					Renderer.BlendShapeWeights,
					Pair.Key,
					Pair.Value);
			}

			if (Alias.bHasResolvedHierarchyActive)
			{
				Renderer.bActive = Alias.bHierarchyActive;
				Renderer.bHasResolvedFinalVisibility = true;
			}
			else if (!Alias.bRendererEnabled)
			{
				// Renderer.enabled=false is definitive without a complete parent
				// chain; an unknown ancestor cannot make the Renderer visible.
				Renderer.bHasResolvedFinalVisibility = true;
			}
		}

		const TArray<const FUnityPrefabObjectAliasData*>* AssetAliases =
			AliasesByAsset.Find(Renderer.Source->UnityGuid.ToLower());
		if (AssetAliases)
		{
			if (const FUnityPrefabObjectAliasData* AnimatorAlias =
				ResolveUniqueUnityPrefabAnimatorAlias(Renderer, *AssetAliases))
			{
				Renderer.AnimatorAvatarGuid = AnimatorAlias->AnimatorAvatarGuid;
			}
		}
	}

}
