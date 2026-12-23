#include "lilToonUnityPackageImporterInternal.h"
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
FString NormalizeInitialMorphNodePath(const FString& NodePath)
{
	FString CanonicalPath = NodePath;
	CanonicalPath.ReplaceInline(TEXT("\\"), TEXT("/"));
	CanonicalPath.TrimStartAndEndInline();

	// Unity ModelImporter file IDs use a synthetic //RootNode/root prefix,
	// whereas the raw uFBX scene path starts at RootNode. Remove only those
	// respective logical prefixes; a real FBX child named "root" must remain.
	static const FString UnityLogicalRoot = TEXT("//RootNode/root");
	static const FString RawSceneRoot = TEXT("RootNode");
	const bool bUnityModelImporterPath =
		CanonicalPath.Equals(UnityLogicalRoot, ESearchCase::IgnoreCase) ||
		CanonicalPath.StartsWith(UnityLogicalRoot + TEXT("/"), ESearchCase::IgnoreCase);
	if (CanonicalPath.Equals(UnityLogicalRoot, ESearchCase::IgnoreCase))
	{
		CanonicalPath.Reset();
	}
	else if (CanonicalPath.StartsWith(UnityLogicalRoot + TEXT("/"), ESearchCase::IgnoreCase))
	{
		CanonicalPath.RightChopInline(UnityLogicalRoot.Len() + 1, EAllowShrinking::No);
	}
	else
	{
		while (CanonicalPath.StartsWith(TEXT("/")))
		{
			CanonicalPath.RightChopInline(1, EAllowShrinking::No);
		}
		if (CanonicalPath.Equals(RawSceneRoot, ESearchCase::IgnoreCase))
		{
			CanonicalPath.Reset();
		}
		else if (CanonicalPath.StartsWith(RawSceneRoot + TEXT("/"), ESearchCase::IgnoreCase))
		{
			CanonicalPath.RightChopInline(RawSceneRoot.Len() + 1, EAllowShrinking::No);
		}
	}

	int32 LastSeparatorIndex = INDEX_NONE;
	if (bUnityModelImporterPath && CanonicalPath.FindLastChar(TEXT('/'), LastSeparatorIndex))
	{
		const FString LastSegment = CanonicalPath.Mid(LastSeparatorIndex + 1);
		if (LastSegment.Equals(TEXT("SkinnedMeshRenderer"), ESearchCase::IgnoreCase) ||
			LastSegment.Equals(TEXT("MeshRenderer"), ESearchCase::IgnoreCase) ||
			LastSegment.Equals(TEXT("MeshFilter"), ESearchCase::IgnoreCase) ||
			LastSegment.Equals(TEXT("Transform"), ESearchCase::IgnoreCase))
		{
			CanonicalPath.LeftInline(LastSeparatorIndex, EAllowShrinking::No);
		}
	}
	return NormalizeMaterialLookupKey(CanonicalPath);
}

void AddBaselineInitialMorphMatchKey(
	TArray<FString>& Keys,
	const FString& Name)
{
	const FString Key = NormalizeMaterialLookupKey(Name);
	if (!Key.IsEmpty())
	{
		Keys.AddUnique(Key);
	}
}

TArray<FString> BuildBaselineInitialMorphMatchKeys(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& RendererData,
	const USkeletalMesh* SkeletalMesh)
{
	TArray<FString> Keys;
	if (const TMap<int64, FString>* ObjectNames =
			FindUnityGuidMapValue(
				Context.ModelObjectNamesByGuid,
				RendererData.Mesh.Guid))
	{
		if (const FString* MeshObjectName =
				ObjectNames->Find(RendererData.Mesh.FileId))
		{
			AddBaselineInitialMorphMatchKey(Keys, *MeshObjectName);
		}
	}

	AddBaselineInitialMorphMatchKey(Keys, RendererData.Name);
	if (!RendererData.RendererPath.IsEmpty())
	{
		AddBaselineInitialMorphMatchKey(Keys, RendererData.RendererPath);
		TArray<FString> PathParts;
		RendererData.RendererPath.ParseIntoArray(PathParts, TEXT("/"), true);
		for (const FString& PathPart : PathParts)
		{
			AddBaselineInitialMorphMatchKey(Keys, PathPart);
		}
	}
	if (SkeletalMesh)
	{
		AddBaselineInitialMorphMatchKey(Keys, SkeletalMesh->GetName());
	}
	return Keys;
}

int32 ScoreBaselineFbxMorphTargetInfo(
	const FUnityFbxMorphTargetInfo& Info,
	const TArray<FString>& MatchKeys,
	int32 UnityWeightCount)
{
	const FString NodeKey = NormalizeMaterialLookupKey(Info.NodeName);
	const FString PathKey = NormalizeInitialMorphNodePath(Info.NodePath);
	int32 NameScore = 0;
	for (const FString& MatchKey : MatchKeys)
	{
		if (MatchKey.IsEmpty())
		{
			continue;
		}
		if (PathKey == MatchKey && PathKey != NodeKey)
		{
			NameScore = FMath::Max(NameScore, 2000);
		}
		else if (NodeKey == MatchKey)
		{
			NameScore = FMath::Max(NameScore, 1000);
		}
		else if (NodeKey.StartsWith(MatchKey + TEXT("_")) ||
			NodeKey.EndsWith(TEXT("_") + MatchKey))
		{
			NameScore = FMath::Max(NameScore, 650);
		}
		else if (MatchKey.StartsWith(NodeKey + TEXT("_")) ||
			MatchKey.EndsWith(TEXT("_") + NodeKey))
		{
			NameScore = FMath::Max(NameScore, 600);
		}
		else if (NodeKey.Contains(MatchKey) || MatchKey.Contains(NodeKey))
		{
			NameScore = FMath::Max(NameScore, 400);
		}
		else if (PathKey.Contains(MatchKey))
		{
			NameScore = FMath::Max(NameScore, 250);
		}
	}
	if (NameScore <= 0)
	{
		return 0;
	}
	if (UnityWeightCount <= 0)
	{
		return NameScore;
	}
	return NameScore + FMath::Max(
		0,
		120 - FMath::Abs(
			Info.BlendShapeNames.Num() - UnityWeightCount) * 4);
}

const FUnityFbxMorphTargetInfo* FindUniqueBaselineFbxMorphTargetInfo(
	const FUnityFbxMorphTargetMap& MorphTargetMap,
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& RendererData,
	const USkeletalMesh* SkeletalMesh)
{
	const TArray<FString> MatchKeys = BuildBaselineInitialMorphMatchKeys(
		Context,
		RendererData,
		SkeletalMesh);
	const FUnityFbxMorphTargetInfo* BestInfo = nullptr;
	int32 BestScore = 0;
	bool bBestScoreIsTied = false;
	for (const FUnityFbxMorphTargetInfo& Info : MorphTargetMap.Meshes)
	{
		const int32 Score = ScoreBaselineFbxMorphTargetInfo(
			Info,
			MatchKeys,
			RendererData.BaselineBlendShapeWeights.Num());
		if (!BestInfo || Score > BestScore)
		{
			BestInfo = &Info;
			BestScore = Score;
			bBestScoreIsTied = false;
		}
		else if (Score == BestScore)
		{
			bBestScoreIsTied = true;
		}
	}
	return BestScore > 0 && !bBestScoreIsTied ? BestInfo : nullptr;
}

