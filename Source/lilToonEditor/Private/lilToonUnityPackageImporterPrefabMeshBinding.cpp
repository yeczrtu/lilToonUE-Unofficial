#include "lilToonUnityPackageImporterInternal.h"
#include "UnitySerializedMesh.h"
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
FUnityPrefabRendererData* FindBestRenderer(FlilToonUnityPackageImportContext& Context)
{
	FUnityPrefabRendererData* BestRenderer = nullptr;
	for (FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (Renderer.Source && Renderer.Source->Extension == TEXT("unity")) { continue; }
		if (!BestRenderer ||
			(Renderer.IsVisible() && !BestRenderer->IsVisible()) ||
			(Renderer.IsVisible() == BestRenderer->IsVisible() && Renderer.Score > BestRenderer->Score))
		{
			BestRenderer = &Renderer;
		}
	}
	return BestRenderer;
}

struct FUnityMeshSourceIdentity
{
	FString ObjectName;
	FString ObjectNameKey;
	FString ObjectPath;
	TMap<FString, int32> ExactPathKeyScores;
};

FString GetRendererModelGuid(const FUnityPrefabRendererData& Renderer)
{
	if (!Renderer.Mesh.Guid.IsEmpty())
	{
		return Renderer.Mesh.Guid;
	}
	if (!Renderer.bModelPrefabRendererSection)
	{
		return FString();
	}
	if (!Renderer.CanonicalSourceObject.Guid.IsEmpty())
	{
		return Renderer.CanonicalSourceObject.Guid;
	}
	return Renderer.CorrespondingSourceObject.Guid;
}

FString FindUniqueSkeletalMeshSourceGuid(
	const FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh)
	{
		return FString();
	}

	FString Result;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair :
		 Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Value.Contains(SkeletalMesh))
		{
			continue;
		}
		if (!Result.IsEmpty() &&
			!Result.Equals(Pair.Key, ESearchCase::IgnoreCase))
		{
			// One imported object cannot authorize placement state from two Unity
			// assets. Treat duplicate reverse ownership as unresolved.
			return FString();
		}
		Result = Pair.Key;
	}
	return Result;
}

FString StripImportedMeshTypePrefix(FString MeshKey)
{
	static const TCHAR* Prefixes[] = {
		TEXT("skeletalmesh_"),
		TEXT("staticmesh_"),
		TEXT("sk_"),
		TEXT("sm_")};
	for (const TCHAR* Prefix : Prefixes)
	{
		if (MeshKey.StartsWith(Prefix))
		{
			MeshKey.RightChopInline(FCString::Strlen(Prefix), EAllowShrinking::No);
			break;
		}
	}
	return MeshKey;
}

bool IsUnityModelImporterComponentPathSegment(const FString& Segment)
{
	return Segment.Equals(TEXT("SkinnedMeshRenderer"), ESearchCase::IgnoreCase) ||
		Segment.Equals(TEXT("MeshRenderer"), ESearchCase::IgnoreCase) ||
		Segment.Equals(TEXT("MeshFilter"), ESearchCase::IgnoreCase) ||
		Segment.Equals(TEXT("Transform"), ESearchCase::IgnoreCase);
}

