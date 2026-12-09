#include "UnityPrefabParser.h"
#include "UnityHierarchyState.h"

#include "UnityModelMetaParser.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityYamlPrimitives.h"
#include "Misc/Paths.h"

#include <initializer_list>

#include "UnityPrefabInternal.h"

bool IsUnityPrefabRendererSectionForPlacement(
	const FUnityPrefabRendererData& Candidate,
	const FUnityPrefabVariantData& Variant,
	const FUnityPrefabRendererData& BaseRenderer,
	const FString& ResultIdentity)
{
	if (Candidate.Source != Variant.Source ||
		Candidate.bSynthesizedFromModelPrefab !=
			BaseRenderer.bSynthesizedFromModelPrefab)
	{
		return false;
	}
	const FString LocalIdentity = MakeUnityPrefabInstanceSegment(
		Variant.Source ? Variant.Source->UnityGuid : FString(),
		Variant.PrefabInstanceFileId);
	if (Candidate.PrefabInstanceIdentity != ResultIdentity &&
		Candidate.PrefabInstanceIdentity != LocalIdentity)
	{
		return false;
	}

	return Candidate.CorrespondingSourceObject.FileId != 0 &&
		Candidate.CorrespondingSourceObject.FileId == BaseRenderer.UnityFileId &&
		(Candidate.CorrespondingSourceObject.Guid.IsEmpty() ||
		 Candidate.CorrespondingSourceObject.Guid.Equals(
			 Variant.SourcePrefabGuid,
			 ESearchCase::IgnoreCase));
}

void FindUnityPrefabRendererSectionsForPlacement(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabVariantData& Variant,
	const FUnityPrefabRendererData& BaseRenderer,
	const FString& ResultIdentity,
	int32 BaseRendererIndex,
	const TArray<int32>& CandidateIndices,
	const TSet<int32>& QuarantinedRendererIndices,
	TArray<int32>& OutMatchingIndices)
{
	OutMatchingIndices.Reset();
	for (const int32 CandidateIndex : CandidateIndices)
	{
		if (Context.PrefabRenderers.IsValidIndex(CandidateIndex) &&
			CandidateIndex != BaseRendererIndex &&
			!QuarantinedRendererIndices.Contains(CandidateIndex) &&
			!Context.PrefabRenderers[CandidateIndex].bSkinned &&
			IsUnityPrefabRendererSectionForPlacement(
				Context.PrefabRenderers[CandidateIndex],
				Variant,
				BaseRenderer,
				ResultIdentity))
		{
			OutMatchingIndices.Add(CandidateIndex);
		}
	}
}

void MergeUnityPrefabSerializedRendererSection(
	const FUnityPrefabRendererData& SerializedRenderer,
	FUnityPrefabRendererData& ExpandedRenderer)
{
	if (SerializedRenderer.Mesh.IsValid())
	{
		ExpandedRenderer.Mesh = SerializedRenderer.Mesh;
	}
	if (SerializedRenderer.bHasSerializedMaterials)
	{
		ExpandedRenderer.Materials = SerializedRenderer.Materials;
		ExpandedRenderer.SerializedMaterialIndices =
			SerializedRenderer.SerializedMaterialIndices;
		ExpandedRenderer.bHasSerializedMaterials = true;
	}
	else
	{
		for (const int32 MaterialIndex :
			 SerializedRenderer.SerializedMaterialIndices)
		{
			if (SerializedRenderer.Materials.IsValidIndex(MaterialIndex))
			{
				ApplyUnityPrefabMaterialOverride(
					ExpandedRenderer,
					MaterialIndex,
					SerializedRenderer.Materials[MaterialIndex]);
			}
		}
	}
	if (SerializedRenderer.bHasSerializedBlendShapeWeights)
	{
		ExpandedRenderer.BlendShapeWeights =
			SerializedRenderer.BlendShapeWeights;
		ExpandedRenderer.bHasSerializedBlendShapeWeights = true;
	}
	ExpandedRenderer.bModelPrefabRendererSection |=
		SerializedRenderer.bModelPrefabRendererSection;
	ExpandedRenderer.UnityFileId = SerializedRenderer.UnityFileId != 0
		? SerializedRenderer.UnityFileId
		: ExpandedRenderer.UnityFileId;
	ExpandedRenderer.GameObjectFileId = SerializedRenderer.GameObjectFileId != 0
		? SerializedRenderer.GameObjectFileId
		: ExpandedRenderer.GameObjectFileId;
	ExpandedRenderer.TransformFileId = SerializedRenderer.TransformFileId != 0
		? SerializedRenderer.TransformFileId
		: ExpandedRenderer.TransformFileId;
	if (!ExpandedRenderer.bSynthesizedFromModelPrefab &&
		SerializedRenderer.CorrespondingSourceObject.FileId != 0)
	{
		ExpandedRenderer.CorrespondingSourceObject =
			SerializedRenderer.CorrespondingSourceObject;
	}
	if (!SerializedRenderer.Name.IsEmpty())
	{
		ExpandedRenderer.Name = SerializedRenderer.Name;
	}
	if (!SerializedRenderer.RendererPath.IsEmpty())
	{
		ExpandedRenderer.RendererPath = SerializedRenderer.RendererPath;
	}
	for (const FString& TargetKey :
		 SerializedRenderer.RootAnimatorTargetKeys)
	{
		ExpandedRenderer.RootAnimatorTargetKeys.AddUnique(TargetKey);
	}
}