const FUnityFbxMorphTargetInfo* FindExactFbxMorphTargetInfoForRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* RendererData,
	USkeletalMesh* SkeletalMesh)
{
	if (!RendererData || !RendererData->Mesh.IsValid() || !SkeletalMesh)
	{
		return nullptr;
	}
	const EUnitySkeletalMeshFbxNodeMatch AssetMatch =
		RendererData->bModelPrefabRendererSection
			? MatchUnityModelRendererToSkeletalMeshFbxNode(
				Context,
				*RendererData,
				SkeletalMesh)
			: MatchUnityMeshSubassetToSkeletalMeshFbxNode(
				Context,
				RendererData->Mesh.Guid,
				RendererData->Mesh.FileId,
				SkeletalMesh);
	if (AssetMatch != EUnitySkeletalMeshFbxNodeMatch::Match)
	{
		return nullptr;
	}

	const FUnityFbxMorphTargetMap* MorphTargetMap = FindOrBuildUnityFbxMorphTargetMap(Context, RendererData->Mesh.Guid);
	if (!MorphTargetMap || MorphTargetMap->Meshes.Num() == 0)
	{
		return nullptr;
	}

	auto FindRendererIdentityMap = [&Context](const FString& Guid)
		-> const TMap<int64, FUnityModelRendererSourceIdentity>*
	{
		if (const TMap<int64, FUnityModelRendererSourceIdentity>* Exact =
			Context.ModelRendererSourceIdentitiesByGuid.Find(Guid))
		{
			return Exact;
		}
		for (const TPair<
				 FString,
				 TMap<int64, FUnityModelRendererSourceIdentity>>& Pair :
			 Context.ModelRendererSourceIdentitiesByGuid)
		{
			if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase))
			{
				return &Pair.Value;
			}
		}
		return nullptr;
	};
	auto FindMeshUidMap = [&Context](const FString& Guid)
		-> const TMap<int64, FString>*
	{
		if (const TMap<int64, FString>* Exact =
			Context.ModelMeshUidsBySubassetFileId.Find(Guid))
		{
			return Exact;
		}
		for (const TPair<FString, TMap<int64, FString>>& Pair :
			 Context.ModelMeshUidsBySubassetFileId)
		{
			if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase))
			{
				return &Pair.Value;
			}
		}
		return nullptr;
	};

	FString ExpectedMeshUid;
	bool bConflictingMeshUid = false;
	FString ExpectedImportedNodeUid;
	bool bConflictingImportedNodeUid = false;
	auto AddExpectedMeshUid = [&ExpectedMeshUid, &bConflictingMeshUid](
		const FString& MeshUid)
	{
		if (MeshUid.IsEmpty())
		{
			return;
		}
		if (ExpectedMeshUid.IsEmpty())
		{
			ExpectedMeshUid = MeshUid;
			return;
		}
		if (!ExpectedMeshUid.Equals(MeshUid, ESearchCase::CaseSensitive))
		{
			bConflictingMeshUid = true;
		}
	};
	auto AddExpectedImportedNodeUid = [
		&ExpectedImportedNodeUid,
		&bConflictingImportedNodeUid](const FString& ImportedNodeUid)
	{
		if (ImportedNodeUid.IsEmpty())
		{
			return;
		}
		if (ExpectedImportedNodeUid.IsEmpty())
		{
			ExpectedImportedNodeUid = ImportedNodeUid;
			return;
		}
		if (!ExpectedImportedNodeUid.Equals(
				ImportedNodeUid,
				ESearchCase::CaseSensitive))
		{
			bConflictingImportedNodeUid = true;
		}
	};

	if (const TMap<int64, FString>* MeshUids =
		FindMeshUidMap(RendererData->Mesh.Guid))
	{
		if (const FString* MeshUid = MeshUids->Find(RendererData->Mesh.FileId))
		{
			AddExpectedMeshUid(*MeshUid);
		}
	}

	auto AddObjectIdentity = [
		RendererData,
		&FindRendererIdentityMap,
		&AddExpectedMeshUid,
		&AddExpectedImportedNodeUid](FUnityObjectRefLite Candidate)
	{
		if (Candidate.FileId == 0)
		{
			return;
		}
		if (Candidate.Guid.IsEmpty())
		{
			Candidate.Guid = RendererData->Mesh.Guid;
		}
		if (!Candidate.Guid.Equals(
				RendererData->Mesh.Guid,
				ESearchCase::IgnoreCase))
		{
			return;
		}
		if (const TMap<int64, FUnityModelRendererSourceIdentity>* Identities =
			FindRendererIdentityMap(Candidate.Guid))
		{
			if (const FUnityModelRendererSourceIdentity* Identity =
				Identities->Find(Candidate.FileId);
				Identity && !Identity->bAmbiguous)
			{
				AddExpectedMeshUid(Identity->MeshUid);
				AddExpectedImportedNodeUid(Identity->ImportedNodeUid);
			}
		}
	};
	AddObjectIdentity(RendererData->CanonicalSourceObject);
	AddObjectIdentity(RendererData->CorrespondingSourceObject);

	if (bConflictingMeshUid || bConflictingImportedNodeUid ||
		(ExpectedMeshUid.IsEmpty() &&
		 ExpectedImportedNodeUid.IsEmpty()))
	{
		return nullptr;
	}

	const FUnityFbxMorphTargetInfo* ExactInfo = nullptr;
	for (const FUnityFbxMorphTargetInfo& Info : MorphTargetMap->Meshes)
	{
		const bool bMatchesMeshUid = ExpectedMeshUid.IsEmpty() ||
			(!Info.MeshUid.IsEmpty() &&
			 Info.MeshUid.Equals(
				 ExpectedMeshUid,
				 ESearchCase::CaseSensitive));
		const bool bMatchesImportedNodeUid =
			ExpectedImportedNodeUid.IsEmpty() ||
			(!Info.ImportedNodeUid.IsEmpty() &&
			 Info.ImportedNodeUid.Equals(
				 ExpectedImportedNodeUid,
				 ESearchCase::CaseSensitive));
		if (!bMatchesMeshUid || !bMatchesImportedNodeUid)
		{
			continue;
		}
		if (ExactInfo)
		{
			// Duplicate exact source UIDs are not a unique source identity.
			return nullptr;
		}
		ExactInfo = &Info;
	}
	return ExactInfo;
}

