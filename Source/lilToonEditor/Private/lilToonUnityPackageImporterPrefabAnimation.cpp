#include "lilToonUnityPackageImporterInternal.h"
#include "UnityAnimationSequenceBuilder.h"
#include "UnityFbxAnimationImporter.h"
#include "UnityAnimationCurves.h"
#include "UnityAnimationReferenceResolver.h"
#include "UnityAnimatorImportData.h"
#include "UnityStatePresetBuilder.h"
#include "lilToonUnityStatePreset.h"
#include "lilToonUnityAnimationImportData.h"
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
#include "Misc/ScopeExit.h"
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
TArray<USkeletalMesh*> GatherAnimationSkeletalMeshCandidates(FlilToonUnityPackageImportContext& Context)
{
	TArray<USkeletalMesh*> Candidates;
	TSet<USkeleton*> AddedSkeletons;
	auto AddCandidate = [&Candidates, &AddedSkeletons](USkeletalMesh* SkeletalMesh)
	{
		USkeleton* Skeleton = SkeletalMesh ? SkeletalMesh->GetSkeleton() : nullptr;
		if (Skeleton && !AddedSkeletons.Contains(Skeleton))
		{
			AddedSkeletons.Add(Skeleton);
			Candidates.Add(SkeletalMesh);
		}
	};
	auto AddRendererCandidate = [&Context, &AddCandidate](FUnityPrefabRendererData* Renderer)
	{
		for (USkeletalMesh* SkeletalMesh :
			GatherSkeletalMeshesForRenderer(Context, Renderer))
		{
			AddCandidate(SkeletalMesh);
		}
	};

	// A standalone Unity .anim has no serialized Avatar reference. Its only safe
	// package-level targets are the avatars that coexist with the primary renderer
	// in the same prefab. Alternative prefab/color/outfit assets and loose model
	// imports must not turn every clip into an ambiguous cross-avatar match.
	TArray<FUnityPrefabRendererData*> AllRenderers;
	AllRenderers.Reserve(Context.PrefabRenderers.Num());
	for (FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		AllRenderers.Add(&Renderer);
	}
	FUnityPrefabRendererData* PrimaryRenderer = FindBestRenderer(Context);
	if (!PrimaryRenderer || !IsPreviewSkeletalRenderer(*PrimaryRenderer) ||
		GatherSkeletalMeshesForRenderer(Context, PrimaryRenderer).IsEmpty())
	{
		PrimaryRenderer = FindPrimaryRendererForPrefab(Context, AllRenderers);
	}
	if (!PrimaryRenderer)
	{
		const bool bHasSkinnedPrefabEvidence = Context.PrefabRenderers.ContainsByPredicate(
			[](const FUnityPrefabRendererData& Renderer)
			{
				return Renderer.bSkinned;
			});
		if (!bHasSkinnedPrefabEvidence)
		{
			// Packages containing loose FBX + .anim assets have no prefab evidence.
			// Preserve every distinct imported Skeleton and let per-clip compatibility
			// reject genuinely ambiguous multi-avatar packages.
			for (TPair<FString, TArray<USkeletalMesh*>>& Pair : Context.SkeletalMeshesByGuid)
			{
				for (USkeletalMesh* SkeletalMesh : Pair.Value)
				{
					AddCandidate(SkeletalMesh);
				}
			}
		}
		return Candidates;
	}

	auto GetAvatarPlacementIdentity = [](const FUnityPrefabRendererData& Renderer)
	{
		if (Renderer.RootAnimatorComponentFileId == 0)
		{
			return FString();
		}
		return FString::Printf(
			TEXT("root-animator:%lld|prefab-instance:%s"),
			Renderer.RootAnimatorComponentFileId,
			*Renderer.PrefabInstanceIdentity.ToLower());
	};

	const FString PrimaryPlacementIdentity = GetAvatarPlacementIdentity(*PrimaryRenderer);
	if (PrimaryPlacementIdentity.IsEmpty())
	{
		// Without a serialized root Animator, another renderer is not evidence of
		// another Avatar. Keep the historical package primary as the sole target.
		AddRendererCandidate(PrimaryRenderer);
		return Candidates;
	}

	TMap<FString, TArray<FUnityPrefabRendererData*>> RenderersByPlacement;
	for (FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (Renderer.Source != PrimaryRenderer->Source || !Renderer.bSkinned)
		{
			continue;
		}

		const FString PlacementIdentity = GetAvatarPlacementIdentity(Renderer);
		if (!PlacementIdentity.IsEmpty())
		{
			RenderersByPlacement.FindOrAdd(PlacementIdentity).Add(&Renderer);
		}
	}
	auto AddAnimationPlacementCandidates = [&Context, &AddRendererCandidate](
		const TArray<FUnityPrefabRendererData*>& Renderers)
	{
		TArray<FUnityPrefabRendererData*> AvatarRenderers;
		for (FUnityPrefabRendererData* Renderer : Renderers)
		{
			if (Renderer && !Renderer->AnimatorAvatarGuid.IsEmpty() &&
				Renderer->Mesh.Guid.Equals(Renderer->AnimatorAvatarGuid, ESearchCase::IgnoreCase))
			{
				AvatarRenderers.Add(Renderer);
			}
		}
		if (!AvatarRenderers.IsEmpty())
		{
			AddRendererCandidate(FindPrimaryRendererForPrefab(Context, AvatarRenderers));
			return;
		}

		// Copy From Other Avatar can reference an external Avatar GUID that is not
		// any renderer mesh GUID in this package. Without an authoritative body
		// match, retain every distinct Skeleton in the placement and let the clip's
		// own curves select one rather than collapsing to a visible accessory.
		for (FUnityPrefabRendererData* Renderer : Renderers)
		{
			AddRendererCandidate(Renderer);
		}
	};

	if (TArray<FUnityPrefabRendererData*>* PrimaryGroup = RenderersByPlacement.Find(PrimaryPlacementIdentity))
	{
		AddAnimationPlacementCandidates(*PrimaryGroup);
	}
	else
	{
		AddRendererCandidate(PrimaryRenderer);
	}

	TArray<FString> PlacementIdentities;
	RenderersByPlacement.GetKeys(PlacementIdentities);
	PlacementIdentities.Sort();
	for (const FString& PlacementIdentity : PlacementIdentities)
	{
		if (PlacementIdentity == PrimaryPlacementIdentity)
		{
			continue;
		}
		AddAnimationPlacementCandidates(RenderersByPlacement.FindChecked(PlacementIdentity));
	}
	return Candidates;
}