FUnityMeshSourceIdentity ResolveUnityMeshSourceIdentity(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer)
{
	FUnityMeshSourceIdentity Identity;
	if (!Renderer)
	{
		return Identity;
	}
	const FString ModelGuid = GetRendererModelGuid(*Renderer);
	if (ModelGuid.IsEmpty())
	{
		return Identity;
	}

	if (Renderer->Mesh.FileId != 0)
	{
		if (const TMap<int64, FString>* ObjectNames =
			Context.ModelObjectNamesByGuid.Find(ModelGuid))
		{
			if (const FString* ObjectName = ObjectNames->Find(Renderer->Mesh.FileId))
			{
				Identity.ObjectName = *ObjectName;
				if (!Identity.ObjectName.TrimStartAndEnd().IsEmpty())
				{
					Identity.ObjectNameKey =
						NormalizeMaterialLookupKey(Identity.ObjectName);
				}
			}
		}

		if (const TMap<int64, FString>* ObjectPaths =
			Context.ModelObjectPathsByGuid.Find(ModelGuid))
		{
			if (const FString* ObjectPath = ObjectPaths->Find(Renderer->Mesh.FileId))
			{
				Identity.ObjectPath = *ObjectPath;
			}
		}
	}
	if (Renderer->bModelPrefabRendererSection &&
		Renderer->CanonicalSourceObject.FileId != 0 &&
		Renderer->CanonicalSourceObject.Guid.Equals(
			ModelGuid,
			ESearchCase::IgnoreCase))
	{
		if (Identity.ObjectName.IsEmpty())
		{
			if (const TMap<int64, FString>* ObjectNames =
				Context.ModelObjectNamesByGuid.Find(ModelGuid))
			{
				if (const FString* ObjectName = ObjectNames->Find(
					Renderer->CanonicalSourceObject.FileId))
				{
					Identity.ObjectName = *ObjectName;
					Identity.ObjectNameKey =
						NormalizeMaterialLookupKey(*ObjectName);
				}
			}
		}
		if (Identity.ObjectPath.IsEmpty())
		{
			if (const TMap<int64, FString>* ObjectPaths =
				Context.ModelObjectPathsByGuid.Find(ModelGuid))
			{
				if (const FString* ObjectPath = ObjectPaths->Find(
					Renderer->CanonicalSourceObject.FileId))
				{
					Identity.ObjectPath = *ObjectPath;
				}
			}
		}
	}
	if (Renderer->bModelPrefabRendererSection &&
		Renderer->CorrespondingSourceObject.FileId != 0 &&
		Renderer->CorrespondingSourceObject.Guid.Equals(
			ModelGuid,
			ESearchCase::IgnoreCase))
	{
		if (Identity.ObjectName.IsEmpty())
		{
			if (const TMap<int64, FString>* ObjectNames =
				Context.ModelObjectNamesByGuid.Find(ModelGuid))
			{
				if (const FString* ObjectName = ObjectNames->Find(
					Renderer->CorrespondingSourceObject.FileId))
				{
					Identity.ObjectName = *ObjectName;
					Identity.ObjectNameKey =
						NormalizeMaterialLookupKey(*ObjectName);
				}
			}
		}
		if (Identity.ObjectPath.IsEmpty())
		{
			if (const TMap<int64, FString>* ObjectPaths =
				Context.ModelObjectPathsByGuid.Find(ModelGuid))
			{
				if (const FString* ObjectPath = ObjectPaths->Find(
					Renderer->CorrespondingSourceObject.FileId))
				{
					Identity.ObjectPath = *ObjectPath;
				}
			}
		}
	}

	FString CanonicalPath = Identity.ObjectPath;
	CanonicalPath.ReplaceInline(TEXT("\\"), TEXT("/"));
	TArray<FString> PathSegments;
	CanonicalPath.ParseIntoArray(PathSegments, TEXT("/"), true);
	if (PathSegments.Num() > 0 && PathSegments[0].Equals(TEXT("RootNode"), ESearchCase::IgnoreCase))
	{
		PathSegments.RemoveAt(0, 1, EAllowShrinking::No);
	}
	if (PathSegments.Num() > 0 && PathSegments[0].Equals(TEXT("root"), ESearchCase::IgnoreCase))
	{
		PathSegments.RemoveAt(0, 1, EAllowShrinking::No);
	}
	if (PathSegments.Num() > 0 && IsUnityModelImporterComponentPathSegment(PathSegments.Last()))
	{
		PathSegments.Pop(EAllowShrinking::No);
	}

	// Interchange may name split mesh assets from either the source node itself or
	// a sanitized hierarchy suffix. Keep every exact suffix, but rank the longest
	// (most path-specific) identity highest so duplicate leaf names remain safe.
	for (int32 StartIndex = 0; StartIndex < PathSegments.Num(); ++StartIndex)
	{
		FString PathSuffix;
		for (int32 SegmentIndex = StartIndex; SegmentIndex < PathSegments.Num(); ++SegmentIndex)
		{
			if (!PathSuffix.IsEmpty())
			{
				PathSuffix += TEXT("_");
			}
			PathSuffix += PathSegments[SegmentIndex];
		}
		if (PathSuffix.IsEmpty())
		{
			continue;
		}

		const FString PathKey = NormalizeMaterialLookupKey(PathSuffix);
		const int32 SegmentCount = PathSegments.Num() - StartIndex;
		if (!PathKey.IsEmpty())
		{
			int32& StoredScore = Identity.ExactPathKeyScores.FindOrAdd(PathKey);
			StoredScore = FMath::Max(StoredScore, 2000 + SegmentCount * 10);
		}
	}
	return Identity;
}

int32 ScoreMeshCandidateForUnitySourceIdentity(
	const FUnityMeshSourceIdentity& Identity,
	const UObject* Mesh)
{
	if (!Mesh)
	{
		return 0;
	}

	const FString MeshKey = NormalizeMaterialLookupKey(Mesh->GetName());
	if (MeshKey.IsEmpty())
	{
		return 0;
	}

	TArray<FString> CandidateKeys;
	CandidateKeys.Add(MeshKey);
	const FString PrefixStrippedKey = StripImportedMeshTypePrefix(MeshKey);
	if (!PrefixStrippedKey.IsEmpty())
	{
		CandidateKeys.AddUnique(PrefixStrippedKey);
	}

	int32 BestScore = 0;
	for (int32 CandidateIndex = 0; CandidateIndex < CandidateKeys.Num(); ++CandidateIndex)
	{
		const FString& CandidateKey = CandidateKeys[CandidateIndex];
		const int32 PrefixPenalty = CandidateIndex == 0 ? 0 : 1;
		if (!Identity.ObjectNameKey.IsEmpty() && CandidateKey == Identity.ObjectNameKey)
		{
			BestScore = FMath::Max(BestScore, 1500 - PrefixPenalty);
		}
		if (const int32* PathScore = Identity.ExactPathKeyScores.Find(CandidateKey))
		{
			BestScore = FMath::Max(BestScore, *PathScore - PrefixPenalty);
		}
	}
	return BestScore;
}

struct FUnityMeshBindingCandidateScore
{
	int32 SourceIdentityScore = 0;
	int32 RendererHeuristicScore = 0;
};