const FUnityFbxMorphTargetInfo* FindExactFbxMorphTargetInfoForAlias(
	FlilToonUnityPackageImportContext& Context,
	const FUnityCombinedModelPrefabPlacementState& PlacementState,
	const FUnityPrefabObjectAliasData& Alias,
	USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh || Alias.bAmbiguous ||
		Alias.Kind != EUnityPrefabObjectKind::Renderer ||
		Alias.CanonicalFileId == 0 ||
		!Alias.CanonicalGuid.Equals(
			PlacementState.ModelGuid,
			ESearchCase::IgnoreCase) ||
		MatchUnityModelRendererToSkeletalMeshFbxNode(
			Context,
			PlacementState.ModelGuid,
			Alias.CanonicalFileId,
			SkeletalMesh) != EUnitySkeletalMeshFbxNodeMatch::Match)
	{
		return nullptr;
	}

	const FUnityFbxMorphTargetMap* MorphTargetMap =
		FindOrBuildUnityFbxMorphTargetMap(Context, PlacementState.ModelGuid);
	if (!MorphTargetMap || MorphTargetMap->Meshes.IsEmpty())
	{
		return nullptr;
	}

	const TMap<int64, FUnityModelRendererSourceIdentity>* RendererIdentities =
		Context.ModelRendererSourceIdentitiesByGuid.Find(
			PlacementState.ModelGuid);
	if (!RendererIdentities)
	{
		for (const TPair<
				 FString,
				 TMap<int64, FUnityModelRendererSourceIdentity>>& Pair :
			 Context.ModelRendererSourceIdentitiesByGuid)
		{
			if (Pair.Key.Equals(
					PlacementState.ModelGuid,
					ESearchCase::IgnoreCase))
			{
				RendererIdentities = &Pair.Value;
				break;
			}
		}
	}
	const FUnityModelRendererSourceIdentity* RendererIdentity =
		RendererIdentities
			? RendererIdentities->Find(Alias.CanonicalFileId)
			: nullptr;
	if (!RendererIdentity || RendererIdentity->bAmbiguous)
	{
		return nullptr;
	}

	if (RendererIdentity->MeshUid.IsEmpty() &&
		RendererIdentity->ImportedNodeUid.IsEmpty())
	{
		return nullptr;
	}

	const FUnityFbxMorphTargetInfo* ExactInfo = nullptr;
	for (const FUnityFbxMorphTargetInfo& Info : MorphTargetMap->Meshes)
	{
		const bool bMatchesMeshUid = RendererIdentity->MeshUid.IsEmpty() ||
			(!Info.MeshUid.IsEmpty() &&
			 Info.MeshUid.Equals(
				 RendererIdentity->MeshUid,
				 ESearchCase::CaseSensitive));
		const bool bMatchesImportedNodeUid =
			RendererIdentity->ImportedNodeUid.IsEmpty() ||
			(!Info.ImportedNodeUid.IsEmpty() &&
			 Info.ImportedNodeUid.Equals(
				 RendererIdentity->ImportedNodeUid,
				 ESearchCase::CaseSensitive));
		if (!bMatchesMeshUid || !bMatchesImportedNodeUid)
		{
			continue;
		}
		if (ExactInfo)
		{
			return nullptr;
		}
		ExactInfo = &Info;
	}
	return ExactInfo;
}

const FUnityFbxMorphTargetInfo* FindBaselineFbxMorphTargetInfoForRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* RendererData,
	USkeletalMesh* SkeletalMesh)
{
	if (!RendererData || !RendererData->bHasBaselineRendererState ||
		!RendererData->Mesh.IsValid() ||
		FindBestSkeletalMesh(Context, RendererData) != SkeletalMesh)
	{
		return nullptr;
	}

	const FUnityFbxMorphTargetMap* MorphTargetMap =
		FindOrBuildUnityFbxMorphTargetMap(Context, RendererData->Mesh.Guid);
	if (!MorphTargetMap || MorphTargetMap->Meshes.IsEmpty())
	{
		return nullptr;
	}

	FString ExpectedMeshUid;
	const TMap<int64, FString>* MeshUids =
		Context.ModelMeshUidsBySubassetFileId.Find(RendererData->Mesh.Guid);
	if (!MeshUids)
	{
		for (const TPair<FString, TMap<int64, FString>>& Pair :
			 Context.ModelMeshUidsBySubassetFileId)
		{
			if (Pair.Key.Equals(
					RendererData->Mesh.Guid,
					ESearchCase::IgnoreCase))
			{
				MeshUids = &Pair.Value;
				break;
			}
		}
	}
	if (MeshUids)
	{
		ExpectedMeshUid = MeshUids->FindRef(RendererData->Mesh.FileId);
	}
	if (!ExpectedMeshUid.IsEmpty())
	{
		const FUnityFbxMorphTargetInfo* Match = nullptr;
		for (const FUnityFbxMorphTargetInfo& Info : MorphTargetMap->Meshes)
		{
			if (!Info.MeshUid.Equals(
					ExpectedMeshUid,
					ESearchCase::CaseSensitive))
			{
				continue;
			}
			if (Match)
			{
				return nullptr;
			}
			Match = &Info;
		}
		if (Match)
		{
			return Match;
		}
	}

	const TMap<int64, FString>* ObjectPaths =
		Context.ModelObjectPathsByGuid.Find(RendererData->Mesh.Guid);
	if (!ObjectPaths)
	{
		for (const TPair<FString, TMap<int64, FString>>& Pair :
			 Context.ModelObjectPathsByGuid)
		{
			if (Pair.Key.Equals(
					RendererData->Mesh.Guid,
					ESearchCase::IgnoreCase))
			{
				ObjectPaths = &Pair.Value;
				break;
			}
		}
	}
	TSet<FString> ExpectedPathKeys;
	auto AddPath = [ObjectPaths, &ExpectedPathKeys](const FUnityObjectRefLite& Object)
	{
		if (!ObjectPaths || Object.FileId == 0)
		{
			return;
		}
		if (const FString* Path = ObjectPaths->Find(Object.FileId))
		{
			const FString Key = NormalizeInitialMorphNodePath(*Path);
			if (!Key.IsEmpty())
			{
				ExpectedPathKeys.Add(Key);
			}
		}
	};
	AddPath(RendererData->CanonicalSourceObject);
	AddPath(RendererData->CorrespondingSourceObject);
	AddPath(RendererData->Mesh);
	if (!ExpectedPathKeys.IsEmpty())
	{
		const FUnityFbxMorphTargetInfo* Match = nullptr;
		for (const FUnityFbxMorphTargetInfo& Info : MorphTargetMap->Meshes)
		{
			if (!ExpectedPathKeys.Contains(
					NormalizeInitialMorphNodePath(Info.NodePath)))
			{
				continue;
			}
			if (Match)
			{
				// Duplicate exact source paths are not a safe baseline identity.
				return nullptr;
			}
			Match = &Info;
		}
		if (Match)
		{
			return Match;
		}
	}

	// Exact provenance is required for Prefab differences, but the immutable
	// source baseline keeps the importer's established unique name/count binding.
	// Ties and zero-score candidates remain unresolved and are never chosen by
	// iteration or import order.
	return FindUniqueBaselineFbxMorphTargetInfo(
		*MorphTargetMap,
		Context,
		*RendererData,
		SkeletalMesh);
}