int32 FindUniqueBestAnimationCompatibilityIndex(
	const TArray<FUnityAnimationTargetCompatibility>& Compatibilities,
	bool& bOutAmbiguous)
{
	bOutAmbiguous = false;
	if (Compatibilities.IsEmpty())
	{
		return INDEX_NONE;
	}
	if (Compatibilities.Num() == 1)
	{
		return 0;
	}

	// Morph and transform evidence have different semantics; neither axis is an
	// authoritative tie-break for a standalone .anim asset. Select a candidate
	// only when it is no worse on both axes and strictly better on at least one
	// axis than every alternative. Cross-axis tradeoffs and exact ties are unsafe.
	for (int32 CandidateIndex = 0; CandidateIndex < Compatibilities.Num(); ++CandidateIndex)
	{
		const FUnityAnimationTargetCompatibility& Candidate = Compatibilities[CandidateIndex];
		bool bDominatesEveryAlternative = true;
		for (int32 OtherIndex = 0; OtherIndex < Compatibilities.Num(); ++OtherIndex)
		{
			if (OtherIndex == CandidateIndex)
			{
				continue;
			}

			const FUnityAnimationTargetCompatibility& Other = Compatibilities[OtherIndex];
			const bool bNoWorseOnEitherAxis =
				Candidate.ResolvedMorphCurveCount >= Other.ResolvedMorphCurveCount &&
				Candidate.ResolvedTransformCurveCount >= Other.ResolvedTransformCurveCount;
			const bool bStrictlyBetterOnAtLeastOneAxis =
				Candidate.ResolvedMorphCurveCount > Other.ResolvedMorphCurveCount ||
				Candidate.ResolvedTransformCurveCount > Other.ResolvedTransformCurveCount;
			if (!bNoWorseOnEitherAxis || !bStrictlyBetterOnAtLeastOneAxis)
			{
				bDominatesEveryAlternative = false;
				break;
			}
		}

		if (bDominatesEveryAlternative)
		{
			return CandidateIndex;
		}
	}

	bOutAmbiguous = true;
	return INDEX_NONE;
}

struct FUnityAnimationTargetSelection
{
	USkeletalMesh* PreviewMesh = nullptr;
	FUnityAnimationTargetCompatibility Compatibility;
	bool bAmbiguous = false;
};