bool IsBetterMeshBindingScore(
	const FUnityMeshBindingCandidateScore& Candidate,
	const FUnityMeshBindingCandidateScore& Best)
{
	return Candidate.SourceIdentityScore > Best.SourceIdentityScore ||
		(Candidate.SourceIdentityScore == Best.SourceIdentityScore &&
			Candidate.RendererHeuristicScore > Best.RendererHeuristicScore);
}

bool IsEqualMeshBindingScore(
	const FUnityMeshBindingCandidateScore& A,
	const FUnityMeshBindingCandidateScore& B)
{
	return A.SourceIdentityScore == B.SourceIdentityScore &&
		A.RendererHeuristicScore == B.RendererHeuristicScore;
}

FString DescribeUnityMeshSourceIdentity(const FUnityMeshSourceIdentity& Identity)
{
	if (!Identity.ObjectName.IsEmpty() && !Identity.ObjectPath.IsEmpty())
	{
		return FString::Printf(TEXT(" source '%s' at '%s'"), *Identity.ObjectName, *Identity.ObjectPath);
	}
	if (!Identity.ObjectName.IsEmpty())
	{
		return FString::Printf(TEXT(" source '%s'"), *Identity.ObjectName);
	}
	if (!Identity.ObjectPath.IsEmpty())
	{
		return FString::Printf(TEXT(" source path '%s'"), *Identity.ObjectPath);
	}
	return FString();
}

FString GetRendererBindingLabel(const FUnityPrefabRendererData& Renderer)
{
	const FString Label = Renderer.RendererPath.IsEmpty() ? Renderer.Name : Renderer.RendererPath;
	const FString Source = Renderer.Source ? Renderer.Source->UnityPath : FString();
	return Source.IsEmpty() ? Label : Source + TEXT(" / ") + Label;
}

void ReportUnityMeshBindingGuessed(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const UObject* Mesh,
	const FString& Method,
	const FString& WhyNotExact)
{
	const FString Key = FString::Printf(
		TEXT("%s|%lld|%s|%s"),
		*GetRendererBindingLabel(Renderer),
		Renderer.UnityFileId,
		Mesh ? *Mesh->GetPathName() : TEXT("None"),
		*Method);
	if (Context.ReportedGuessedMeshBindings.Contains(Key))
	{
		return;
	}
	Context.ReportedGuessedMeshBindings.Add(Key);
	const FString Message = FString::Printf(
		TEXT("%s (m_Mesh %s:%lld) -> %s, guessed by %s. The Renderer's own mesh could not be bound exactly: %s"),
		*GetRendererBindingLabel(Renderer),
		*Renderer.Mesh.Guid,
		Renderer.Mesh.FileId,
		Mesh ? *Mesh->GetName() : TEXT("(nothing)"),
		*Method,
		WhyNotExact.IsEmpty() ? TEXT("no reason was recorded.") : *WhyNotExact);
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Warning,
		TEXT("MeshBindingGuessed"),
		Message,
		Renderer.Source ? Renderer.Source->UnityGuid : FString(),
		Renderer.Source ? Renderer.Source->UnityPath : FString(),
		const_cast<UObject*>(Mesh));
	UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("MeshBindingGuessed: %s"), *Message);
}

bool ResolveRendererSourceMeshUid(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	FString& OutMeshUid,
	FString& OutWhyNot)
{
	OutMeshUid.Reset();
	OutWhyNot.Reset();
	if (!Renderer.Mesh.IsValid() || Renderer.Mesh.FileId == 0)
	{
		OutWhyNot = TEXT("the Renderer has no m_Mesh subasset fileID");
		return false;
	}
	const TMap<int64, FString>* MeshUidsByFileId =
		FindUnityGuidMapValue(Context.ModelMeshUidsBySubassetFileId, Renderer.Mesh.Guid);
	const FString* MeshUid = MeshUidsByFileId ? MeshUidsByFileId->Find(Renderer.Mesh.FileId) : nullptr;
	if (!MeshUid || MeshUid->IsEmpty())
	{
		OutWhyNot = FString::Printf(
			TEXT("Mesh fileID %lld maps to no single FBX mesh of model %s (no explicit or generated ModelImporter fileID)"),
			Renderer.Mesh.FileId,
			*Renderer.Mesh.Guid);
		return false;
	}
	OutMeshUid = *MeshUid;
	return true;
}

/** StaticMesh products of MeshGuid built from exactly MeshUid, by their captured Interchange source. */
TArray<UStaticMesh*> FindStaticMeshesBuiltFromMeshUid(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FString& MeshUid,
	bool& bOutInventoryComplete)
{
	TArray<UStaticMesh*> Result;
	bOutInventoryComplete = true;
	const TArray<UStaticMesh*>* Meshes = FindUnityGuidMapValue(Context.StaticMeshesByGuid, MeshGuid);
	if (!Meshes)
	{
		return Result;
	}
	for (UStaticMesh* StaticMesh : *Meshes)
	{
		if (!StaticMesh)
		{
			continue;
		}
		const FUnityImportedStaticMeshSourceGraph* Graph =
			Context.ImportedStaticMeshSourceGraphsByStaticMesh.Find(StaticMesh);
		if (!Graph || !Graph->bGraphResolved)
		{
			bOutInventoryComplete = false;
			continue;
		}
		if (Graph->SourceGuid.Equals(MeshGuid, ESearchCase::IgnoreCase) &&
			Graph->Lod0MeshUids.Num() == 1 &&
			Graph->Lod0MeshUids[0].Equals(MeshUid, ESearchCase::CaseSensitive))
		{
			Result.AddUnique(StaticMesh);
		}
	}
	return Result;
}