/** A Unity blend shape as a renderer names it. */
struct FUnityBlendShapeName
{
	FString MorphName;
	FString Attribute;
	FString Path;
};

FString NormalizeMorphTargetLookupKey(FString Name)
{
	Name = StripUnityYamlScalar(Name);
	Name.TrimStartAndEndInline();
	if (Name.StartsWith(TEXT("blendShape."), ESearchCase::IgnoreCase))
	{
		Name.RightChopInline(11);
		Name.TrimStartAndEndInline();
	}
	Name = MakeSafeObjectName(Name);
	Name.ReplaceInline(TEXT("-"), TEXT("_"));
	Name.ReplaceInline(TEXT(" "), TEXT("_"));
	return Name.ToLower();
}

void AddMorphTargetLookupAlias(TMap<FString, FName>& Lookup, const FString& Alias, FName MorphTargetName)
{
	const FString Key = NormalizeMorphTargetLookupKey(Alias);
	if (!Key.IsEmpty())
	{
		Lookup.FindOrAdd(Key, MorphTargetName);
	}
}

TMap<FString, FName> BuildMorphTargetLookup(const TSet<FName>& MorphTargetNames)
{
	TMap<FString, FName> Lookup;
	for (const FName MorphTargetName : MorphTargetNames)
	{
		const FString Name = MorphTargetName.ToString();
		AddMorphTargetLookupAlias(Lookup, Name, MorphTargetName);

		const TCHAR* Separators[] = { TEXT("."), TEXT(":"), TEXT("|") };
		for (const TCHAR* Separator : Separators)
		{
			FString Prefix;
			FString Suffix;
			if (Name.Split(Separator, &Prefix, &Suffix, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
			{
				AddMorphTargetLookupAlias(Lookup, Suffix, MorphTargetName);
			}
		}
	}
	return Lookup;
}

FName ResolveImportedMorphTargetName(
	const TSet<FName>& MorphTargetNames,
	const TMap<FString, FName>& MorphTargetLookup,
	const FUnityBlendShapeName& MorphCurve)
{
	const FName ExactName(*MorphCurve.MorphName);
	if (MorphTargetNames.Contains(ExactName))
	{
		return ExactName;
	}

	const FName SafeName(*MakeSafeObjectName(MorphCurve.MorphName));
	if (MorphTargetNames.Contains(SafeName))
	{
		return SafeName;
	}

	TArray<FString> Aliases;
	Aliases.Add(MorphCurve.MorphName);
	Aliases.Add(MorphCurve.Attribute);
	if (!MorphCurve.Path.IsEmpty())
	{
		Aliases.Add(MorphCurve.Path + TEXT(".") + MorphCurve.MorphName);
		Aliases.Add(MorphCurve.Path + TEXT("_") + MorphCurve.MorphName);
		Aliases.Add(MorphCurve.Path + TEXT("__") + MorphCurve.MorphName);
	}

	for (const FString& Alias : Aliases)
	{
		if (const FName* ResolvedName = MorphTargetLookup.Find(NormalizeMorphTargetLookupKey(Alias)))
		{
			return *ResolvedName;
		}
	}

	const FString MorphKey = NormalizeMorphTargetLookupKey(MorphCurve.MorphName);
	const FString PathKey = NormalizeMorphTargetLookupKey(MorphCurve.Path);
	for (const FName MorphTargetName : MorphTargetNames)
	{
		const FString TargetKey = NormalizeMorphTargetLookupKey(MorphTargetName.ToString());
		if (TargetKey.EndsWith(TEXT("_") + MorphKey) ||
			TargetKey.EndsWith(TEXT("__") + MorphKey) ||
			(!PathKey.IsEmpty() && TargetKey == PathKey + TEXT("_") + MorphKey) ||
			(!PathKey.IsEmpty() && TargetKey == PathKey + TEXT("__") + MorphKey))
		{
			return MorphTargetName;
		}
	}

	return NAME_None;
}

FName ResolveExactInitialMorphTargetName(
	const TSet<FName>& MorphTargetNames,
	const FString& ImportedTargetName)
{
	const FName ExactName(*ImportedTargetName);
	return MorphTargetNames.Contains(ExactName) ? ExactName : NAME_None;
}

FName ResolveBaselineInitialMorphTargetName(
	const TSet<FName>& MorphTargetNames,
	const TMap<FString, FName>& MorphTargetLookup,
	const FUnityPrefabRendererData* RendererData,
	const FString& UnityBlendShapeName)
{
	FUnityBlendShapeName MorphCurve;
	MorphCurve.Path = RendererData ? RendererData->RendererPath : FString();
	MorphCurve.Attribute = TEXT("blendShape.") + UnityBlendShapeName;
	MorphCurve.MorphName = UnityBlendShapeName;
	return ResolveImportedMorphTargetName(
		MorphTargetNames,
		MorphTargetLookup,
		MorphCurve);
}

bool AreBlendShapeWeightArraysEquivalent(
	const TArray<float>& A,
	const TArray<float>& B)
{
	if (A.Num() != B.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		if (!FMath::IsNearlyEqual(A[Index], B[Index]))
		{
			return false;
		}
	}
	return true;
}

bool HasEffectivePrefabBlendShapeDifference(
	const FUnityPrefabRendererData& Renderer,
	const TArray<float>& BlendShapeWeights)
{
	return Renderer.bHasBaselineRendererState &&
		!AreBlendShapeWeightArraysEquivalent(
			BlendShapeWeights,
			Renderer.BaselineBlendShapeWeights);
}

bool HasAnyNonZeroBlendShapeWeight(const TArray<float>& BlendShapeWeights)
{
	for (const float Weight : BlendShapeWeights)
	{
		if (!FMath::IsNearlyZero(Weight))
		{
			return true;
		}
	}
	return false;
}

TArray<float> ResolveUnityBlendShapeFrameWeights(
	const FUnityFbxMorphTargetInfo::FChannel& Channel,
	const float UnityWeight)
{
	const int32 TargetCount = Channel.ImportedTargetNames.Num();
	TArray<float> ResolvedWeights;
	ResolvedWeights.SetNumZeroed(TargetCount);
	if (TargetCount == 0 || FMath::IsNearlyZero(UnityWeight))
	{
		return ResolvedWeights;
	}

	struct FControlFrame
	{
		float FullWeight = 0.0f;
		int32 TargetIndex = INDEX_NONE;
	};

	TArray<FControlFrame> Frames;
	Frames.Reserve(TargetCount + 1);
	Frames.Add(FControlFrame{0.0f, INDEX_NONE}); // FBX/Unity's implicit undeformed base frame.
	for (int32 TargetIndex = 0; TargetIndex < TargetCount; ++TargetIndex)
	{
		const float FallbackFullWeight =
			100.0f * static_cast<float>(TargetIndex + 1) / static_cast<float>(TargetCount);
		const float FullWeight = Channel.FullWeights.IsValidIndex(TargetIndex)
			? Channel.FullWeights[TargetIndex]
			: FallbackFullWeight;
		Frames.Add(FControlFrame{FMath::IsFinite(FullWeight) ? FullWeight : FallbackFullWeight, TargetIndex});
	}
	Frames.StableSort([](const FControlFrame& A, const FControlFrame& B)
	{
		return A.FullWeight < B.FullWeight;
	});

	const float ClampedWeight = FMath::Clamp(UnityWeight, Frames[0].FullWeight, Frames.Last().FullWeight);
	for (const FControlFrame& Frame : Frames)
	{
		if (FMath::IsNearlyEqual(ClampedWeight, Frame.FullWeight))
		{
			if (Frame.TargetIndex != INDEX_NONE)
			{
				ResolvedWeights[Frame.TargetIndex] = 1.0f;
			}
			return ResolvedWeights;
		}
	}

	int32 UpperFrameIndex = 1;
	while (UpperFrameIndex < Frames.Num() && Frames[UpperFrameIndex].FullWeight < ClampedWeight)
	{
		++UpperFrameIndex;
	}
	UpperFrameIndex = FMath::Clamp(UpperFrameIndex, 1, Frames.Num() - 1);
	const FControlFrame& LowerFrame = Frames[UpperFrameIndex - 1];
	const FControlFrame& UpperFrame = Frames[UpperFrameIndex];
	const float Range = UpperFrame.FullWeight - LowerFrame.FullWeight;
	if (FMath::IsNearlyZero(Range))
	{
		if (UpperFrame.TargetIndex != INDEX_NONE)
		{
			ResolvedWeights[UpperFrame.TargetIndex] = 1.0f;
		}
		return ResolvedWeights;
	}

	const float UpperAlpha = FMath::Clamp((ClampedWeight - LowerFrame.FullWeight) / Range, 0.0f, 1.0f);
	if (LowerFrame.TargetIndex != INDEX_NONE)
	{
		ResolvedWeights[LowerFrame.TargetIndex] = 1.0f - UpperAlpha;
	}
	if (UpperFrame.TargetIndex != INDEX_NONE)
	{
		ResolvedWeights[UpperFrame.TargetIndex] = UpperAlpha;
	}
	return ResolvedWeights;
}

TMap<FName, float> ResolveInitialMorphCurvesForResolvedFbxInfo(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FUnityFbxMorphTargetInfo* FbxMorphInfo,
	const TArray<float>& BlendShapeWeights,
	bool bUseBaselineNameResolution,
	const FUnityPrefabRendererData* BaselineRendererData,
	const FString& SourceGuid,
	const FString& SourcePath,
	const FString& ReportLabel)
{
	TMap<FName, float> InitialMorphCurves;
	if (!SkeletalMesh ||
		!HasAnyNonZeroBlendShapeWeight(BlendShapeWeights))
	{
		return InitialMorphCurves;
	}

	TSet<FName> AvailableMorphTargets;
	for (const TObjectPtr<UMorphTarget>& MorphTarget :
		 SkeletalMesh->GetMorphTargets())
	{
		if (MorphTarget)
		{
			AvailableMorphTargets.Add(MorphTarget->GetFName());
		}
	}
	if (AvailableMorphTargets.IsEmpty())
	{
		return InitialMorphCurves;
	}
	if (!FbxMorphInfo)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("InitialMorphTargetNameMapMissing"),
			FString::Printf(
				TEXT("%s: could not resolve FBX blend shape name order for %s. Initial morph target values were skipped to avoid assigning them to the wrong curves."),
				*ReportLabel,
				*SkeletalMesh->GetName()),
			SourceGuid,
			SourcePath,
			SkeletalMesh);
		return InitialMorphCurves;
	}
	if (bUseBaselineNameResolution && !BaselineRendererData)
	{
		return InitialMorphCurves;
	}

	const TMap<FString, FName> BaselineMorphTargetLookup =
		bUseBaselineNameResolution
			? BuildMorphTargetLookup(AvailableMorphTargets)
			: TMap<FString, FName>();
	const int32 FbxChannelCount =
		!FbxMorphInfo->BlendShapeChannels.IsEmpty()
			? FbxMorphInfo->BlendShapeChannels.Num()
			: FbxMorphInfo->BlendShapeNames.Num();
	if (BlendShapeWeights.Num() > FbxChannelCount)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("InitialMorphTargetCountMismatch"),
			FString::Printf(
				TEXT("%s: Unity blend shape weight array (%d) exceeds the FBX blend shape channel count (%d) for %s/%s. Matching indices will be used."),
				*ReportLabel,
				BlendShapeWeights.Num(),
				FbxChannelCount,
				*SkeletalMesh->GetName(),
				*FbxMorphInfo->NodeName),
			SourceGuid,
			SourcePath,
			SkeletalMesh);
	}

	int32 UnresolvedMorphCount = 0;
	const int32 Count = FMath::Min(
		BlendShapeWeights.Num(),
		FbxChannelCount);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float UnityWeight = BlendShapeWeights[Index];
		if (FMath::IsNearlyZero(UnityWeight))
		{
			continue;
		}

		FUnityFbxMorphTargetInfo::FChannel FallbackChannel;
		const FUnityFbxMorphTargetInfo::FChannel* Channel =
			FbxMorphInfo->BlendShapeChannels.IsValidIndex(Index)
				? &FbxMorphInfo->BlendShapeChannels[Index]
				: nullptr;
		if (!Channel && FbxMorphInfo->BlendShapeNames.IsValidIndex(Index))
		{
			FallbackChannel.ChannelName = FbxMorphInfo->BlendShapeNames[Index];
			FallbackChannel.ImportedTargetNames.Add(
				FbxMorphInfo->BlendShapeNames[Index]);
			FallbackChannel.FullWeights.Add(100.0f);
			Channel = &FallbackChannel;
		}
		if (!Channel)
		{
			++UnresolvedMorphCount;
			continue;
		}

		const TArray<float> FrameWeights =
			ResolveUnityBlendShapeFrameWeights(*Channel, UnityWeight);
		for (int32 TargetIndex = 0;
			 TargetIndex < FrameWeights.Num();
			 ++TargetIndex)
		{
			const float FrameWeight = FrameWeights[TargetIndex];
			if (FMath::IsNearlyZero(FrameWeight) ||
				!Channel->ImportedTargetNames.IsValidIndex(TargetIndex))
			{
				continue;
			}

			const FName MorphTargetName = bUseBaselineNameResolution
				? ResolveBaselineInitialMorphTargetName(
					AvailableMorphTargets,
					BaselineMorphTargetLookup,
					BaselineRendererData,
					Channel->ImportedTargetNames[TargetIndex])
				: ResolveExactInitialMorphTargetName(
					AvailableMorphTargets,
					Channel->ImportedTargetNames[TargetIndex]);
			if (MorphTargetName.IsNone())
			{
				++UnresolvedMorphCount;
				continue;
			}
			InitialMorphCurves.Add(MorphTargetName, FrameWeight);
		}
	}

	if (UnresolvedMorphCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("InitialMorphTargetNameUnresolved"),
			FString::Printf(
				TEXT("%s: skipped %d initial blend shape weights because their FBX names could not be resolved to imported MorphTargets for %s."),
				*ReportLabel,
				UnresolvedMorphCount,
				*SkeletalMesh->GetName()),
			SourceGuid,
			SourcePath,
			SkeletalMesh);
	}
	return InitialMorphCurves;
}