FUnityAnimationTargetSelection SelectAnimationSkeletalMeshForClip(
	FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip,
	const TArray<USkeletalMesh*>& Candidates)
{
	FUnityAnimationTargetSelection Selection;
	if (Candidates.IsEmpty())
	{
		return Selection;
	}
	if (Candidates.Num() == 1)
	{
		Selection.PreviewMesh = Candidates[0];
		Selection.Compatibility = EvaluateUnityAnimationTargetCompatibility(Context, Clip, Candidates[0]);
		return Selection;
	}

	TArray<FUnityAnimationTargetCompatibility> Compatibilities;
	Compatibilities.Reserve(Candidates.Num());
	for (USkeletalMesh* Candidate : Candidates)
	{
		Compatibilities.Add(EvaluateUnityAnimationTargetCompatibility(Context, Clip, Candidate));
	}

	const int32 BestIndex = FindUniqueBestAnimationCompatibilityIndex(Compatibilities, Selection.bAmbiguous);
	if (BestIndex != INDEX_NONE && Compatibilities[BestIndex].HasResolvedCurves())
	{
		Selection.PreviewMesh = Candidates[BestIndex];
		Selection.Compatibility = Compatibilities[BestIndex];
	}
	else
	{
		// A standalone Unity .anim asset carries no authoritative Avatar binding.
		// With multiple skeletons, zero curve evidence is ambiguous even if array
		// order happens to be stable; never bind it to an unrelated avatar.
		Selection.bAmbiguous = true;
	}
	return Selection;
}

void AddAnimationSummary(
	FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip,
	UAnimationAsset* AnimSequence,
	int32 UnresolvedMorphCount)
{
	if (!Context.Report)
	{
		return;
	}

	FlilToonUnityPackageAnimationSummary& Summary = Context.Report->AnimationSummaries.AddDefaulted_GetRef();
	Summary.UnityClipName = Clip.Name;
	Summary.UnityFileId = Clip.FileId;
	Summary.ConversionKind = AnimSequence ? TEXT("AnimSequence") : TEXT("Unresolved");
	const auto* ImportData = AnimSequence ? Cast<UlilToonUnityAnimationImportData>(AnimSequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())) : nullptr;
	Summary.ClassificationReason = ImportData && ImportData->bConstantPose
		? TEXT("Constant pose stored in standard AnimSequence with the original playback duration.")
		: AnimSequence ? TEXT("Standard AnimSequence with authored tracks and curves.") : TEXT("No receiving animation could be generated.");
	Summary.UnresolvedBindings = Clip.ParseWarnings;
	if (Clip.bHasEvents) { Summary.UnresolvedBindings.AddUnique(TEXT("Animation events are preserved in source metadata but not converted.")); }
	Summary.UnityGuid = Clip.Source ? Clip.Source->UnityGuid : FString();
	Summary.UnityPath = Clip.Source ? Clip.Source->UnityPath : FString();
	if (AnimSequence)
	{
		Summary.UEAssetPath = FSoftObjectPath(AnimSequence);
		Summary.GeneratedAssetPaths.Add(Summary.UEAssetPath);
		Summary.TargetSkeleton = FSoftObjectPath(AnimSequence->GetSkeleton());
	}
	Summary.SampleRate = Clip.SampleRate;
	Summary.LengthSeconds = Clip.LengthSeconds;
	Summary.bLoopTime = Clip.bLoopTime;
	Summary.MorphCurveCount = Clip.MorphCurves.Num();
	Summary.TransformCurveCount = Clip.TransformCurvesByPath.Num();
	Summary.HumanoidCurveCount = Clip.HumanoidCurvesByAttribute.Num();
	Summary.SkippedCurveCount = Clip.SkippedCurveCount;
	Summary.UnresolvedMorphCount = UnresolvedMorphCount;
}

bool ImportUnityAnimationClipAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	if (!Context.Options.bImportUnityAnimationClips)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportSkipUnityAnimationClipsByOption", "Skipping Unity AnimationClip conversion"));
	}

	if (!PrepareUnityFbxAnimationClips(Context)) { return false; }
	if (Context.UnityAnimationClips.Num() == 0)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoUnityAnimationClips", "No Unity AnimationClips to convert"));
	}

	// Loose FBX + clips need the same authoritative source inventory as Prefabs.
	for (const auto& Pair : Context.SkeletalMeshesByGuid)
	{
		if (const auto* Entry = Context.EntriesByGuid.FindRef(Pair.Key)) { PopulateUnityFbxModelObjectNames(Context, *Entry); }
		FindOrBuildUnityFbxMorphTargetMap(Context, Pair.Key);
	}
	const TArray<USkeletalMesh*> AnimationMeshCandidates = GatherAnimationSkeletalMeshCandidates(Context);
	if (!Context.AnimationReferenceResolver) { Context.AnimationReferenceResolver = MakeShared<FUnityAnimationReferenceResolver>(Context); }
	const auto& ReferenceResolver = *Context.AnimationReferenceResolver;
	const float WorkPerClip = WorkBudget / static_cast<float>(Context.UnityAnimationClips.Num());
	FUnityImportStepTotal StateTotal(TEXT("AnimationClips.StatePreset"));
	FUnityImportStepTotal SequenceTotal(TEXT("AnimationClips.Sequence"));
	// Registering a sequence gathers its registry tags, which wait for its compression.
	// Register after the loop, so compression runs while the next clips convert.
	TArray<TWeakObjectPtr<UAnimationAsset>> CreatedSequences;
	ON_SCOPE_EXIT
	{
		FUnityImportStepTimer Timer(TEXT("AnimationClips.Register"));
		for (const TWeakObjectPtr<UAnimationAsset>& Sequence : CreatedSequences)
		{
			if (UAnimationAsset* Asset = Sequence.Get()) { FAssetRegistryModule::AssetCreated(Asset); }
		}
	};
	for (int32 ClipIndex = 0; ClipIndex < Context.UnityAnimationClips.Num(); ++ClipIndex)
	{
		const FUnityAnimationClipData& Clip = Context.UnityAnimationClips[ClipIndex];
		if (!EnterProgress(WorkPerClip, FText::Format(
			NSLOCTEXT("lilToonUE", "UnityPackageImportAnimationClipItem", "Converting clip {0}/{1}: {2}"),
			FText::AsNumber(ClipIndex + 1), FText::AsNumber(Context.UnityAnimationClips.Num()), FText::FromString(Clip.Name)))) { return false; }

		TArray<FString> StateUnresolved;
		const auto References = ReferenceResolver.Resolve(Clip);
		TArray<USkeletalMesh*> Targets;
		TSet<USkeleton*> Added;
		for (const FString& Guid : References.ModelGuids)
		{
			if (const auto* Meshes = Context.SkeletalMeshesByGuid.Find(Guid))
			{
				for (USkeletalMesh* Mesh : *Meshes)
				{
					if (Mesh && Mesh->GetSkeleton() && !Added.Contains(Mesh->GetSkeleton()))
					{
						Added.Add(Mesh->GetSkeleton()); Targets.Add(Mesh);
					}
				}
			}
		}
		if (Targets.IsEmpty() && References.ModelGuids.IsEmpty() && !References.bHasPrefabOwner)
		{
			const auto Selection = SelectAnimationSkeletalMeshForClip(Context, Clip, AnimationMeshCandidates);
			if (Selection.PreviewMesh) { Targets.Add(Selection.PreviewMesh); }
		}
		TOptional<FUnityImportStepTotal::FScope> StateScope(InPlace, StateTotal);
		UlilToonUnityStatePreset* State = CreateUnityStatePreset(Context, Clip, Targets, StateUnresolved);
		StateScope.Reset();
		if (State) { State->TargetPrefabGuids = References.PrefabGuids.Array(); State->TargetPrefabGuids.Sort(); }
		bool bHasPose = !Clip.HumanoidCurvesByAttribute.IsEmpty() || !Clip.MorphCurves.IsEmpty();
		for (const auto& Pair : Clip.TransformCurvesByPath) { bHasPose |= IsUnityAnimationTransformBoundToBone(Context, Clip, Pair.Key, Targets); }
		if (!bHasPose) { Targets.Reset(); }
		if (Targets.IsEmpty()) { Targets.Add(nullptr); }
		TArray<int32> SummaryIndices;
		TArray<FSoftObjectPath> Outputs;
		if (State) { Outputs.Add(FSoftObjectPath(State)); }
		for (USkeletalMesh* Target : Targets)
		{
			int32 UnresolvedMorphCount = 0;
			TArray<FString> Unresolved = StateUnresolved;
			TOptional<FUnityImportStepTotal::FScope> SequenceScope(InPlace, SequenceTotal);
			UAnimationAsset* Animation = Target ? CreateUnityAnimationAsset(Context, Clip, Target, UnresolvedMorphCount, Unresolved) : nullptr;
			SequenceScope.Reset();
			if (Animation) { CreatedSequences.Add(Animation); }
			if (bHasPose && !Target) { Unresolved.AddUnique(TEXT("No unique target Skeleton could be resolved from clip bindings or Controller/Animator references.")); }
			if (Animation) { Outputs.AddUnique(FSoftObjectPath(Animation)); }
			RegisterUnityAnimatorMotion(Context, Clip, Target ? Target->GetSkeleton() : nullptr, Animation, State, Unresolved);
			const bool bOtherSkeletonPose = !Animation && IsUnityAnimationPoseForOtherSkeletons(Context, Clip, Target, Targets);
			// Without a Humanoid Avatar, Unity ignores the Humanoid curves: a clip with nothing else bound writes no pose here.
			const bool bIgnoredHumanoid = !Animation && IsUnityAnimationHumanoidIgnored(Context, Clip, Target);
			if (Context.AnimatorImportData && Clip.Source)
			{
				const FlilToonAnimatorObjectRef Source{Clip.Source->UnityGuid, Clip.FileId};
				if (auto* Entries = Context.AnimatorImportData->Motions.Find(Source.Key()))
				{
					if (auto* Entry = Entries->FindByPredicate([&](const auto& E) { return E.Skeleton == (Target ? Target->GetSkeleton() : nullptr); }))
					{
						if (bOtherSkeletonPose)
						{
							Entry->bUnconvertedPose = false;
							Entry->Motion.Unresolved.AddUnique(TEXT("Pose bindings belong to other imported Skeletons. This Skeleton retains only the original clip timing and state properties; use the other Skeleton's generated AnimBP for its pose."));
						}
						if (bIgnoredHumanoid) { Entry->bUnconvertedPose = false; }
						BuildUnityAnimatorPropertyTracks(Context, Clip, Targets, Entry->Motion);
					}
				}
			}
			AddAnimationSummary(Context, Clip, Animation, UnresolvedMorphCount);
			if (Context.Report)
			{
				SummaryIndices.Add(Context.Report->AnimationSummaries.Num() - 1);
				auto& Summary = Context.Report->AnimationSummaries.Last();
				Summary.UnresolvedBindings.Append(Unresolved);
				Summary.SourceReferencePaths = References.ReferencePaths;
				Summary.UnresolvedBindings.Append(References.Unresolved);
				if (bIgnoredHumanoid)
				{
					Summary.ConversionKind = TEXT("NoPose");
					Summary.ClassificationReason = TEXT("The Animators that play this clip on this model have no Humanoid Avatar: Unity ignores its Humanoid curves, and nothing else of the clip binds here.");
				}
				if (State)
				{
					Summary.ConversionKind = Animation ? Summary.ConversionKind + TEXT("+StatePreset") : TEXT("StatePreset");
					if (!Animation) { Summary.UEAssetPath = FSoftObjectPath(State); Summary.ClassificationReason = TEXT("Supported state bindings are constant throughout the playback interval."); }
				}
				Summary.bConversionComplete = (Animation || State || bIgnoredHumanoid) && Summary.UnresolvedBindings.IsEmpty();
			}
			AddDiagnostic(Context, Animation || State || bIgnoredHumanoid ? ElilToonUnityPackageDiagnosticSeverity::Info : ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityAnimationClipConversion"), FString::Printf(TEXT("%s: %s%s, %d unresolved bindings."), *Clip.Name,
					Animation ? *Animation->GetName() : TEXT("No pose/motion output"), State ? TEXT(" + state preset") : TEXT(""), Unresolved.Num()),
				Clip.Source ? Clip.Source->UnityGuid : FString(), Clip.Source ? Clip.Source->UnityPath : FString(), Animation ? static_cast<UObject*>(Animation) : State);
		}
		if (State)
		{
			State->RelatedAssets = Outputs;
			for (int32 Index : SummaryIndices)
			{
				for (const auto& Unresolved : Context.Report->AnimationSummaries[Index].UnresolvedBindings)
				{
					State->UnconvertedBindings.AddUnique(Unresolved);
				}
			}
		}
		for (int32 Index : SummaryIndices) { Context.Report->AnimationSummaries[Index].GeneratedAssetPaths = Outputs; }
	}
	return true;
}

}