bool IsPreviewSkeletalRenderer(const FUnityPrefabRendererData& Renderer)
{
	// FBX ModelPrefab imports are explicitly forced to SkeletalMesh by this
	// importer. UE 5.8 therefore converts their serialized MeshRenderer nodes as
	// well as SkinnedMeshRenderer nodes. A non-ModelPrefab MeshRenderer remains a
	// genuine independently imported StaticMesh placement.
	return Renderer.bSkinned || Renderer.bModelPrefabRendererSection;
}

int32 ScoreSkeletalMeshForRenderer(
	const FUnityPrefabRendererData* Renderer,
	const USkeletalMesh* SkeletalMesh)
{
	if (!Renderer || !SkeletalMesh)
	{
		return 0;
	}

	TArray<FString> RendererKeys;
	RendererKeys.AddUnique(NormalizeMaterialLookupKey(Renderer->Name));
	if (!Renderer->RendererPath.IsEmpty())
	{
		RendererKeys.AddUnique(
			NormalizeMaterialLookupKey(Renderer->RendererPath));
		TArray<FString> PathParts;
		Renderer->RendererPath.ParseIntoArray(PathParts, TEXT("/"), true);
		for (const FString& PathPart : PathParts)
		{
			RendererKeys.AddUnique(NormalizeMaterialLookupKey(PathPart));
		}
	}

	const FString MeshKey = NormalizeMaterialLookupKey(SkeletalMesh->GetName());
	int32 BestScore = 0;
	for (const FString& RendererKey : RendererKeys)
	{
		if (RendererKey.IsEmpty() || MeshKey.IsEmpty())
		{
			continue;
		}
		if (MeshKey == RendererKey)
		{
			BestScore = FMath::Max(BestScore, 120);
		}
		else if (MeshKey.StartsWith(RendererKey + TEXT("_")) ||
			MeshKey.EndsWith(TEXT("_") + RendererKey))
		{
			BestScore = FMath::Max(BestScore, 95);
		}
		else if (RendererKey.StartsWith(MeshKey + TEXT("_")) ||
			RendererKey.EndsWith(TEXT("_") + MeshKey))
		{
			BestScore = FMath::Max(BestScore, 80);
		}
		else if (MeshKey.Contains(RendererKey) ||
			RendererKey.Contains(MeshKey))
		{
			BestScore = FMath::Max(BestScore, 45);
		}
	}
	const int32 BaselineMaterialCount = Renderer->bHasBaselineRendererState
		? Renderer->BaselineMaterials.Num()
		: Renderer->Materials.Num();
	if (BaselineMaterialCount > 0)
	{
		const int32 SlotDelta = FMath::Abs(
			SkeletalMesh->GetMaterials().Num() - BaselineMaterialCount);
		BestScore += FMath::Max(0, 24 - SlotDelta * 8);
	}
	return BestScore;
}

bool HasSkeletalMeshSelectionIdentity(const FUnityPrefabRendererData& Renderer)
{
	// A synthesized row deliberately represents the whole FBX and therefore has
	// only its model GUID. A ModelPrefab section without m_Mesh is differential
	// state and must not create a component. Ordinary Renderer baseline selection
	// retains the pre-Variant GUID behavior; fileID zero merely prevents exact
	// Prefab-difference authorization downstream.
	return Renderer.bSynthesizedFromModelPrefab
		? !Renderer.Mesh.Guid.IsEmpty()
		: Renderer.Mesh.IsValid() &&
			(!Renderer.bModelPrefabRendererSection || Renderer.Mesh.FileId != 0);
}

TArray<USkeletalMesh*> GatherSkeletalMeshCandidates(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid)
{
	TArray<USkeletalMesh*> Candidates;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair : Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Key.Equals(ModelGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (USkeletalMesh* SkeletalMesh : Pair.Value)
		{
			if (SkeletalMesh)
			{
				Candidates.AddUnique(SkeletalMesh);
			}
		}
	}
	return Candidates;
}

/**
 * The established asset-name/material ranking. It runs only when the Renderer's
 * own mesh cannot be bound exactly, and every result is reported as a guess.
 */