TMap<FName, float> ResolveInitialMorphCurvesForWeightSet(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FUnityPrefabRendererData* RendererData,
	const TArray<float>& BlendShapeWeights,
	const FString& ReportLabel)
{
	TMap<FName, float> InitialMorphCurves;
	if (!SkeletalMesh || !RendererData)
	{
		return InitialMorphCurves;
	}

	const bool bHasEffectivePrefabDifference =
		HasEffectivePrefabBlendShapeDifference(
			*RendererData,
			BlendShapeWeights);
	const TArray<float>* ResolvedBlendShapeWeights =
		RendererData->bHasBaselineRendererState &&
		!bHasEffectivePrefabDifference
			? &RendererData->BaselineBlendShapeWeights
			: &BlendShapeWeights;
	bool bUseBaselineNameResolution =
		RendererData->bHasBaselineRendererState &&
		!bHasEffectivePrefabDifference;
	const FUnityFbxMorphTargetInfo* FbxMorphInfo = nullptr;
	if (bHasEffectivePrefabDifference ||
		!RendererData->bHasBaselineRendererState)
	{
		FbxMorphInfo = FindExactFbxMorphTargetInfoForRenderer(
			Context,
			RendererData,
			SkeletalMesh);
	}
	else
	{
		FbxMorphInfo = FindBaselineFbxMorphTargetInfoForRenderer(
			Context,
			RendererData,
			SkeletalMesh);
		if (!FbxMorphInfo)
		{
			// Exact provenance is also a valid baseline identity. It is merely not
			// required for the established baseline name-resolution behavior.
			FbxMorphInfo = FindExactFbxMorphTargetInfoForRenderer(
				Context,
				RendererData,
				SkeletalMesh);
		}
	}
	if (!FbxMorphInfo && bHasEffectivePrefabDifference)
	{
		// Failure to authorize an exact Prefab difference must not erase a
		// previously supported Renderer baseline. Use only the pre-differential
		// weights and their baseline name mapping in this fallback.
		FbxMorphInfo = FindBaselineFbxMorphTargetInfoForRenderer(
			Context,
			RendererData,
			SkeletalMesh);
		ResolvedBlendShapeWeights =
			&RendererData->BaselineBlendShapeWeights;
		bUseBaselineNameResolution = true;
	}
	return ResolveInitialMorphCurvesForResolvedFbxInfo(
		Context,
		SkeletalMesh,
		FbxMorphInfo,
		*ResolvedBlendShapeWeights,
		bUseBaselineNameResolution,
		RendererData,
		RendererData->Source ? RendererData->Source->UnityGuid : FString(),
		RendererData->Source ? RendererData->Source->UnityPath : FString(),
		ReportLabel);
}