void ExpandPrefabVariants(FlilToonUnityPackageImportContext& Context)
{
	BuildUnityPrefabObjectAliasGraph(Context);

	// Parsed stripped Renderer rows are partial serialization evidence, not a
	// second inheritance graph. Keep only locally authored component prototypes
	// and whole-model carriers, then place those prototypes once in dependency
	// order. Effective active/material/morph state is applied later exclusively
	// from PrefabObjectAliases.
	TArray<FUnityPrefabRendererData> ParsedRenderers =
		MoveTemp(Context.PrefabRenderers);
	Context.PrefabRenderers.Reset();
	Context.PrefabRenderers.Reserve(ParsedRenderers.Num());

	TMap<FString, TArray<int32>> RendererIndicesBySourceAsset;
	for (FUnityPrefabRendererData& ParsedRenderer : ParsedRenderers)
	{
		if (!ParsedRenderer.Source)
		{
			continue;
		}
		if (ParsedRenderer.bSkinned &&
			(ParsedRenderer.bModelPrefabRendererSection ||
			 (!ParsedRenderer.bSynthesizedFromModelPrefab &&
			  ParsedRenderer.CorrespondingSourceObject.FileId != 0)))
		{
			continue;
		}
		if (ParsedRenderer.bSkinned &&
			!ParsedRenderer.bSynthesizedFromModelPrefab &&
			!ParsedRenderer.CanonicalSourceObject.IsValid() &&
			ParsedRenderer.UnityFileId != 0)
		{
			ParsedRenderer.CanonicalSourceObject.Guid =
				ParsedRenderer.Source->UnityGuid;
			ParsedRenderer.CanonicalSourceObject.FileId =
				ParsedRenderer.UnityFileId;
		}
		const int32 RendererIndex =
			Context.PrefabRenderers.Add(MoveTemp(ParsedRenderer));
		RendererIndicesBySourceAsset.FindOrAdd(
			Context.PrefabRenderers[RendererIndex].Source->UnityGuid.ToLower()).Add(
				RendererIndex);
	}

	auto MakeDirectRendererAliasKey = [](
		const FString& AssetGuid,
		int64 PrefabInstanceFileId,
		const FString& SourceGuid,
		int64 SourceFileId)
	{
		return AssetGuid.IsEmpty() || PrefabInstanceFileId == 0 ||
			SourceGuid.IsEmpty() || SourceFileId == 0
				? FString()
				: AssetGuid.ToLower() + TEXT("|") +
					LexToString(PrefabInstanceFileId) + TEXT("|") +
					SourceGuid.ToLower() + TEXT(":") +
					LexToString(SourceFileId);
	};
	TMap<FString, const FUnityPrefabObjectAliasData*> UniqueDirectRendererAliases;
	TSet<FString> AmbiguousDirectRendererAliases;
	for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.bAmbiguous || Alias.Kind != EUnityPrefabObjectKind::Renderer)
		{
			continue;
		}
		const FString Key = MakeDirectRendererAliasKey(
			Alias.AssetGuid,
			Alias.PrefabInstanceFileId,
			Alias.CorrespondingSourceObject.Guid,
			Alias.CorrespondingSourceObject.FileId);
		if (Key.IsEmpty() || AmbiguousDirectRendererAliases.Contains(Key))
		{
			continue;
		}
		if (UniqueDirectRendererAliases.Contains(Key))
		{
			UniqueDirectRendererAliases.Remove(Key);
			AmbiguousDirectRendererAliases.Add(Key);
		}
		else
		{
			UniqueDirectRendererAliases.Add(Key, &Alias);
		}
	}

	// Static Renderer inheritance is intentionally left on its existing path. The
	// alias-only reconstruction below is limited to SkeletalMesh components.
	for (const int32 VariantIndex : Context.PrefabVariantExpansionOrder)
	{
		if (!Context.PrefabVariants.IsValidIndex(VariantIndex))
		{
			continue;
		}
		const FUnityPrefabVariantData& Variant =
			Context.PrefabVariants[VariantIndex];
		if (!Variant.Source)
		{
			continue;
		}
		const TArray<int32>* IndexedSourceRenderers =
			RendererIndicesBySourceAsset.Find(
				Variant.SourcePrefabGuid.ToLower());
		if (!IndexedSourceRenderers)
		{
			continue;
		}
		const TArray<int32> SourceRendererIndices = *IndexedSourceRenderers;
		TArray<int32>& DestinationRendererIndices =
			RendererIndicesBySourceAsset.FindOrAdd(
				Variant.Source->UnityGuid.ToLower());
		const TArray<int32> SerializedDestinationRendererIndices =
			DestinationRendererIndices;
		TSet<int32> UnmergeableDestinationRendererIndices;
		TMap<int32, TArray<int32>> MatchesBySourceRenderer;
		TMap<int32, int32> SourceMatchCountByDestinationRenderer;

		for (const int32 RendererIndex : SourceRendererIndices)
		{
			if (!Context.PrefabRenderers.IsValidIndex(RendererIndex))
			{
				continue;
			}
			const FUnityPrefabRendererData& BaseRenderer =
				Context.PrefabRenderers[RendererIndex];
			if (BaseRenderer.bSkinned || !BaseRenderer.Source ||
				!BaseRenderer.Source->UnityGuid.Equals(
					Variant.SourcePrefabGuid,
					ESearchCase::IgnoreCase))
			{
				continue;
			}

			const FString ResultIdentity =
				AppendUnityPrefabInstanceIdentity(
					BaseRenderer.PrefabInstanceIdentity,
					Variant.Source->UnityGuid,
					Variant.PrefabInstanceFileId);
			TArray<int32>& MatchingIndices =
				MatchesBySourceRenderer.FindOrAdd(RendererIndex);
			FindUnityPrefabRendererSectionsForPlacement(
				Context,
				Variant,
				BaseRenderer,
				ResultIdentity,
				RendererIndex,
				SerializedDestinationRendererIndices,
				UnmergeableDestinationRendererIndices,
				MatchingIndices);
			for (const int32 MatchingIndex : MatchingIndices)
			{
				++SourceMatchCountByDestinationRenderer.FindOrAdd(
					MatchingIndex);
			}
		}

		for (const TPair<int32, TArray<int32>>& Pair :
			 MatchesBySourceRenderer)
		{
			for (const int32 MatchingIndex : Pair.Value)
			{
				if (Pair.Value.Num() != 1 ||
					SourceMatchCountByDestinationRenderer.FindRef(
						MatchingIndex) != 1)
				{
					UnmergeableDestinationRendererIndices.Add(
						MatchingIndex);
				}
			}
		}

		for (const int32 RendererIndex : SourceRendererIndices)
		{
			if (!Context.PrefabRenderers.IsValidIndex(RendererIndex))
			{
				continue;
			}
			const FUnityPrefabRendererData BaseRenderer =
				Context.PrefabRenderers[RendererIndex];
			if (BaseRenderer.bSkinned || !BaseRenderer.Source ||
				!BaseRenderer.Source->UnityGuid.Equals(
					Variant.SourcePrefabGuid,
					ESearchCase::IgnoreCase))
			{
				continue;
			}

			const FString ResultIdentity =
				AppendUnityPrefabInstanceIdentity(
					BaseRenderer.PrefabInstanceIdentity,
					Variant.Source->UnityGuid,
					Variant.PrefabInstanceFileId);
			int32 ExistingRendererIndex = INDEX_NONE;
			if (const TArray<int32>* MatchingIndices =
				MatchesBySourceRenderer.Find(RendererIndex);
				MatchingIndices && MatchingIndices->Num() == 1)
			{
				const int32 CandidateIndex = (*MatchingIndices)[0];
				if (SourceMatchCountByDestinationRenderer.FindRef(
						CandidateIndex) == 1 &&
					!UnmergeableDestinationRendererIndices.Contains(
						CandidateIndex))
				{
					ExistingRendererIndex = CandidateIndex;
				}
			}

			FUnityPrefabRendererData VariantRenderer = BaseRenderer;
			VariantRenderer.Source = Variant.Source;
			VariantRenderer.PrefabInstanceIdentity = ResultIdentity;
			if (BaseRenderer.UnityFileId != 0)
			{
				VariantRenderer.UnityFileId = MakeUnityPrefabComposedFileId(
					BaseRenderer.UnityFileId,
					Variant.PrefabInstanceFileId);
				VariantRenderer.CorrespondingSourceObject.Guid =
					Variant.SourcePrefabGuid;
				VariantRenderer.CorrespondingSourceObject.FileId =
					BaseRenderer.UnityFileId;
			}
			else if (VariantRenderer.CorrespondingSourceObject.FileId != 0 &&
				VariantRenderer.CorrespondingSourceObject.Guid.IsEmpty())
			{
				VariantRenderer.CorrespondingSourceObject.Guid =
					Variant.SourcePrefabGuid;
			}
			if (ExistingRendererIndex != INDEX_NONE)
			{
				MergeUnityPrefabSerializedRendererSection(
					Context.PrefabRenderers[ExistingRendererIndex],
					VariantRenderer);
			}
			if (Variant.bHasLocalRootAnimatorAvatar)
			{
				VariantRenderer.AnimatorAvatarGuid = Variant.AnimatorAvatarGuid;
				VariantRenderer.RootAnimatorComponentFileId =
					Variant.LocalRootAnimatorComponentFileId;
				VariantRenderer.RootAnimatorTargetKeys.Reset();
			}
			AddUnityPrefabTargetKey(
				VariantRenderer.RootAnimatorTargetKeys,
				Variant.Source->UnityGuid,
				VariantRenderer.RootAnimatorComponentFileId);
			VariantRenderer.Name = Variant.Name.IsEmpty()
				? VariantRenderer.Name
				: Variant.Name;
			if (VariantRenderer.RendererPath.IsEmpty())
			{
				VariantRenderer.RendererPath = VariantRenderer.Name;
			}
			VariantRenderer.Score += 5;
			ApplyUnityPrefabInstanceTransform(
				Variant,
				BaseRenderer,
				VariantRenderer);

			if (ExistingRendererIndex != INDEX_NONE)
			{
				Context.PrefabRenderers[ExistingRendererIndex] =
					MoveTemp(VariantRenderer);
			}
			else
			{
				const int32 AddedRendererIndex =
					Context.PrefabRenderers.Add(MoveTemp(VariantRenderer));
				DestinationRendererIndices.Add(AddedRendererIndex);
			}
		}
	}

	int32 UnresolvedRendererPlacementCount = 0;
	for (const int32 VariantIndex : Context.PrefabVariantExpansionOrder)
	{
		if (!Context.PrefabVariants.IsValidIndex(VariantIndex))
		{
			continue;
		}
		const FUnityPrefabVariantData& Variant =
			Context.PrefabVariants[VariantIndex];
		if (!Variant.Source)
		{
			continue;
		}
		const TArray<int32>* IndexedSourceRenderers =
			RendererIndicesBySourceAsset.Find(
				Variant.SourcePrefabGuid.ToLower());
		if (!IndexedSourceRenderers)
		{
			continue;
		}
		const TArray<int32> SourceRendererIndices = *IndexedSourceRenderers;
		TArray<int32>& DestinationRendererIndices =
			RendererIndicesBySourceAsset.FindOrAdd(
				Variant.Source->UnityGuid.ToLower());

		for (const int32 RendererIndex : SourceRendererIndices)
		{
			if (!Context.PrefabRenderers.IsValidIndex(RendererIndex))
			{
				continue;
			}
			const FUnityPrefabRendererData BaseRenderer =
				Context.PrefabRenderers[RendererIndex];
			if (!BaseRenderer.Source ||
				!BaseRenderer.Source->UnityGuid.Equals(
					Variant.SourcePrefabGuid,
					ESearchCase::IgnoreCase) ||
				!BaseRenderer.bSkinned)
			{
				continue;
			}

			FUnityPrefabRendererData VariantRenderer = BaseRenderer;
			VariantRenderer.Source = Variant.Source;
			VariantRenderer.PrefabInstanceIdentity =
				AppendUnityPrefabInstanceIdentity(
					BaseRenderer.PrefabInstanceIdentity,
					Variant.Source->UnityGuid,
					Variant.PrefabInstanceFileId);

			if (!VariantRenderer.bSynthesizedFromModelPrefab)
			{
				const FString AliasKey = MakeDirectRendererAliasKey(
					Variant.Source->UnityGuid,
					Variant.PrefabInstanceFileId,
					Variant.SourcePrefabGuid,
					BaseRenderer.UnityFileId);
				const FUnityPrefabObjectAliasData* const* AliasPtr =
					UniqueDirectRendererAliases.Find(AliasKey);
				const FUnityPrefabObjectAliasData* Alias =
					AliasPtr ? *AliasPtr : nullptr;
				const bool bAliasMatchesPlacement = Alias &&
					Alias->PrefabInstanceIdentity.Equals(
						VariantRenderer.PrefabInstanceIdentity,
						ESearchCase::IgnoreCase) &&
					(!BaseRenderer.CanonicalSourceObject.IsValid() ||
					 (Alias->CanonicalFileId ==
						BaseRenderer.CanonicalSourceObject.FileId &&
					  Alias->CanonicalGuid.Equals(
						  BaseRenderer.CanonicalSourceObject.Guid,
						  ESearchCase::IgnoreCase)));
				if (bAliasMatchesPlacement)
				{
					VariantRenderer.UnityFileId = Alias->LocalFileId;
					VariantRenderer.CanonicalSourceObject.Guid =
						Alias->CanonicalGuid;
					VariantRenderer.CanonicalSourceObject.FileId =
						Alias->CanonicalFileId;
				}
				else
				{
					VariantRenderer.UnityFileId =
						BaseRenderer.UnityFileId != 0
							? MakeUnityPrefabComposedFileId(
								BaseRenderer.UnityFileId,
								Variant.PrefabInstanceFileId)
							: 0;
					++UnresolvedRendererPlacementCount;
				}
				VariantRenderer.CorrespondingSourceObject.Guid =
					Variant.SourcePrefabGuid;
				VariantRenderer.CorrespondingSourceObject.FileId =
					BaseRenderer.UnityFileId;
			}

			if (Variant.bHasLocalRootAnimatorAvatar)
			{
				VariantRenderer.AnimatorAvatarGuid = Variant.AnimatorAvatarGuid;
				VariantRenderer.RootAnimatorComponentFileId =
					Variant.LocalRootAnimatorComponentFileId;
				VariantRenderer.RootAnimatorTargetKeys.Reset();
			}
			AddUnityPrefabTargetKey(
				VariantRenderer.RootAnimatorTargetKeys,
				Variant.Source->UnityGuid,
				VariantRenderer.RootAnimatorComponentFileId);
			VariantRenderer.Name = Variant.Name.IsEmpty()
				? VariantRenderer.Name
				: Variant.Name;
			if (VariantRenderer.RendererPath.IsEmpty())
			{
				VariantRenderer.RendererPath = VariantRenderer.Name;
			}
			VariantRenderer.Score += 5;
			ApplyUnityPrefabInstanceTransform(
				Variant,
				BaseRenderer,
				VariantRenderer);

			const int32 AddedRendererIndex =
				Context.PrefabRenderers.Add(MoveTemp(VariantRenderer));
			DestinationRendererIndices.Add(AddedRendererIndex);
		}
	}
	if (UnresolvedRendererPlacementCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityPrefabRendererPlacementUnresolved"),
			FString::Printf(
				TEXT("Preserved %d inherited Renderer components with canonical source state because their immediate stripped-object address was not unique; only their Prefab differences were skipped."),
				UnresolvedRendererPlacementCount),
			FString(),
			FString());
	}
	ApplyFinalUnityPrefabAliasStatesToRenderers(Context);
	ApplyUnityHierarchyStateToRenderers(Context);

	// Stripped renderer blocks are retained temporarily so expansion can merge
	// their local identities into inherited sections. Restore the parser's old
	// contract after expansion: unresolved empty placeholders are not importable.
	Context.PrefabRenderers.RemoveAll(
		[](const FUnityPrefabRendererData& Renderer)
		{
			const bool bHasCanonicalModelRendererIdentity =
				Renderer.CanonicalSourceObject.IsValid() &&
				Renderer.CanonicalSourceObject.FileId != 0 &&
				!Renderer.PrefabInstanceIdentity.IsEmpty();
			const bool bUnresolvedModelPrefabSection =
				Renderer.bModelPrefabRendererSection &&
				!Renderer.bSynthesizedFromModelPrefab &&
				!bHasCanonicalModelRendererIdentity &&
				(!Renderer.Mesh.IsValid() || Renderer.Mesh.FileId == 0);
			return bUnresolvedModelPrefabSection ||
				(!Renderer.Mesh.IsValid() && Renderer.Materials.Num() == 0);
		});
}