USkeletalMesh* GuessSkeletalMeshForRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const TArray<USkeletalMesh*>& Candidates,
	const FString& WhyNotExact)
{
	if (Candidates.Num() == 1)
	{
		ReportUnityMeshBindingGuessed(Context, Renderer, Candidates[0], TEXT("the only SkeletalMesh of the model"), WhyNotExact);
		return Candidates[0];
	}

	const FUnityMeshSourceIdentity SourceIdentity =
		ResolveUnityMeshSourceIdentity(Context, &Renderer);
	TArray<USkeletalMesh*> BestMeshes;
	FUnityMeshBindingCandidateScore BestScore;
	bool bHasBestScore = false;
	for (USkeletalMesh* Candidate : Candidates)
	{
		const FUnityMeshBindingCandidateScore Score = {
			ScoreMeshCandidateForUnitySourceIdentity(SourceIdentity, Candidate),
			ScoreSkeletalMeshForRenderer(&Renderer, Candidate)};
		if (!bHasBestScore || IsBetterMeshBindingScore(Score, BestScore))
		{
			BestMeshes.Reset();
			BestMeshes.Add(Candidate);
			BestScore = Score;
			bHasBestScore = true;
		}
		else if (IsEqualMeshBindingScore(Score, BestScore))
		{
			BestMeshes.Add(Candidate);
		}
	}
	if (BestMeshes.Num() != 1)
	{
		TArray<FString> CandidateNames;
		for (const USkeletalMesh* Candidate : BestMeshes)
		{
			CandidateNames.Add(Candidate->GetName());
		}
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("AmbiguousSkeletalMeshBinding"),
			FString::Printf(
				TEXT("%s has %d equally ranked SkeletalMesh candidates for Unity mesh fileID %lld%s: %s. Binding was skipped (%s)."),
				*GetRendererBindingLabel(Renderer),
				BestMeshes.Num(),
				Renderer.Mesh.FileId,
				*DescribeUnityMeshSourceIdentity(SourceIdentity),
				*FString::Join(CandidateNames, TEXT(", ")),
				*WhyNotExact),
			Renderer.Source ? Renderer.Source->UnityGuid : FString(),
			Renderer.Source ? Renderer.Source->UnityPath : FString());
		return nullptr;
	}
	const bool bConfident = BestScore.SourceIdentityScore > 0 ||
		BestScore.RendererHeuristicScore >= 80;
	if (!bConfident)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("AmbiguousSkeletalMeshBinding"),
			FString::Printf(
				TEXT("%s has no confident SkeletalMesh binding among %d candidates; binding was skipped (%s)."),
				*GetRendererBindingLabel(Renderer),
				Candidates.Num(),
				*WhyNotExact),
			Renderer.Source ? Renderer.Source->UnityGuid : FString(),
			Renderer.Source ? Renderer.Source->UnityPath : FString());
		return nullptr;
	}
	ReportUnityMeshBindingGuessed(
		Context,
		Renderer,
		BestMeshes[0],
		FString::Printf(
			TEXT("asset-name scoring among %d SkeletalMeshes (source score %d, renderer score %d)"),
			Candidates.Num(),
			BestScore.SourceIdentityScore,
			BestScore.RendererHeuristicScore),
		WhyNotExact);
	return BestMeshes[0];
}

void ReportUnityRendererMeshProductMissing(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const TCHAR* ProductType,
	const FString& MeshUid)
{
	const FString Key = FString::Printf(TEXT("missing|%s|%lld|%s"), *GetRendererBindingLabel(Renderer), Renderer.UnityFileId, ProductType);
	if (Context.ReportedGuessedMeshBindings.Contains(Key))
	{
		return;
	}
	Context.ReportedGuessedMeshBindings.Add(Key);
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Warning,
		TEXT("RendererMeshProductMissing"),
		FString::Printf(
			TEXT("%s draws FBX mesh %s, but no %s was built from that mesh (UE imported it as another mesh type). The Renderer is not drawn."),
			*GetRendererBindingLabel(Renderer),
			*MeshUid,
			ProductType),
		Renderer.Source ? Renderer.Source->UnityGuid : FString(),
		Renderer.Source ? Renderer.Source->UnityPath : FString());
}

/**
 * SkeletalMeshes of one ModelPrefab placement proven by exact canonical
 * Renderer ownership. bOutComplete is true when every canonical Renderer of the
 * placement was resolved, so an empty result is itself exact.
 */
TArray<USkeletalMesh*> GatherExactModelPlacementSkeletalMeshes(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Carrier,
	const TArray<USkeletalMesh*>& Candidates,
	bool& bOutComplete)
{
	TArray<USkeletalMesh*> Result;
	// One ModelPrefab placement can produce several UE SkeletalMeshes. The
	// canonical alias inventory is the placement's object inventory; projected
	// Renderer rows are neither required nor allowed to filter it.
	FUnityCombinedModelPrefabPlacementState PlacementState;
	const bool bHasPlacementState =
		BuildUnityCombinedModelPrefabPlacementState(
			Context,
			&Carrier,
			PlacementState);
	const TArray<const FUnityPrefabObjectAliasData*> CanonicalRenderers =
		bHasPlacementState
			? PlacementState.GetRendererAliases()
			: TArray<const FUnityPrefabObjectAliasData*>();
	bOutComplete = bHasPlacementState &&
		!CanonicalRenderers.IsEmpty() &&
		PlacementState.AmbiguousCanonicalRendererFileIds.IsEmpty();
	for (const FUnityPrefabObjectAliasData* RendererAlias : CanonicalRenderers)
	{
		if (!RendererAlias)
		{
			bOutComplete = false;
			continue;
		}
		USkeletalMesh* UniqueOwner = nullptr;
		bool bUnresolved = false;
		bool bMultipleExactOwners = false;
		for (USkeletalMesh* Candidate : Candidates)
		{
			const EUnitySkeletalMeshFbxNodeMatch Match =
				MatchUnityModelRendererToSkeletalMeshFbxNode(
					Context,
					PlacementState.ModelGuid,
					RendererAlias->CanonicalFileId,
					Candidate);
			if (Match == EUnitySkeletalMeshFbxNodeMatch::Unresolved)
			{
				bUnresolved = true;
			}
			else if (Match == EUnitySkeletalMeshFbxNodeMatch::Match)
			{
				if (UniqueOwner && UniqueOwner != Candidate)
				{
					bMultipleExactOwners = true;
				}
				else if (!UniqueOwner)
				{
					UniqueOwner = Candidate;
				}
			}
		}
		if (bMultipleExactOwners || bUnresolved)
		{
			// One canonical Renderer cannot authorize more than one UE product.
			// An unresolved candidate also means uniqueness was not proven.
			bOutComplete = false;
			continue;
		}
		if (UniqueOwner)
		{
			Result.AddUnique(UniqueOwner);
		}
		// No owner with no Unresolved result is an exact NoMatch. It proves
		// that this canonical Renderer contributed no retained SkeletalMesh
		// product and therefore does not make the inventory incomplete.
	}
	return Result;
}