USkeletalMesh* ResolveSkeletalMeshForInitialMorphRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer,
	bool bRequireExactPrefabBinding,
	bool& bOutCanUseRequestedWeights)
{
	bOutCanUseRequestedWeights = true;
	if (!Renderer)
	{
		return FindBestSkeletalMesh(Context, Renderer);
	}
	if (!Renderer->Mesh.IsValid())
	{
		return nullptr;
	}
	if (!Renderer->bModelPrefabRendererSection)
	{
		return FindBestSkeletalMesh(Context, Renderer);
	}
	if (!bRequireExactPrefabBinding)
	{
		// Exact FBX-node provenance authorizes a Prefab difference. It is not a
		// prerequisite for retaining the deterministic pre-differential binding.
		return FindBestSkeletalMesh(Context, Renderer);
	}

	TArray<USkeletalMesh*> CandidateMeshes;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair :
		 Context.SkeletalMeshesByGuid)
	{
		if (!Pair.Key.Equals(Renderer->Mesh.Guid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (USkeletalMesh* CandidateMesh : Pair.Value)
		{
			if (CandidateMesh)
			{
				CandidateMeshes.AddUnique(CandidateMesh);
			}
		}
	}

	USkeletalMesh* ExactMesh = nullptr;
	bool bHasUnresolvedCandidate = false;
	bool bHasMultipleExactMatches = false;
	for (USkeletalMesh* CandidateMesh : CandidateMeshes)
	{
		switch (MatchUnityModelRendererToSkeletalMeshFbxNode(
			Context,
			*Renderer,
			CandidateMesh))
		{
		case EUnitySkeletalMeshFbxNodeMatch::Match:
			if (ExactMesh && ExactMesh != CandidateMesh)
			{
				bHasMultipleExactMatches = true;
			}
			else
			{
				ExactMesh = CandidateMesh;
			}
			break;
		case EUnitySkeletalMeshFbxNodeMatch::Unresolved:
			bHasUnresolvedCandidate = true;
			break;
		case EUnitySkeletalMeshFbxNodeMatch::NoMatch:
			break;
		}
	}
	if (ExactMesh && !bHasMultipleExactMatches &&
		!bHasUnresolvedCandidate)
	{
		return ExactMesh;
	}

	const FString RendererLabel = Renderer->RendererPath.IsEmpty()
		? Renderer->Name
		: Renderer->RendererPath;
	if (Renderer->bHasBaselineRendererState)
	{
		if (USkeletalMesh* BaselineMesh =
				FindBestSkeletalMesh(Context, Renderer))
		{
			// The requested differential is not authorized, but dropping this row
			// would also erase a valid initial-morph baseline. Tell the caller to
			// feed only the immutable baseline weights to the normal name resolver.
			bOutCanUseRequestedWeights = false;
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("InitialMorphPrefabDifferenceFbxNodeUnresolved"),
				FString::Printf(
					TEXT("%s could not authorize its Prefab blend-shape difference against exactly one of %d SkeletalMeshes by FBX scene-node provenance. Its baseline initial morph values were retained."),
					*RendererLabel,
					CandidateMeshes.Num()),
				Renderer->Source ? Renderer->Source->UnityGuid : FString(),
				Renderer->Source ? Renderer->Source->UnityPath : FString());
			return BaselineMesh;
		}
	}
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Warning,
		TEXT("InitialMorphSkeletalMeshFbxNodeUnresolved"),
		FString::Printf(
			TEXT("%s could not be bound to exactly one of %d SkeletalMeshes by FBX scene-node provenance. Its initial morph values were skipped."),
			*RendererLabel,
			CandidateMeshes.Num()),
		Renderer->Source ? Renderer->Source->UnityGuid : FString(),
		Renderer->Source ? Renderer->Source->UnityPath : FString());
	return nullptr;
}