USkeletalMesh* FindBestSkeletalMesh(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer)
{
	if (Renderer && Context.SerializedMeshGuids.Contains(Renderer->Mesh.Guid))
	{
		return FindUnitySerializedSkeletalMesh(Context, *Renderer);
	}
	if (!Renderer)
	{
		// A null renderer is the one package-level legacy query that has no Unity
		// object identity. Every real renderer resolves through its own m_Mesh.
		for (TPair<FString, TArray<USkeletalMesh*>>& Pair : Context.SkeletalMeshesByGuid)
		{
			for (USkeletalMesh* SkeletalMesh : Pair.Value)
			{
				if (SkeletalMesh)
				{
					return SkeletalMesh;
				}
			}
		}
		return nullptr;
	}
	if (!HasSkeletalMeshSelectionIdentity(*Renderer))
	{
		// Unity draws nothing for a Renderer without m_Mesh. A stripped ModelPrefab
		// Renderer row carries override state only; its canonical source GUID never
		// selects a SkeletalMesh on its behalf.
		return nullptr;
	}

	const TArray<USkeletalMesh*> Candidates = GatherSkeletalMeshCandidates(Context, Renderer->Mesh.Guid);
	if (Candidates.IsEmpty())
	{
		return nullptr;
	}

	if (Renderer->bSynthesizedFromModelPrefab)
	{
		// The carrier stands for the whole placed model, so every SkeletalMesh
		// built from that model belongs to it. With one product that is exact.
		if (Candidates.Num() == 1)
		{
			return Candidates[0];
		}
		bool bComplete = false;
		TArray<USkeletalMesh*> Owned =
			GatherExactModelPlacementSkeletalMeshes(Context, *Renderer, Candidates, bComplete);
		if (!Owned.IsEmpty())
		{
			Owned.Sort([](const USkeletalMesh& A, const USkeletalMesh& B) { return A.GetPathName() < B.GetPathName(); });
			return Owned[0];
		}
		return GuessSkeletalMeshForRenderer(
			Context,
			*Renderer,
			Candidates,
			TEXT("the placed model has several SkeletalMeshes and no canonical Renderer of the placement proves which one it owns"));
	}

	// Exact binding: m_Mesh (guid + fileID) -> FBX mesh UID -> the SkeletalMesh
	// whose captured Interchange source contains that mesh.
	FString MeshUid;
	FString WhyNotExact;
	if (ResolveRendererSourceMeshUid(Context, *Renderer, MeshUid, WhyNotExact))
	{
		USkeletalMesh* ExactMesh = nullptr;
		bool bUnresolved = false;
		bool bSeveralOwners = false;
		for (USkeletalMesh* Candidate : Candidates)
		{
			switch (MatchUnityMeshSubassetToSkeletalMeshFbxNode(
				Context,
				Renderer->Mesh.Guid,
				Renderer->Mesh.FileId,
				Candidate))
			{
			case EUnitySkeletalMeshFbxNodeMatch::Match:
				bSeveralOwners |= ExactMesh && ExactMesh != Candidate;
				ExactMesh = Candidate;
				break;
			case EUnitySkeletalMeshFbxNodeMatch::Unresolved:
				bUnresolved = true;
				break;
			case EUnitySkeletalMeshFbxNodeMatch::NoMatch:
				break;
			}
		}
		if (ExactMesh && !bUnresolved && !bSeveralOwners)
		{
			return ExactMesh;
		}
		if (!ExactMesh && !bUnresolved)
		{
			// Proven: no SkeletalMesh holds the Renderer's mesh (UE built it as a
			// StaticMesh). Another FBX mesh must not be drawn in its place.
			ReportUnityRendererMeshProductMissing(Context, *Renderer, TEXT("SkeletalMesh"), MeshUid);
			return nullptr;
		}
		WhyNotExact = bSeveralOwners
			? FString::Printf(TEXT("several SkeletalMeshes contain FBX mesh %s"), *MeshUid)
			: FString::Printf(TEXT("the Interchange source of the model's SkeletalMeshes was not captured, so which one holds FBX mesh %s is unproven"), *MeshUid);
	}
	return GuessSkeletalMeshForRenderer(Context, *Renderer, Candidates, WhyNotExact);
}