TArray<const FUnityPrefabRendererData*> FindInitialMorphSourceRenderers(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* PreferredRenderer)
{
	TArray<const FUnityPrefabRendererData*> SourceRenderers;
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		const bool bHasMorphState = Renderer &&
			(HasAnyNonZeroBlendShapeWeight(Renderer->BlendShapeWeights) ||
			 (Renderer->bHasBaselineRendererState &&
			  HasAnyNonZeroBlendShapeWeight(
				  Renderer->BaselineBlendShapeWeights)));
		bool bUseFinalVisibility = Renderer &&
			Renderer->bSynthesizedFromModelPrefab &&
			Renderer->bHasResolvedFinalVisibility;
		if (Renderer && !Renderer->bSynthesizedFromModelPrefab)
		{
			const EUnitySkeletalMeshFbxNodeMatch Match =
				Renderer->bModelPrefabRendererSection
					? MatchUnityModelRendererToSkeletalMeshFbxNode(
						Context,
						*Renderer,
						SkeletalMesh)
					: MatchUnityMeshSubassetToSkeletalMeshFbxNode(
						Context,
						Renderer->Mesh.Guid,
						Renderer->Mesh.FileId,
						SkeletalMesh);
			bUseFinalVisibility =
				Renderer->bHasResolvedFinalVisibility &&
				Match == EUnitySkeletalMeshFbxNodeMatch::Match;
		}
		const bool bRendererVisible = Renderer &&
			(bUseFinalVisibility
				? Renderer->IsVisible()
				: Renderer->bHasBaselineRendererState
					? Renderer->bBaselineActive &&
						Renderer->bBaselineRendererEnabled
					: !Renderer->bModelPrefabRendererSection &&
						Renderer->IsVisible());
		if (!Renderer || !bRendererVisible || !Renderer->bSkinned ||
			!bHasMorphState)
		{
			continue;
		}
		SourceRenderers.AddUnique(Renderer);
	}

	// Keep the preferred renderer first and use stable source identity for the
	// remaining nodes so contribution conflicts are repeatable.
	SourceRenderers.StableSort([PreferredRenderer](const FUnityPrefabRendererData& A, const FUnityPrefabRendererData& B)
	{
		const bool bAIsPreferred = &A == PreferredRenderer;
		const bool bBIsPreferred = &B == PreferredRenderer;
		if (bAIsPreferred != bBIsPreferred)
		{
			return bAIsPreferred;
		}

		const FString ASourcePath = A.Source ? A.Source->UnityPath : FString();
		const FString BSourcePath = B.Source ? B.Source->UnityPath : FString();
		const int32 SourceCompare = ASourcePath.Compare(BSourcePath, ESearchCase::IgnoreCase);
		if (SourceCompare != 0)
		{
			return SourceCompare < 0;
		}

		const int32 PathCompare = A.RendererPath.Compare(B.RendererPath, ESearchCase::IgnoreCase);
		if (PathCompare != 0)
		{
			return PathCompare < 0;
		}
		return A.UnityFileId < B.UnityFileId;
	});
	return SourceRenderers;
}

TMap<FName, float> ResolveInitialMorphCurvesForSkeletalMesh(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* PreferredRenderer,
	const FString& ReportLabel,
	int32& OutContributingRendererCount)
{
	TMap<FName, float> InitialMorphCurves;
	OutContributingRendererCount = 0;

	TSet<const void*> ContributingSources;
	TSet<FName> AmbiguousMorphCurves;
	TMap<FName, bool> MorphCurveUsesPrefabDifference;

	auto MergeResolvedContribution = [
		&Context,
		SkeletalMesh,
		&ReportLabel,
		&InitialMorphCurves,
		&ContributingSources,
		&AmbiguousMorphCurves,
		&MorphCurveUsesPrefabDifference](
			const void* OwnerIdentity,
			const FString& SourceLabel,
			const FString& SourceGuid,
			const FString& SourcePath,
			bool bUsesPrefabDifference,
			const TMap<FName, float>& ContributionCurves)
	{
		if (ContributionCurves.IsEmpty())
		{
			return;
		}

		ContributingSources.Add(OwnerIdentity);
		for (const TPair<FName, float>& Curve : ContributionCurves)
		{
			if (AmbiguousMorphCurves.Contains(Curve.Key))
			{
				continue;
			}
			if (const float* ExistingValue = InitialMorphCurves.Find(Curve.Key))
			{
				bool& bExistingUsesPrefabDifference =
					MorphCurveUsesPrefabDifference.FindChecked(Curve.Key);
				if (!FMath::IsNearlyEqual(*ExistingValue, Curve.Value))
				{
					if (!bExistingUsesPrefabDifference &&
						!bUsesPrefabDifference)
					{
						// This is the established no-override behavior: two source
						// renderers can collapse onto one imported curve name, and the
						// stable preferred/source ordering selects the earlier baseline.
						AddDiagnostic(
							Context,
							ElilToonUnityPackageDiagnosticSeverity::Warning,
							TEXT("InitialMorphTargetBaselineConflict"),
							FString::Printf(
								TEXT("%s: baseline Unity morph source %s resolves %s to %g, but the deterministic earlier baseline resolves it to %g. The earlier baseline value was retained."),
								*ReportLabel,
								*SourceLabel,
								*Curve.Key.ToString(),
								Curve.Value,
								*ExistingValue),
							SourceGuid,
							SourcePath,
							SkeletalMesh);
						continue;
					}
					InitialMorphCurves.Remove(Curve.Key);
					MorphCurveUsesPrefabDifference.Remove(Curve.Key);
					AmbiguousMorphCurves.Add(Curve.Key);
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("InitialMorphTargetConflict"),
						FString::Printf(
							TEXT("%s: active Unity morph source %s resolves %s to %g, but another exact source resolves it to %g. The ambiguous morph default was skipped."),
							*ReportLabel,
							*SourceLabel,
							*Curve.Key.ToString(),
							Curve.Value,
							*ExistingValue),
						SourceGuid,
						SourcePath,
						SkeletalMesh);
				}
				else
				{
					bExistingUsesPrefabDifference |= bUsesPrefabDifference;
				}
				continue;
			}
			InitialMorphCurves.Add(Curve.Key, Curve.Value);
			MorphCurveUsesPrefabDifference.Add(
				Curve.Key,
				bUsesPrefabDifference);
		}
	};
	auto MergeRendererContribution = [
		&Context,
		SkeletalMesh,
		&ReportLabel,
		&MergeResolvedContribution](
			const FUnityPrefabRendererData* Renderer,
			const FString& SourceLabel)
	{
		if (!Renderer)
		{
			return;
		}
		const bool bHasEffectivePrefabDifference =
			HasEffectivePrefabBlendShapeDifference(
				*Renderer,
				Renderer->BlendShapeWeights);
		const bool bRequireExactPrefabBinding =
			!Renderer->bHasBaselineRendererState ||
			bHasEffectivePrefabDifference;
		bool bCanUseRequestedWeights = true;
		if (ResolveSkeletalMeshForInitialMorphRenderer(
				Context,
				Renderer,
				bRequireExactPrefabBinding,
				bCanUseRequestedWeights) != SkeletalMesh)
		{
			return;
		}
		const TArray<float>& AuthorizedWeights =
			bCanUseRequestedWeights
				? Renderer->BlendShapeWeights
				: Renderer->BaselineBlendShapeWeights;
		const bool bUsesPrefabDifference =
			bCanUseRequestedWeights &&
			(!Renderer->bHasBaselineRendererState ||
			 bHasEffectivePrefabDifference);
		const TMap<FName, float> Curves =
			ResolveInitialMorphCurvesForWeightSet(
				Context,
				SkeletalMesh,
				Renderer,
				AuthorizedWeights,
				ReportLabel + TEXT("/") + SourceLabel);
		MergeResolvedContribution(
			Renderer,
			SourceLabel,
			Renderer->Source ? Renderer->Source->UnityGuid : FString(),
			Renderer->Source ? Renderer->Source->UnityPath : FString(),
			bUsesPrefabDifference,
			Curves);
	};

	FUnityCombinedModelPrefabPlacementState PlacementState;
	const bool bHasCanonicalPlacementState =
		PreferredRenderer &&
		BuildUnityCombinedModelPrefabPlacementState(
			Context,
			PreferredRenderer,
			PlacementState) &&
		(!PlacementState.RendererAliasesByCanonicalFileId.IsEmpty() ||
		 !PlacementState.AmbiguousCanonicalRendererFileIds.IsEmpty());
	TSet<int64> CanonicallyHandledRendererFileIds;
	if (bHasCanonicalPlacementState)
	{
		for (const FUnityPrefabObjectAliasData* Alias :
			 PlacementState.GetRendererAliases())
		{
			bool bVisible = false;
			TArray<float> Weights;
			if (!Alias ||
				MatchUnityModelRendererToSkeletalMeshFbxNode(
					Context,
					PlacementState.ModelGuid,
					Alias->CanonicalFileId,
					SkeletalMesh) != EUnitySkeletalMeshFbxNodeMatch::Match)
			{
				continue;
			}
			if (!ResolveUnityPrefabAliasFinalVisibility(*Alias, bVisible))
			{
				// The projected Renderer row retains the immutable baseline for this
				// unresolved alias. Do not suppress that fallback merely because some
				// other canonical Renderer in the placement was resolved.
				continue;
			}
			if (!bVisible)
			{
				CanonicallyHandledRendererFileIds.Add(Alias->CanonicalFileId);
				continue;
			}
			if (!BuildUnityPrefabAliasBlendShapeWeights(*Alias, Weights))
			{
				continue;
			}
			if (!HasAnyNonZeroBlendShapeWeight(Weights))
			{
				// An exact empty/zero final array removes this Renderer as a morph
				// source; no channel-name lookup is needed to prove that fact.
				CanonicallyHandledRendererFileIds.Add(Alias->CanonicalFileId);
				continue;
			}

			const FUnityFbxMorphTargetInfo* ExactMorphInfo =
				FindExactFbxMorphTargetInfoForAlias(
					Context,
					PlacementState,
					*Alias,
					SkeletalMesh);
			if (!ExactMorphInfo)
			{
				continue;
			}
			CanonicallyHandledRendererFileIds.Add(Alias->CanonicalFileId);

			const FString SourceLabel = FString::Printf(
				TEXT("Renderer:%lld"),
				Alias->CanonicalFileId);
			const TMap<FName, float> Curves =
				ResolveInitialMorphCurvesForResolvedFbxInfo(
					Context,
					SkeletalMesh,
					ExactMorphInfo,
					Weights,
					false,
					nullptr,
					PlacementState.AssetGuid,
					PlacementState.Carrier && PlacementState.Carrier->Source
						? PlacementState.Carrier->Source->UnityPath
						: FString(),
					ReportLabel + TEXT("/") + SourceLabel);
			MergeResolvedContribution(
				Alias,
				SourceLabel,
				PlacementState.AssetGuid,
				PlacementState.Carrier && PlacementState.Carrier->Source
					? PlacementState.Carrier->Source->UnityPath
					: FString(),
				true,
				Curves);
		}
	}

	for (const FUnityPrefabRendererData* Renderer : FindInitialMorphSourceRenderers(
			Context,
			SkeletalMesh,
			Renderers,
			PreferredRenderer))
	{
		int64 CanonicalRendererFileId = 0;
		if (Renderer && Renderer->CanonicalSourceObject.FileId != 0 &&
			Renderer->CanonicalSourceObject.Guid.Equals(
				PlacementState.ModelGuid,
				ESearchCase::IgnoreCase))
		{
			CanonicalRendererFileId =
				Renderer->CanonicalSourceObject.FileId;
		}
		const bool bSameCanonicalPlacement =
			bHasCanonicalPlacementState && Renderer && Renderer->Source &&
			Renderer->Source->UnityGuid.Equals(
				PlacementState.AssetGuid,
				ESearchCase::IgnoreCase) &&
			Renderer->PrefabInstanceIdentity.Equals(
				PlacementState.PrefabInstanceIdentity,
				ESearchCase::IgnoreCase);
		const bool bCoveredByCanonicalPlacement =
			(bHasCanonicalPlacementState &&
			 PlacementState.IsPlacementCarrier(Renderer)) ||
			(bSameCanonicalPlacement &&
			 Renderer->bModelPrefabRendererSection &&
			 CanonicallyHandledRendererFileIds.Contains(
				 CanonicalRendererFileId));
		if (bCoveredByCanonicalPlacement)
		{
			continue;
		}
		const FString RendererLabel = Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath;
		MergeRendererContribution(Renderer, RendererLabel);
	}
	OutContributingRendererCount = ContributingSources.Num();
	return InitialMorphCurves;
}

TMap<FName, float> ResolveInitialMorphDefaults(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* PreferredRenderer,
	const FString& ReportLabel)
{
	if (!SkeletalMesh)
	{
		return {};
	}

	int32 ContributingRendererCount = 0;
	TMap<FName, float> InitialMorphCurves = ResolveInitialMorphCurvesForSkeletalMesh(
		Context,
		SkeletalMesh,
		Renderers,
		PreferredRenderer,
		ReportLabel,
		ContributingRendererCount);

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("InitialMorphDefaultsResolved"),
		FString::Printf(
			TEXT("%s: resolved %d initial morph defaults from %d active Unity renderers for %s."),
			*ReportLabel,
			InitialMorphCurves.Num(),
			ContributingRendererCount,
			*SkeletalMesh->GetName()),
		PreferredRenderer && PreferredRenderer->Source
			? PreferredRenderer->Source->UnityGuid
			: FString(),
		PreferredRenderer && PreferredRenderer->Source
			? PreferredRenderer->Source->UnityPath
			: FString(),
		SkeletalMesh);
	return InitialMorphCurves;
}

}