TArray<USkeletalMesh*> GatherSkeletalMeshesForRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer)
{
	TArray<USkeletalMesh*> Result;
	if (Renderer && Renderer->bSynthesizedFromModelPrefab &&
		!Renderer->Mesh.Guid.IsEmpty())
	{
		const TArray<USkeletalMesh*> Candidates =
			GatherSkeletalMeshCandidates(Context, Renderer->Mesh.Guid);
		if (Candidates.Num() <= 1)
		{
			return Candidates;
		}
		bool bComplete = false;
		Result = GatherExactModelPlacementSkeletalMeshes(Context, *Renderer, Candidates, bComplete);
		if (bComplete || !Result.IsEmpty())
		{
			// Ownership is proved independently for each canonical Renderer. A
			// missing or unresolved sibling cannot invalidate products whose exact
			// source-node owner was already established. Conversely, a guessed
			// product must not be appended to this set because it could introduce
			// an unrelated same-GUID import product. A complete inventory may also
			// be empty when every canonical Renderer is an exact NoMatch.
			return Result;
		}
		// With no individually proven product, FindBestSkeletalMesh reports the
		// single product it guesses. A carrier left without one stays productless;
		// choosing Candidates[0] would make appearance depend on import order.
		if (USkeletalMesh* GuessedMesh = FindBestSkeletalMesh(Context, Renderer))
		{
			Result.Add(GuessedMesh);
		}
		return Result;
	}
	if (USkeletalMesh* ResolvedMesh = FindBestSkeletalMesh(Context, Renderer))
	{
		Result.Add(ResolvedMesh);
	}
	return Result;
}

int32 ScoreStaticMeshForRenderer(const FUnityPrefabRendererData* Renderer, const UStaticMesh* StaticMesh)
{
	if (!Renderer || !StaticMesh)
	{
		return 0;
	}

	TArray<FString> RendererKeys;
	RendererKeys.AddUnique(NormalizeMaterialLookupKey(Renderer->Name));
	if (!Renderer->RendererPath.IsEmpty())
	{
		RendererKeys.AddUnique(NormalizeMaterialLookupKey(Renderer->RendererPath));
		TArray<FString> PathParts;
		Renderer->RendererPath.ParseIntoArray(PathParts, TEXT("/"), true);
		for (const FString& PathPart : PathParts)
		{
			RendererKeys.AddUnique(NormalizeMaterialLookupKey(PathPart));
		}
	}

	const FString MeshKey = NormalizeMaterialLookupKey(StaticMesh->GetName());
	int32 BestScore = 0;
	for (const FString& RendererKey : RendererKeys)
	{
		if (RendererKey.IsEmpty() || MeshKey.IsEmpty())
		{
			continue;
		}

		if (MeshKey == RendererKey)
		{
			BestScore = FMath::Max(BestScore, 100);
		}
		else if (MeshKey.StartsWith(RendererKey + TEXT("_")) || MeshKey.EndsWith(TEXT("_") + RendererKey))
		{
			BestScore = FMath::Max(BestScore, 80);
		}
		else if (RendererKey.StartsWith(MeshKey + TEXT("_")) || RendererKey.EndsWith(TEXT("_") + MeshKey))
		{
			BestScore = FMath::Max(BestScore, 70);
		}
		else if (MeshKey.Contains(RendererKey) || RendererKey.Contains(MeshKey))
		{
			BestScore = FMath::Max(BestScore, 40);
		}
	}

	return BestScore;
}

/**
 * The established asset-name ranking among the model's StaticMeshes. It runs
 * only when the Renderer's own mesh cannot be bound exactly, and every result
 * is reported as a guess.
 */
UStaticMesh* GuessStaticMeshForRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const TArray<UStaticMesh*>& Meshes,
	const FString& WhyNotExact)
{
	const bool bSceneRenderer = Renderer.Source && Renderer.Source->Extension == TEXT("unity");
	const FUnityMeshSourceIdentity SourceIdentity = ResolveUnityMeshSourceIdentity(Context, &Renderer);
	TArray<UStaticMesh*> BestMeshes;
	FUnityMeshBindingCandidateScore BestScore;
	bool bHasBestScore = false;
	for (UStaticMesh* StaticMesh : Meshes)
	{
		if (!StaticMesh)
		{
			continue;
		}
		const FUnityMeshBindingCandidateScore Score = {
			ScoreMeshCandidateForUnitySourceIdentity(SourceIdentity, StaticMesh),
			ScoreStaticMeshForRenderer(&Renderer, StaticMesh)};
		if (!bHasBestScore || IsBetterMeshBindingScore(Score, BestScore))
		{
			BestMeshes.Reset();
			BestMeshes.Add(StaticMesh);
			BestScore = Score;
			bHasBestScore = true;
		}
		else if (IsEqualMeshBindingScore(Score, BestScore))
		{
			BestMeshes.Add(StaticMesh);
		}
	}
	if (BestMeshes.Num() > 1)
	{
		TArray<FString> CandidateNames;
		for (const UStaticMesh* TiedMesh : BestMeshes)
		{
			CandidateNames.Add(TiedMesh->GetName());
		}
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("AmbiguousStaticMeshBinding"),
			FString::Printf(
				TEXT("%s has %d equally ranked StaticMesh candidates for Unity mesh fileID %lld%s (source score %d, renderer score %d): %s. Binding was skipped instead of depending on import order (%s)."),
				*GetRendererBindingLabel(Renderer),
				BestMeshes.Num(),
				Renderer.Mesh.FileId,
				*DescribeUnityMeshSourceIdentity(SourceIdentity),
				BestScore.SourceIdentityScore,
				BestScore.RendererHeuristicScore,
				*FString::Join(CandidateNames, TEXT(", ")),
				*WhyNotExact),
			Renderer.Source ? Renderer.Source->UnityGuid : FString(),
			Renderer.Source ? Renderer.Source->UnityPath : FString());
		return nullptr;
	}
	if (BestMeshes.IsEmpty())
	{
		return nullptr;
	}
	// A Scene placement is never bound by its GameObject name alone.
	if (bSceneRenderer && BestScore.SourceIdentityScore <= 0)
	{
		return nullptr;
	}
	const bool bConfident = Meshes.Num() == 1 || BestScore.SourceIdentityScore > 0 || BestScore.RendererHeuristicScore >= 80;
	if (!bConfident)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("AmbiguousStaticMeshBinding"),
			FString::Printf(
				TEXT("%s has no confident StaticMesh binding among %d candidates (source score %d, renderer score %d); binding was skipped (%s)."),
				*GetRendererBindingLabel(Renderer),
				Meshes.Num(),
				BestScore.SourceIdentityScore,
				BestScore.RendererHeuristicScore,
				*WhyNotExact),
			Renderer.Source ? Renderer.Source->UnityGuid : FString(),
			Renderer.Source ? Renderer.Source->UnityPath : FString());
		return nullptr;
	}
	ReportUnityMeshBindingGuessed(
		Context,
		Renderer,
		BestMeshes[0],
		Meshes.Num() == 1
			? FString(TEXT("the only StaticMesh of the model"))
			: FString::Printf(
				TEXT("asset-name scoring among %d StaticMeshes (source score %d, renderer score %d)"),
				Meshes.Num(),
				BestScore.SourceIdentityScore,
				BestScore.RendererHeuristicScore),
		WhyNotExact);
	return BestMeshes[0];
}

UStaticMesh* FindBestStaticMesh(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer)
{
	if (!Renderer)
	{
		// A null renderer is the one package-level legacy query that has no Unity
		// object identity.
		for (TPair<FString, TArray<UStaticMesh*>>& Pair : Context.StaticMeshesByGuid)
		{
			for (UStaticMesh* StaticMesh : Pair.Value)
			{
				if (StaticMesh)
				{
					return StaticMesh;
				}
			}
		}
		return nullptr;
	}
	if (Context.SerializedMeshGuids.Contains(Renderer->Mesh.Guid))
	{
		return Context.SerializedStaticMeshesByReference.FindRef(Renderer->Mesh.Guid + TEXT(":") + LexToString(Renderer->Mesh.FileId));
	}
	if (!Renderer->Mesh.IsValid())
	{
		// Unity draws nothing for a MeshRenderer whose MeshFilter has no mesh (or
		// no MeshFilter). Another mesh must never be drawn in its place.
		return nullptr;
	}
	const TArray<UStaticMesh*>* Meshes = FindUnityGuidMapValue(Context.StaticMeshesByGuid, Renderer->Mesh.Guid);
	if (!Meshes || Meshes->IsEmpty())
	{
		// A valid Unity mesh reference is authoritative. Falling back to another
		// GUID would hide a missing dependency.
		return nullptr;
	}

	// Exact binding: m_Mesh (guid + fileID) -> FBX mesh UID -> the StaticMesh
	// whose captured Interchange source is exactly that mesh.
	FString MeshUid;
	FString WhyNotExact;
	if (ResolveRendererSourceMeshUid(Context, *Renderer, MeshUid, WhyNotExact))
	{
		bool bInventoryComplete = false;
		const TArray<UStaticMesh*> Exact = FindStaticMeshesBuiltFromMeshUid(
			Context,
			Renderer->Mesh.Guid,
			MeshUid,
			bInventoryComplete);
		if (Exact.Num() == 1)
		{
			return Exact[0];
		}
		if (Exact.IsEmpty() && bInventoryComplete)
		{
			// Proven: no StaticMesh was built from the Renderer's mesh (UE built it
			// as a SkeletalMesh). Another FBX mesh must not be drawn in its place.
			ReportUnityRendererMeshProductMissing(Context, *Renderer, TEXT("StaticMesh"), MeshUid);
			return nullptr;
		}
		WhyNotExact = Exact.Num() > 1
			? FString::Printf(TEXT("%d StaticMeshes were built from FBX mesh %s"), Exact.Num(), *MeshUid)
			: FString::Printf(TEXT("the Interchange source of the model's StaticMeshes was not captured, so which one was built from FBX mesh %s is unproven"), *MeshUid);
	}
	return GuessStaticMeshForRenderer(Context, *Renderer, *Meshes, WhyNotExact);
}


}
