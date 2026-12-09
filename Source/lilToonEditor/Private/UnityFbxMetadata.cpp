#include "UnityFbxAssetImporter.h"
#include "UnityFbxAssetImporterInternal.h"

#include "UnityAssetImportUtilities.h"
#include "UnityInterchangeBoneIdentityPipeline.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabParser.h"
#include "UnityRawFbxMetadataReader.h"
#include "UnityYamlPrimitives.h"

#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "IAssetTools.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

#include "Editor/EditorPerProjectUserSettings.h"
#include "Fbx/InterchangeFbxTranslator.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericAssetsPipelineSharedSettings.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeGenericTexturePipeline.h"
#include "InterchangeManager.h"

#include <initializer_list>

namespace
{
constexpr const TCHAR* UnityModelImporterRootPath = TEXT("//RootNode/root");

bool FbxLookupKeyContainsAnyToken(const FString& LookupKey, std::initializer_list<const TCHAR*> Tokens)
{
	for (const TCHAR* Token : Tokens)
	{
		if (LookupKey.Contains(Token))
		{
			return true;
		}
	}
	return false;
}

EUnityMaterialSemanticFamily GetFbxUnityMaterialSemanticFamily(const FString& LookupKey)
{
	if (LookupKey.Contains(TEXT("matcap")))
	{
		return EUnityMaterialSemanticFamily::Matcap;
	}
	if (LookupKey.Contains(TEXT("bandage")))
	{
		return EUnityMaterialSemanticFamily::Bandage;
	}
	if (LookupKey.Contains(TEXT("facial")))
	{
		return EUnityMaterialSemanticFamily::Facial;
	}
	if (LookupKey.Contains(TEXT("eye")))
	{
		return EUnityMaterialSemanticFamily::Eye;
	}
	if (LookupKey.Contains(TEXT("hair2")))
	{
		return EUnityMaterialSemanticFamily::Hair2;
	}
	if (FbxLookupKeyContainsAnyToken(
		LookupKey,
		{
			TEXT("costume"),
			TEXT("cloth"),
			TEXT("wear"),
			TEXT("jersey"),
			TEXT("shoe"),
			TEXT("sock"),
			TEXT("spats"),
			TEXT("underwear"),
			TEXT("bra"),
			TEXT("apron"),
			TEXT("ribbon"),
			TEXT("katyusha"),
			TEXT("hairpin"),
			TEXT("heart"),
			TEXT("band"),
			TEXT("accessory"),
			TEXT("skirt"),
			TEXT("pants"),
			TEXT("shirt"),
			TEXT("sleeve"),
			TEXT("glove"),
			TEXT("belt"),
			TEXT("tie"),
			TEXT("collar")
		}))
	{
		return EUnityMaterialSemanticFamily::Costume;
	}
	if (FbxLookupKeyContainsAnyToken(LookupKey, { TEXT("hair"), TEXT("ear"), TEXT("tail") }))
	{
		return EUnityMaterialSemanticFamily::Hair;
	}
	if (LookupKey.Contains(TEXT("face")))
	{
		return EUnityMaterialSemanticFamily::Face;
	}
	if (FbxLookupKeyContainsAnyToken(LookupKey, { TEXT("body"), TEXT("skin") }))
	{
		return EUnityMaterialSemanticFamily::Skin;
	}
	return EUnityMaterialSemanticFamily::None;
}

EUnityMaterialSemanticFamily GetFbxUnityMaterialSemanticFamilyFromNames(const TArray<FString>& Names)
{
	auto FamilyPriority = [](EUnityMaterialSemanticFamily Family)
	{
		switch (Family)
		{
		case EUnityMaterialSemanticFamily::Matcap:
		case EUnityMaterialSemanticFamily::Bandage:
		case EUnityMaterialSemanticFamily::Facial:
		case EUnityMaterialSemanticFamily::Eye:
		case EUnityMaterialSemanticFamily::Hair2:
		case EUnityMaterialSemanticFamily::Face:
			return 3;
		case EUnityMaterialSemanticFamily::Costume:
		case EUnityMaterialSemanticFamily::Hair:
		case EUnityMaterialSemanticFamily::Skin:
			return 2;
		default:
			return 0;
		}
	};

	EUnityMaterialSemanticFamily BestFamily = EUnityMaterialSemanticFamily::None;
	int32 BestPriority = 0;
	for (const FString& Name : Names)
	{
		const EUnityMaterialSemanticFamily Family = GetFbxUnityMaterialSemanticFamily(NormalizeMaterialLookupKey(Name));
		const int32 Priority = FamilyPriority(Family);
		if (Priority > BestPriority)
		{
			BestFamily = Family;
			BestPriority = Priority;
		}
	}
	return BestFamily;
}

}

void AddFbxTextureName(TArray<FString>& Names, const FString& Name)
{
	FString CleanName = Name;
	CleanName.ReplaceInline(TEXT("\\"), TEXT("/"));
	CleanName.TrimStartAndEndInline();
	if (CleanName.IsEmpty())
	{
		return;
	}

	Names.AddUnique(CleanName);
	const FString BaseName = FPaths::GetBaseFilename(CleanName);
	if (!BaseName.IsEmpty())
	{
		Names.AddUnique(BaseName);
	}
}

EUnityMaterialSemanticFamily ResolveFbxMaterialSemanticFamily(
	const FString& MaterialName,
	const FString& NodeName,
	const TArray<FString>& TextureNames)
{
	TArray<FString> StrongFamilyNames;
	StrongFamilyNames.Add(MaterialName);
	StrongFamilyNames.Add(NodeName);
	EUnityMaterialSemanticFamily SemanticFamily = GetFbxUnityMaterialSemanticFamilyFromNames(StrongFamilyNames);
	if (SemanticFamily == EUnityMaterialSemanticFamily::None)
	{
		TArray<FString> TextureFamilyNames;
		TextureFamilyNames.Append(TextureNames);
		SemanticFamily = GetFbxUnityMaterialSemanticFamilyFromNames(TextureFamilyNames);
	}
	return SemanticFamily;
}

void AddFbxBlendShapeName(TArray<FString>& BlendShapeNames, const FString& Name)
{
	FString CleanName = StripUnityYamlScalar(Name);
	CleanName.TrimStartAndEndInline();
	if (!CleanName.IsEmpty())
	{
		BlendShapeNames.Add(CleanName);
	}
}

FString MakeFbxMorphTargetImportName(
	const FString& BlendShapeName,
	FString ChannelName,
	const FString& TargetShapeName,
	int32 TargetShapeCount)
{
	// Predicts morph names for compatibility with UE 5.8's imported names: a channel
	// with one target shape names its morph, otherwise each in-between shape does. Maya
	// writes channels as "<deformer><separator><name>" (commonly "Facials.Eye_Blink"),
	// and the importer drops a longer channel's leading deformer name, compared
	// without case, together with the one character after it.
	if (TargetShapeCount != 1)
	{
		return TargetShapeName;
	}
	if (ChannelName.Len() > BlendShapeName.Len() &&
		ChannelName.StartsWith(BlendShapeName, ESearchCase::IgnoreCase))
	{
		ChannelName.RightChopInline(BlendShapeName.Len() + 1, EAllowShrinking::No);
	}
	return ChannelName;
}

void InitializeFbxMaterialMap(FUnityFbxMaterialMap& MaterialMap, const FUnityPackageFileEntry& Entry)
{
	MaterialMap = FUnityFbxMaterialMap();
	MaterialMap.SourceGuid = Entry.UnityGuid;
	MaterialMap.SourcePath = Entry.UnityPath;
}

void InitializeFbxMorphTargetMap(FUnityFbxMorphTargetMap& MorphTargetMap, const FUnityPackageFileEntry& Entry)
{
	MorphTargetMap = FUnityFbxMorphTargetMap();
	MorphTargetMap.SourceGuid = Entry.UnityGuid;
	MorphTargetMap.SourcePath = Entry.UnityPath;
}

bool IsValidUnityLocalTransformMapping(
	const FUnityToUnrealLocalTransformMapping& Mapping)
{
	if (!Mapping.bValid ||
		Mapping.PositionFromUnityX.ContainsNaN() ||
		Mapping.PositionFromUnityY.ContainsNaN() ||
		Mapping.PositionFromUnityZ.ContainsNaN() ||
		Mapping.RotationBasis.ContainsNaN() ||
		Mapping.RotationBasis.SizeSquared() <= UE_SMALL_NUMBER)
	{
		return false;
	}

	const FVector Columns[] = {
		Mapping.PositionFromUnityX,
		Mapping.PositionFromUnityY,
		Mapping.PositionFromUnityZ};
	bool bUsedRows[3] = {};
	for (const FVector& Column : Columns)
	{
		int32 SelectedRow = INDEX_NONE;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			const double Value = Column[Row];
			if (!FMath::IsFinite(Value))
			{
				return false;
			}
			if (FMath::Abs(Value) > 0.5)
			{
				if (SelectedRow != INDEX_NONE ||
					!FMath::IsNearlyEqual(FMath::Abs(Value), 1.0, 1.0e-9))
				{
					return false;
				}
				SelectedRow = Row;
			}
			else if (!FMath::IsNearlyZero(Value, 1.0e-9))
			{
				return false;
			}
		}
		if (SelectedRow == INDEX_NONE || bUsedRows[SelectedRow])
		{
			return false;
		}
		bUsedRows[SelectedRow] = true;
	}

	const FIntVector& Scale = Mapping.ScaleComponentFromUnity;
	return Scale.X >= 0 && Scale.X < 3 &&
		Scale.Y >= 0 && Scale.Y < 3 &&
		Scale.Z >= 0 && Scale.Z < 3 &&
		Scale.X != Scale.Y && Scale.X != Scale.Z && Scale.Y != Scale.Z;
}

bool AreUnityLocalTransformMappingsEquivalent(
	const FUnityToUnrealLocalTransformMapping& A,
	const FUnityToUnrealLocalTransformMapping& B)
{
	return IsValidUnityLocalTransformMapping(A) &&
		IsValidUnityLocalTransformMapping(B) &&
		A.PositionFromUnityX.Equals(B.PositionFromUnityX, 1.0e-9) &&
		A.PositionFromUnityY.Equals(B.PositionFromUnityY, 1.0e-9) &&
		A.PositionFromUnityZ.Equals(B.PositionFromUnityZ, 1.0e-9) &&
		FQuat::ErrorAutoNormalize(A.RotationBasis, B.RotationBasis) <= 1.0e-9 &&
		A.ScaleComponentFromUnity == B.ScaleComponentFromUnity;
}

FUnityModelComponentLocalTransformMapping
ResolveUnityModelComponentLocalTransformMapping(
	const FUnityRawFbxMetadata& RawMetadata,
	bool bBakeAxisConversion)
{
	FUnityModelComponentLocalTransformMapping Result;
	bool bHasCandidate = false;
	bool bHasInvalidCandidate = false;
	bool bHasConflictingCandidate = false;
	for (const FUnityRawFbxObjectNode& RawNode : RawMetadata.ObjectNodes)
	{
		if (!RawNode.bIsTopLevel)
		{
			continue;
		}

		const FUnityToUnrealLocalTransformMapping& Candidate =
			bBakeAxisConversion
				? RawNode.BakedToUnrealLocalMapping
				: RawNode.UnbakedToUnrealLocalMapping;
		if (!IsValidUnityLocalTransformMapping(Candidate))
		{
			bHasInvalidCandidate = true;
			continue;
		}
		if (!bHasCandidate)
		{
			Result.Mapping = Candidate;
			bHasCandidate = true;
			continue;
		}
		bHasConflictingCandidate |= !AreUnityLocalTransformMappingsEquivalent(
			Result.Mapping,
			Candidate);
	}

	if (bHasInvalidCandidate)
	{
		Result.Resolution = EUnityLocalTransformMappingResolution::Invalid;
		Result.Mapping = FUnityToUnrealLocalTransformMapping();
	}
	else if (bHasConflictingCandidate)
	{
		Result.Resolution = EUnityLocalTransformMappingResolution::Ambiguous;
		Result.Mapping = FUnityToUnrealLocalTransformMapping();
	}
	else if (bHasCandidate)
	{
		Result.Resolution = EUnityLocalTransformMappingResolution::Unique;
	}
	return Result;
}

void AddRawFbxModelImporterObjectNames(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FUnityRawFbxMetadata& RawMetadata)
{
	if (MeshGuid.IsEmpty())
	{
		return;
	}

	TMap<int64, FString>& ObjectNames = Context.ModelObjectNamesByGuid.FindOrAdd(MeshGuid);
	TMap<int64, FString>& ObjectPaths = Context.ModelObjectPathsByGuid.FindOrAdd(MeshGuid);
	TSet<int64>& AmbiguousObjectFileIds =
		Context.ModelAmbiguousObjectFileIdsByGuid.FindOrAdd(MeshGuid);
	TMap<int64, int32>& MaterialArrayBaselineSizes =
		Context.ModelRendererMaterialArrayBaselineSizesByGuid.FindOrAdd(MeshGuid);
	TMap<int64, int32>& BlendShapeArrayBaselineSizes =
		Context.ModelRendererBlendShapeArrayBaselineSizesByGuid.FindOrAdd(MeshGuid);
	TMap<int64, FUnityModelSourceTransformData>& SourceTransforms =
		Context.ModelSourceTransformsByGuid.FindOrAdd(MeshGuid);
	TSet<int64>& BoneTransformFileIds =
		Context.ModelBoneTransformFileIdsByGuid.FindOrAdd(MeshGuid);
	TMap<int64, FUnityModelRendererSourceIdentity>& RendererSourceIdentities =
		Context.ModelRendererSourceIdentitiesByGuid.FindOrAdd(MeshGuid);
	TMap<int64, FString>& MeshUidsBySubassetFileId =
		Context.ModelMeshUidsBySubassetFileId.FindOrAdd(MeshGuid);
	// ModelImporter.humanDescription identifies parents by name and cannot
	// represent duplicate joint names unambiguously. Once the raw FBX hierarchy
	// is available, it is the only admissible source of object paths and joint
	// TRS. Keep the explicit recycle-name table for diagnostics, but rebuild every
	// addressable path and pose from the raw hierarchy so a stale generated path
	// cannot target a different bone.
	ObjectPaths.Reset();
	AmbiguousObjectFileIds.Reset();
	MaterialArrayBaselineSizes.Reset();
	BlendShapeArrayBaselineSizes.Reset();
	SourceTransforms.Reset();
	BoneTransformFileIds.Reset();
	RendererSourceIdentities.Reset();
	MeshUidsBySubassetFileId.Reset();
	Context.ModelComponentLocalTransformMappingsByGuid.Remove(MeshGuid);
	TArray<FUnityHumanoidSourceJoint>& HumanoidJoints = Context.ModelHumanoidSourceJointsByGuid.FindOrAdd(MeshGuid);
	HumanoidJoints.Reset();
	for (const FUnityRawFbxObjectNode& Node : RawMetadata.ObjectNodes)
	{
		// Preserve duplicate names even when the fileID builder rejects their paths.
		HumanoidJoints.Add({Node.Name, Node.bIsImportedJoint ? Node.ImportedNodeUid : FString()});
	}

	struct FGeneratedModelObjectIdentity
	{
		FString TypeName;
		FString RegisteredPath;
		FString ObjectName;
	};
	TMap<int64, FGeneratedModelObjectIdentity> GeneratedIdentitiesByFileId;
	int32 GeneratedFileIdCollisionCount = 0;
	int32 GeneratedZeroFileIdCount = 0;
	auto InvalidateGeneratedFileId = [
		&ObjectNames,
		&ObjectPaths,
		&MaterialArrayBaselineSizes,
		&BlendShapeArrayBaselineSizes,
		&SourceTransforms,
		&BoneTransformFileIds,
		&RendererSourceIdentities,
		&MeshUidsBySubassetFileId](int64 FileId)
	{
		ObjectNames.Remove(FileId);
		ObjectPaths.Remove(FileId);
		MaterialArrayBaselineSizes.Remove(FileId);
		BlendShapeArrayBaselineSizes.Remove(FileId);
		SourceTransforms.Remove(FileId);
		BoneTransformFileIds.Remove(FileId);
		RendererSourceIdentities.Remove(FileId);
		MeshUidsBySubassetFileId.Remove(FileId);
	};
	auto RegisterGeneratedObject = [
		&ObjectNames,
		&ObjectPaths,
		&AmbiguousObjectFileIds,
		&GeneratedIdentitiesByFileId,
		&GeneratedFileIdCollisionCount,
		&GeneratedZeroFileIdCount,
		&InvalidateGeneratedFileId](
			const TCHAR* TypeName,
			const FString& RegisteredPath,
			const FString& ObjectName) -> int64
	{
		if (!TypeName || RegisteredPath.IsEmpty() || ObjectName.IsEmpty())
		{
			return 0;
		}

		const int64 FileId = MakeUnityModelImporterLocalFileId(
			TypeName,
			RegisteredPath);
		if (FileId == 0)
		{
			++GeneratedZeroFileIdCount;
			return 0;
		}
		if (AmbiguousObjectFileIds.Contains(FileId))
		{
			return 0;
		}

		const FGeneratedModelObjectIdentity Candidate{
			TypeName,
			RegisteredPath,
			ObjectName};
		if (const FGeneratedModelObjectIdentity* Existing =
			GeneratedIdentitiesByFileId.Find(FileId))
		{
			const bool bSameIdentity =
				Existing->TypeName.Equals(
					Candidate.TypeName,
					ESearchCase::CaseSensitive) &&
				Existing->RegisteredPath.Equals(
					Candidate.RegisteredPath,
					ESearchCase::CaseSensitive) &&
				Existing->ObjectName.Equals(
					Candidate.ObjectName,
					ESearchCase::CaseSensitive);
			if (!bSameIdentity)
			{
				AmbiguousObjectFileIds.Add(FileId);
				GeneratedIdentitiesByFileId.Remove(FileId);
				InvalidateGeneratedFileId(FileId);
				++GeneratedFileIdCollisionCount;
				return 0;
			}
			return FileId;
		}

		GeneratedIdentitiesByFileId.Add(FileId, Candidate);
		// Raw hierarchy paths supersede the lossy humanDescription reconstruction.
		// An explicit subasset row remains available in its separate provenance map.
		ObjectNames.Add(FileId, ObjectName);
		ObjectPaths.Add(FileId, RegisteredPath);
		return FileId;
	};

	RegisterGeneratedObject(
		TEXT("GameObject"),
		UnityModelImporterRootPath,
		TEXT("root"));
	const int64 ModelRootTransformFileId = RegisterGeneratedObject(
		TEXT("Transform"),
		FString(UnityModelImporterRootPath) / TEXT("Transform"),
		TEXT("root"));
	if (ModelRootTransformFileId != 0)
	{
		// ModelImporter's generated container is separate from every raw FBX node.
		// Its local transform starts at identity; Prefab placement overrides are
		// applied by the alias graph. It is not an imported Skeleton joint.
		auto& RootTransform = SourceTransforms.FindOrAdd(ModelRootTransformFileId);
		RootTransform.bIsTopLevel = true;
		RootTransform.bHasUnbakedLocalTransform = true;
		RootTransform.bHasBakedLocalTransform = true;
	}
	const FUnityModelImportSettings* ModelImportSettings =
		Context.ModelImportSettingsByGuid.Find(MeshGuid);
	const bool bBakeAxisConversion = ModelImportSettings &&
		ModelImportSettings->bHasBakeAxisConversion &&
		ModelImportSettings->bBakeAxisConversion;
	const FUnityModelComponentLocalTransformMapping ComponentMapping =
		ResolveUnityModelComponentLocalTransformMapping(
			RawMetadata,
			bBakeAxisConversion);
	Context.ModelComponentLocalTransformMappingsByGuid.Add(
		MeshGuid,
		ComponentMapping);
	if (ComponentMapping.Resolution !=
		EUnityLocalTransformMappingResolution::Unique)
	{
		const TCHAR* Resolution = TEXT("missing");
		if (ComponentMapping.Resolution ==
			EUnityLocalTransformMappingResolution::Ambiguous)
		{
			Resolution = TEXT("ambiguous");
		}
		else if (ComponentMapping.Resolution ==
			EUnityLocalTransformMappingResolution::Invalid)
		{
			Resolution = TEXT("invalid");
		}
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityModelComponentLocalMappingUnresolved"),
			FString::Printf(
				TEXT("Model %s has a %s top-level FBX component basis; SkeletalMesh bone attachments using this model are skipped instead of guessing axes."),
				*MeshGuid,
				Resolution),
			MeshGuid);
	}
	const bool bUnityImportsBlendShapes = !ModelImportSettings ||
		!ModelImportSettings->bHasImportBlendShapes ||
		ModelImportSettings->bImportBlendShapes;

	const TCHAR* NodeNameRule =
		RawMetadata.NodeNameCollisionStrategy == EUnityNodeNameCollisionStrategy::WholeHierarchy ? TEXT("0 (whole hierarchy)")
		: RawMetadata.NodeNameCollisionStrategy == EUnityNodeNameCollisionStrategy::Siblings ? TEXT("1 (siblings)")
		: TEXT("unknown");
	int32 RenamedNodeCount = 0;
	int32 UnresolvedNodeNameCount = 0;
	TArray<FString> RenamedNodeExamples;
	for (const FUnityRawFbxObjectNode& RawNode : RawMetadata.ObjectNodes)
	{
		if (RawNode.RelativePath.IsEmpty())
		{
			++UnresolvedNodeNameCount;
		}
		else if (!RawNode.Name.Equals(RawNode.SourceName, ESearchCase::CaseSensitive))
		{
			if (RenamedNodeCount++ < 3)
			{
				RenamedNodeExamples.Add(FString::Printf(
					TEXT("'%s' -> '%s'"),
					*RawNode.SourceName,
					*RawNode.RelativePath));
			}
		}
	}
	if (RenamedNodeCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityModelNodeNamesUniqued"),
			FString::Printf(
				TEXT("Model %s: ModelImporter nodeNameCollisionStrategy %s renames %d duplicate FBX node name(s), e.g. %s."),
				*MeshGuid,
				NodeNameRule,
				RenamedNodeCount,
				*FString::Join(RenamedNodeExamples, TEXT(", "))),
			MeshGuid);
	}
	if (UnresolvedNodeNameCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityModelNodeNamesUnresolved"),
			FString::Printf(
				TEXT("Model %s: %d FBX node(s) have no proven ModelImporter path (nodeNameCollisionStrategy %s); their Unity object identities are left unresolved instead of guessed."),
				*MeshGuid,
				UnresolvedNodeNameCount,
				NodeNameRule),
			MeshGuid);
	}

	TMap<FString, int32> NodePathCounts;
	TSet<FString> InvalidHierarchyPaths;
	for (const FUnityRawFbxObjectNode& RawNode : RawMetadata.ObjectNodes)
	{
		if (!RawNode.RelativePath.IsEmpty())
		{
			++NodePathCounts.FindOrAdd(RawNode.RelativePath);
			if (RawNode.Name.IsEmpty() ||
				!RawNode.RelativePath.EndsWith(
					RawNode.Name,
					ESearchCase::CaseSensitive))
			{
				InvalidHierarchyPaths.Add(RawNode.RelativePath);
			}
		}
	}
	for (const FUnityRawFbxObjectNode& RawNode : RawMetadata.ObjectNodes)
	{
		if (RawNode.Name.IsEmpty() ||
			RawNode.RelativePath.IsEmpty() ||
			NodePathCounts.FindRef(RawNode.RelativePath) != 1 ||
			InvalidHierarchyPaths.Contains(RawNode.RelativePath))
		{
			// Unity ModelImporter identities hash the complete registered path. Two
			// raw nodes with the same complete path are therefore indistinguishable,
			// but a uniquely named descendant below duplicate ancestors still has a
			// unique complete identity and must not be discarded with its parent.
			continue;
		}

		const FString RegisteredPath = FString(UnityModelImporterRootPath) / RawNode.RelativePath;
		RegisterGeneratedObject(
			TEXT("GameObject"),
			RegisteredPath,
			RawNode.Name);
		const int64 TransformFileId = RegisterGeneratedObject(
			TEXT("Transform"),
			RegisteredPath / TEXT("Transform"),
			RawNode.Name);
		if (RawNode.bIsImportedJoint &&
			TransformFileId != 0 &&
			!RawNode.ImportedNodeUid.IsEmpty())
		{
			FUnityModelSourceTransformData& SourceTransform =
				SourceTransforms.FindOrAdd(TransformFileId);
			SourceTransform.bIsTopLevel = RawNode.bIsTopLevel;
			SourceTransform.bHasUnbakedLocalTransform =
				RawNode.bHasFiniteUnbakedLocalTransform;
			SourceTransform.UnbakedLocalPosition = RawNode.UnbakedLocalPosition;
			SourceTransform.UnbakedLocalRotation = FVector4(
				RawNode.UnbakedLocalRotation.X,
				RawNode.UnbakedLocalRotation.Y,
				RawNode.UnbakedLocalRotation.Z,
				RawNode.UnbakedLocalRotation.W);
			SourceTransform.UnbakedLocalScale = RawNode.UnbakedLocalScale;
			SourceTransform.UnbakedToUnrealLocalMapping =
				RawNode.UnbakedToUnrealLocalMapping;
			SourceTransform.bHasBakedLocalTransform =
				RawNode.bHasFiniteBakedLocalTransform;
			SourceTransform.BakedLocalPosition = RawNode.BakedLocalPosition;
			SourceTransform.BakedLocalRotation = FVector4(
				RawNode.BakedLocalRotation.X,
				RawNode.BakedLocalRotation.Y,
				RawNode.BakedLocalRotation.Z,
				RawNode.BakedLocalRotation.W);
			SourceTransform.BakedLocalScale = RawNode.BakedLocalScale;
			SourceTransform.BakedToUnrealLocalMapping =
				RawNode.BakedToUnrealLocalMapping;
			SourceTransform.ImportedJointUid = RawNode.ImportedNodeUid;
			BoneTransformFileIds.Add(TransformFileId);
		}
		if (RawNode.bHasMesh)
		{
			const TCHAR* RendererType = RawNode.bUsesSkinnedMeshRenderer
				? TEXT("SkinnedMeshRenderer")
				: TEXT("MeshRenderer");
			if (!RawNode.bUsesSkinnedMeshRenderer)
			{
				RegisterGeneratedObject(
					TEXT("MeshFilter"),
					RegisteredPath / TEXT("MeshFilter"),
					RawNode.Name);
			}
			const FString RegisteredRendererPath = RegisteredPath / RendererType;
			const int64 RendererFileId = RegisterGeneratedObject(
				RendererType,
				RegisteredRendererPath,
				RawNode.Name);
			if (RendererFileId == 0)
			{
				continue;
			}
			FUnityModelRendererSourceIdentity SourceIdentity;
			SourceIdentity.ImportedNodeUid = RawNode.ImportedNodeUid;
			SourceIdentity.MeshUid = RawNode.MeshUid;
			SourceIdentity.bSkinned = RawNode.bUsesSkinnedMeshRenderer;
			if (FUnityModelRendererSourceIdentity* Existing =
				RendererSourceIdentities.Find(RendererFileId))
			{
				const bool bSameIdentity =
					Existing->ImportedNodeUid.Equals(
						SourceIdentity.ImportedNodeUid,
						ESearchCase::CaseSensitive) &&
					Existing->MeshUid.Equals(
						SourceIdentity.MeshUid,
						ESearchCase::CaseSensitive) &&
					Existing->bSkinned == SourceIdentity.bSkinned;
				Existing->bAmbiguous |= !bSameIdentity;
			}
			else
			{
				RendererSourceIdentities.Add(
					RendererFileId,
					MoveTemp(SourceIdentity));
			}
			if (RawNode.bHasAuthoritativeUnityMaterialArraySize)
			{
				MaterialArrayBaselineSizes.Add(
					RendererFileId,
					RawNode.UnityMaterialArraySize);
			}
			if (RawNode.bUsesSkinnedMeshRenderer &&
				RawNode.bHasAuthoritativeUnityBlendShapeArraySize)
			{
				BlendShapeArrayBaselineSizes.Add(
					RendererFileId,
					bUnityImportsBlendShapes
						? RawNode.UnityBlendShapeArraySize
						: 0);
			}
		}
	}

	const TMap<int64, FUnityModelExplicitSubassetName>* ExplicitSubassets =
		Context.ModelExplicitSubassetNamesByGuid.Find(MeshGuid);
	TSet<int64> ExplicitSubassetFileIds;
	if (ExplicitSubassets)
	{
		constexpr int32 UnityMeshClassId = 43;
		for (const TPair<int64, FUnityModelExplicitSubassetName>& Pair :
			 *ExplicitSubassets)
		{
			// Every serialized row is authoritative for its fileID, including a
			// conflicted or unsupported row. Never replace such a row with a
			// generated guess.
			ExplicitSubassetFileIds.Add(Pair.Key);
			if (Pair.Key != 0 && GeneratedIdentitiesByFileId.Contains(Pair.Key))
			{
				// Unity local fileIDs are asset-wide. If exact subasset metadata
				// collides with a generated prefab-object identity, neither side is
				// safe to use; invalidate both instead of making map choice depend on
				// the caller or traversal order.
				AmbiguousObjectFileIds.Add(Pair.Key);
				GeneratedIdentitiesByFileId.Remove(Pair.Key);
				InvalidateGeneratedFileId(Pair.Key);
				++GeneratedFileIdCollisionCount;
			}
			const FUnityModelExplicitSubassetName& Explicit = Pair.Value;
			if (Pair.Key == 0 ||
				AmbiguousObjectFileIds.Contains(Pair.Key) ||
				Explicit.bConflict || Explicit.Name.IsEmpty() ||
				(Explicit.bHasClassId && Explicit.ClassId != UnityMeshClassId))
			{
				continue;
			}

			TSet<FString> NodeNameCandidateMeshUids;
			TSet<FString> LegacySourceCandidateMeshUids;
			for (const FUnityRawFbxObjectNode& RawNode : RawMetadata.ObjectNodes)
			{
				if (!RawNode.bHasMesh || RawNode.MeshUid.IsEmpty())
				{
					continue;
				}
				// Unity names imported Mesh subassets from the owning FBX model
				// node as authored (before node-name uniquing), not from the
				// geometry element. Prefer that exact identity. Older explicit
				// tables can still contain the geometry label, so retain it only
				// as a fallback when no node-name match exists.
				if (RawNode.SourceName.Equals(
						Explicit.Name,
						ESearchCase::CaseSensitive))
				{
					NodeNameCandidateMeshUids.Add(RawNode.MeshUid);
				}
				else if (
					RawNode.SourceMeshName.Equals(
						Explicit.Name,
						ESearchCase::CaseSensitive) ||
					RawNode.MeshUid.Equals(
						Explicit.Name,
						ESearchCase::CaseSensitive))
				{
					LegacySourceCandidateMeshUids.Add(RawNode.MeshUid);
				}
			}
			const TSet<FString>& CandidateMeshUids =
				!NodeNameCandidateMeshUids.IsEmpty()
					? NodeNameCandidateMeshUids
					: LegacySourceCandidateMeshUids;
			if (CandidateMeshUids.Num() == 1)
			{
				MeshUidsBySubassetFileId.Add(
					Pair.Key,
					*CandidateMeshUids.CreateConstIterator());
			}
		}
	}

	constexpr int32 UnityXxHash64FileIdsGeneration = 2;
	if (ModelImportSettings && ModelImportSettings->bHasFileIdsGeneration)
	{
		if (ModelImportSettings->FileIdsGeneration !=
			UnityXxHash64FileIdsGeneration)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityModelMeshSubassetFileIdGenerationUnsupported"),
				FString::Printf(
					TEXT("Model %s uses unsupported ModelImporter fileIdsGeneration %d; Mesh subasset fileIDs missing from explicit metadata remain unresolved."),
					*MeshGuid,
					ModelImportSettings->FileIdsGeneration),
				MeshGuid);
		}
		else
		{
			struct FGeneratedMeshSubassetIdentity
			{
				FString UnityMeshName;
				FString MeshUid;
			};

			TMap<int64, FGeneratedMeshSubassetIdentity> GeneratedMeshIdentities;
			TSet<int64> AmbiguousGeneratedMeshFileIds;
			int32 IncompleteMeshIdentityCount = 0;
			int32 GeneratedMeshFileIdCollisionCount = 0;
			int32 GeneratedMeshZeroFileIdCount = 0;
			for (const FUnityRawFbxObjectNode& RawNode : RawMetadata.ObjectNodes)
			{
				if (!RawNode.bHasMesh)
				{
					continue;
				}
				if (RawNode.SourceName.IsEmpty() || RawNode.MeshUid.IsEmpty())
				{
					++IncompleteMeshIdentityCount;
					continue;
				}

				// Mesh subassets keep the authored node name: Unity 2022.3 names a
				// renamed 'Chest 1' node's Mesh 'Chest'.
				const int64 FileId = MakeUnityModelImporterLocalFileId(
					TEXT("Mesh"),
					RawNode.SourceName);
				if (FileId == 0)
				{
					++GeneratedMeshZeroFileIdCount;
					continue;
				}
				if (ExplicitSubassetFileIds.Contains(FileId) ||
					AmbiguousGeneratedMeshFileIds.Contains(FileId))
				{
					continue;
				}

				// A local fileID is only usable when it identifies one subasset. Treat
				// even an astronomically unlikely cross-type xxHash64 collision as
				// unresolved instead of depending on traversal order.
				if (AmbiguousObjectFileIds.Contains(FileId))
				{
					AmbiguousGeneratedMeshFileIds.Add(FileId);
					GeneratedMeshIdentities.Remove(FileId);
					++GeneratedMeshFileIdCollisionCount;
					continue;
				}
				if (GeneratedIdentitiesByFileId.Contains(FileId))
				{
					AmbiguousObjectFileIds.Add(FileId);
					GeneratedIdentitiesByFileId.Remove(FileId);
					InvalidateGeneratedFileId(FileId);
					AmbiguousGeneratedMeshFileIds.Add(FileId);
					GeneratedMeshIdentities.Remove(FileId);
					++GeneratedMeshFileIdCollisionCount;
					continue;
				}

				if (const FGeneratedMeshSubassetIdentity* Existing =
					GeneratedMeshIdentities.Find(FileId))
				{
					const bool bSameIdentity =
						Existing->UnityMeshName.Equals(
							RawNode.SourceName,
							ESearchCase::CaseSensitive) &&
						Existing->MeshUid.Equals(
							RawNode.MeshUid,
							ESearchCase::CaseSensitive);
					if (!bSameIdentity)
					{
						AmbiguousGeneratedMeshFileIds.Add(FileId);
						GeneratedMeshIdentities.Remove(FileId);
						++GeneratedMeshFileIdCollisionCount;
					}
					continue;
				}

				GeneratedMeshIdentities.Add(
					FileId,
					FGeneratedMeshSubassetIdentity{
						RawNode.SourceName,
						RawNode.MeshUid});
			}

			for (const TPair<int64, FGeneratedMeshSubassetIdentity>& Pair :
				 GeneratedMeshIdentities)
			{
				MeshUidsBySubassetFileId.Add(Pair.Key, Pair.Value.MeshUid);
			}
			if (!GeneratedMeshIdentities.IsEmpty())
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Info,
					TEXT("UnityModelMeshSubassetFileIdsGenerated"),
					FString::Printf(
						TEXT("Generated %d exact Mesh subasset fileID mapping(s) for model %s using ModelImporter fileIdsGeneration 2."),
						GeneratedMeshIdentities.Num(),
						*MeshGuid),
					MeshGuid);
			}
			if (GeneratedMeshFileIdCollisionCount > 0 ||
				IncompleteMeshIdentityCount > 0 ||
				GeneratedMeshZeroFileIdCount > 0)
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("UnityModelMeshSubassetFileIdAmbiguous"),
					FString::Printf(
						TEXT("Model %s left Mesh subasset identities unresolved instead of guessing: %d colliding fileID(s), %d incomplete raw identity/identities, %d zero fileID(s)."),
						*MeshGuid,
						GeneratedMeshFileIdCollisionCount,
						IncompleteMeshIdentityCount,
						GeneratedMeshZeroFileIdCount),
					MeshGuid);
			}
		}
	}

	if (GeneratedFileIdCollisionCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityModelImporterGeneratedFileIdCollision"),
			FString::Printf(
				TEXT("Skipped %d colliding generated ModelImporter object fileID(s) for model %s instead of selecting a type or path by import order."),
				GeneratedFileIdCollisionCount,
				*MeshGuid),
			MeshGuid);
	}
	if (GeneratedZeroFileIdCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityModelImporterGeneratedZeroFileId"),
			FString::Printf(
				TEXT("Skipped %d generated ModelImporter object identity/identities with fileID 0 for model %s."),
				GeneratedZeroFileIdCount,
				*MeshGuid),
			MeshGuid);
	}
}

bool PopulateUnityFbxModelObjectNames(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry)
{
	if (Entry.UnityGuid.IsEmpty() ||
		Entry.AssetTempFilename.IsEmpty() ||
		!Entry.Extension.Equals(TEXT("fbx"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	Context.ModelComponentLocalTransformMappingsByGuid.Remove(Entry.UnityGuid);

	const FUnityRawFbxMetadataReadResult ReadResult = ReadUnityRawFbxMetadata(
		Entry.AssetTempFilename,
		Entry.AssetHash,
		ResolveUnityNodeNameCollisionStrategy(Context, Entry));
	if (!ReadResult.IsSuccess())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("FbxModelObjectNamesReadFailed"),
			FString::Printf(
				TEXT("Failed to read FBX node identities before prefab synthesis for %s.%s%s"),
				*Entry.UnityPath,
				ReadResult.Error.IsEmpty() ? TEXT("") : TEXT(" "),
				*ReadResult.Error),
			Entry.UnityGuid,
			Entry.UnityPath);
		return false;
	}

	if (FMath::IsFinite(ReadResult.Metadata->UnitMeters) &&
		ReadResult.Metadata->UnitMeters > UE_SMALL_NUMBER)
	{
		Context.ModelUnitScaleToCentimetersByGuid.Add(
			Entry.UnityGuid,
			ReadResult.Metadata->UnitMeters * 100.0);
	}
	AddRawFbxModelImporterObjectNames(Context, Entry.UnityGuid, *ReadResult.Metadata);
	return true;
}

void GatherRawFbxTextureNames(
	const FUnityRawFbxMaterialSlot& RawSlot,
	TArray<FString>& OutTextureNames)
{
	for (const FUnityRawFbxTextureReference& Texture : RawSlot.GetTextureReferences())
	{
		AddFbxTextureName(OutTextureNames, Texture.Name);
		AddFbxTextureName(OutTextureNames, Texture.AbsoluteFilename);
		AddFbxTextureName(OutTextureNames, Texture.RelativeFilename);
	}
}

void AddRawFbxMaterialInfo(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	FUnityFbxMaterialMap& MaterialMap,
	const FUnityRawFbxMaterialSlot& RawSlot,
	TSet<FString>& InOutMaterialLookupKeys)
{
	const FString SourceMaterialLookupKey = NormalizeMaterialLookupKey(RawSlot.MaterialName);
	const FString ImportedMaterialName = RawSlot.ImportedMaterialName.IsSet()
		? RawSlot.ImportedMaterialName.GetValue()
		: RawSlot.MaterialName;
	const FString ImportedMaterialLookupKey = NormalizeMaterialLookupKey(ImportedMaterialName);
	const FString MaterialLookupKey = SourceMaterialLookupKey.IsEmpty()
		? ImportedMaterialLookupKey
		: SourceMaterialLookupKey;
	// A mesh without materials has one row with no material (see the raw reader).
	// It takes part in slot provenance only, never in name lookups.
	const bool bMaterialless = RawSlot.MaterialElementId == MAX_uint32 && RawSlot.MaterialName.IsEmpty();
	if (MaterialLookupKey.IsEmpty() && !bMaterialless)
	{
		return;
	}

	TArray<FString> TextureNames;
	GatherRawFbxTextureNames(RawSlot, TextureNames);
	const EUnityMaterialSemanticFamily SemanticFamily = ResolveFbxMaterialSemanticFamily(
		RawSlot.MaterialName,
		RawSlot.NodeName,
		TextureNames);

	// AddRawFbxModelImporterObjectNames() has already generated the canonical
	// Renderer fileID from this same raw node. MeshUid identifies the translated
	// payload while ImportedNodeUid identifies its exact scene placement. Require
	// both identities to agree; display labels and namespace settings are never an
	// ownership signal for a Prefab difference.
	int64 RendererFileId = 0;
	const TMap<int64, FUnityModelRendererSourceIdentity>* RendererIdentities =
		Context.ModelRendererSourceIdentitiesByGuid.Find(MeshGuid);
	if (!RendererIdentities)
	{
		for (const TPair<
				 FString,
				 TMap<int64, FUnityModelRendererSourceIdentity>>& Pair :
			 Context.ModelRendererSourceIdentitiesByGuid)
		{
			if (Pair.Key.Equals(MeshGuid, ESearchCase::IgnoreCase))
			{
				RendererIdentities = &Pair.Value;
				break;
			}
		}
	}
	if (RendererIdentities)
	{
		for (const TPair<int64, FUnityModelRendererSourceIdentity>& Pair :
			 *RendererIdentities)
		{
			const FUnityModelRendererSourceIdentity& Identity = Pair.Value;
			if (Pair.Key == 0 || Identity.bAmbiguous)
			{
				continue;
			}
			if (RawSlot.MeshUid.IsEmpty() || Identity.MeshUid.IsEmpty() ||
				!RawSlot.MeshUid.Equals(
					Identity.MeshUid,
					ESearchCase::CaseSensitive))
			{
				continue;
			}

			// LOD children can have payload UIDs without translated scene nodes.
			// Empty scene UIDs are allowed only when this loop proves a unique
			// canonical Renderer for the exact MeshUid; multiple owners fail below.
			if (!RawSlot.ImportedNodeUid.Equals(
					Identity.ImportedNodeUid,
					ESearchCase::CaseSensitive))
			{
				continue;
			}
			if (RendererFileId != 0 && RendererFileId != Pair.Key)
			{
				RendererFileId = 0;
				break;
			}
			RendererFileId = Pair.Key;
		}
	}

	// The distinct material names a slot answers to; only their count is reported.
	if (!bMaterialless)
	{
		InOutMaterialLookupKeys.Add(MaterialLookupKey);
		if (!ImportedMaterialLookupKey.IsEmpty())
		{
			InOutMaterialLookupKeys.Add(ImportedMaterialLookupKey);
		}
	}

	FUnityFbxMaterialInfo NodeSlotInfo;
	NodeSlotInfo.MaterialName = RawSlot.MaterialName;
	NodeSlotInfo.SourceMaterialElementId = RawSlot.MaterialElementId;
	NodeSlotInfo.BaseColorTextureName = RawSlot.BaseColorTextureName;
	NodeSlotInfo.ImportedMaterialName = ImportedMaterialName;
	NodeSlotInfo.ImportedMaterialNameWithNamespace =
		RawSlot.ImportedMaterialNameWithNamespace.IsSet()
			? RawSlot.ImportedMaterialNameWithNamespace.GetValue()
			: ImportedMaterialName;
	NodeSlotInfo.MaterialLookupKey = MaterialLookupKey;
	NodeSlotInfo.NodeName = RawSlot.NodeName;
	NodeSlotInfo.NodePath = RawSlot.NodePath;
	NodeSlotInfo.ImportedNodeUid = RawSlot.ImportedNodeUid;
	NodeSlotInfo.MeshUid = RawSlot.MeshUid;
	NodeSlotInfo.NodeMaterialIndex = RawSlot.NodeMaterialIndex;
	NodeSlotInfo.UnityMaterialIndex = RawSlot.UnityMaterialIndex;
	NodeSlotInfo.TextureNames = MoveTemp(TextureNames);
	NodeSlotInfo.SemanticFamily = SemanticFamily;
	NodeSlotInfo.RendererFileId = RendererFileId;
	FUnityFbxMaterialInfo& ExactNodeSlotInfo =
		MaterialMap.NodeMaterials.AddDefaulted_GetRef();
	ExactNodeSlotInfo.MaterialName = NodeSlotInfo.MaterialName;
	ExactNodeSlotInfo.SourceMaterialElementId =
		NodeSlotInfo.SourceMaterialElementId;
	ExactNodeSlotInfo.BaseColorTextureName = NodeSlotInfo.BaseColorTextureName;
	ExactNodeSlotInfo.ImportedMaterialName = NodeSlotInfo.ImportedMaterialName;
	ExactNodeSlotInfo.ImportedMaterialNameWithNamespace =
		NodeSlotInfo.ImportedMaterialNameWithNamespace;
	ExactNodeSlotInfo.MaterialLookupKey = NodeSlotInfo.MaterialLookupKey;
	ExactNodeSlotInfo.NodeName = NodeSlotInfo.NodeName;
	ExactNodeSlotInfo.NodePath = NodeSlotInfo.NodePath;
	ExactNodeSlotInfo.ImportedNodeUid = NodeSlotInfo.ImportedNodeUid;
	ExactNodeSlotInfo.MeshUid = NodeSlotInfo.MeshUid;
	ExactNodeSlotInfo.NodeMaterialIndex = NodeSlotInfo.NodeMaterialIndex;
	ExactNodeSlotInfo.UnityMaterialIndex = NodeSlotInfo.UnityMaterialIndex;
	ExactNodeSlotInfo.RendererFileId = NodeSlotInfo.RendererFileId;
	if (RawSlot.bInSkeletalImportOrder)
	{
		MaterialMap.NodeMaterialsInSkeletalImportOrder.Add(NodeSlotInfo);
		MaterialMap.NodeMaterialIndicesInSkeletalImportOrder.Add(
			MaterialMap.NodeMaterials.Num() - 1);
	}
}

void AddRawFbxMeshMaterialLayout(
	FUnityFbxMaterialMap& MaterialMap,
	const FUnityRawFbxMeshMaterialLayout& RawLayout)
{
	if (!RawLayout.bComplete || RawLayout.MeshUid.IsEmpty())
	{
		return;
	}
	if (FUnityFbxMeshMaterialLayout* Existing =
		MaterialMap.MeshMaterialLayoutsByMeshUid.Find(RawLayout.MeshUid))
	{
		// Mesh UIDs are expected to be unique in the translator. Never let an
		// unexpected duplicate choose a payload layout by extraction order.
		Existing->PolygonGroups.Reset();
		Existing->bAmbiguous = true;
		return;
	}

	FUnityFbxMeshMaterialLayout Layout;
	Layout.PolygonGroups.Reserve(RawLayout.PolygonGroups.Num());
	for (const FUnityRawFbxMeshMaterialPart& RawPart :
		 RawLayout.PolygonGroups)
	{
		FUnityFbxMeshMaterialPart& Part =
			Layout.PolygonGroups.AddDefaulted_GetRef();
		Part.RawMaterialIndex = RawPart.RawMaterialIndex;
		Part.ImportedMaterialName = RawPart.ImportedMaterialName;
		Part.ImportedMaterialNameWithNamespace =
			RawPart.ImportedMaterialNameWithNamespace;
	}
	MaterialMap.MeshMaterialLayoutsByMeshUid.Add(
		RawLayout.MeshUid,
		MoveTemp(Layout));
}

void AddRawFbxMorphTargetInfo(
	FUnityFbxMorphTargetMap& MorphTargetMap,
	const FUnityRawFbxMorphTargetMesh& RawMesh)
{
	FUnityFbxMorphTargetInfo MorphInfo;
	MorphInfo.NodeName = RawMesh.NodeName;
	MorphInfo.NodePath = RawMesh.NodePath;
	MorphInfo.ImportedNodeUid = RawMesh.ImportedNodeUid;
	MorphInfo.MeshUid = RawMesh.MeshUid;
	for (int32 ChannelIndex = 0; ChannelIndex < RawMesh.Channels.Num(); ++ChannelIndex)
	{
		const FUnityRawFbxMorphTargetChannel& RawChannel = RawMesh.Channels[ChannelIndex];
		if (RawChannel.Frames.IsEmpty())
		{
			continue;
		}

		FUnityFbxMorphTargetInfo::FChannel ChannelInfo;
		ChannelInfo.ChannelName = RawChannel.ChannelName;
		for (int32 FrameIndex = 0; FrameIndex < RawChannel.Frames.Num(); ++FrameIndex)
		{
			const FUnityRawFbxMorphTargetFrame& RawFrame = RawChannel.Frames[FrameIndex];
			FString ImportedName = MakeFbxMorphTargetImportName(
				RawChannel.ImportedDeformerName.IsSet() ? RawChannel.ImportedDeformerName.GetValue() : RawChannel.DeformerName,
				RawChannel.ImportedChannelName.IsSet() ? RawChannel.ImportedChannelName.GetValue() : RawChannel.ChannelName,
				RawFrame.ImportedShapeName.IsSet() ? RawFrame.ImportedShapeName.GetValue() : RawFrame.ShapeName,
				RawChannel.Frames.Num());
			if (ImportedName.IsEmpty())
			{
				const int32 DeformerChannelIndex = RawChannel.DeformerChannelIndex != INDEX_NONE
					? RawChannel.DeformerChannelIndex
					: ChannelIndex;
				ImportedName = FString::Printf(TEXT("MorphTarget_%d_%d"), DeformerChannelIndex, FrameIndex);
			}
			AddFbxBlendShapeName(ChannelInfo.ImportedTargetNames, ImportedName);

			const float FallbackFullWeight = 100.0f * static_cast<float>(FrameIndex + 1) / static_cast<float>(RawChannel.Frames.Num());
			const double FullWeight = RawFrame.TargetWeight * 100.0;
			ChannelInfo.FullWeights.Add(FMath::IsFinite(FullWeight) ? static_cast<float>(FullWeight) : FallbackFullWeight);
		}

		if (!ChannelInfo.ImportedTargetNames.IsEmpty())
		{
			AddFbxBlendShapeName(MorphInfo.BlendShapeNames, ChannelInfo.ImportedTargetNames.Last());
			MorphInfo.BlendShapeChannels.Add(MoveTemp(ChannelInfo));
		}
	}

	if (!MorphInfo.BlendShapeChannels.IsEmpty())
	{
		MorphTargetMap.Meshes.Add(MoveTemp(MorphInfo));
	}
}

bool TryBuildUnityFbxMetadataMapsWithRawUfbx(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	const FString& MeshGuid,
	FUnityFbxMaterialMap* MaterialMap,
	FUnityFbxMorphTargetMap* MorphTargetMap,
	const FString& FailureDiagnosticCode,
	const FString& FailureDiagnosticMessage,
	int32* OutMaterialCount = nullptr)
{
	const FUnityRawFbxMetadataReadResult ReadResult = ReadUnityRawFbxMetadata(
		Entry.AssetTempFilename,
		Entry.AssetHash,
		ResolveUnityNodeNameCollisionStrategy(Context, Entry));
	if (!ReadResult.IsSuccess())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			FailureDiagnosticCode,
			FailureDiagnosticMessage + (ReadResult.Error.IsEmpty() ? FString() : TEXT(" ") + ReadResult.Error),
			Entry.UnityGuid,
			Entry.UnityPath);
		return false;
	}

	const FUnityRawFbxMetadata& RawMetadata = *ReadResult.Metadata;
	TSet<FString> MaterialLookupKeys;
	if (MaterialMap)
	{
		// PopulateUnityFbxModelObjectNames() builds this inventory before Prefab
		// dependency expansion. BuildUnityPrefabObjectAliasGraph() may then replace
		// a raw mesh's provisional MeshRenderer/SkinnedMeshRenderer address with an
		// explicitly typed Unity YAML address. Rebuilding the inventory here would
		// discard that canonical correction immediately before material/visibility
		// consumers use it. If the initial metadata pass failed, the exact renderer
		// join below intentionally remains unresolved instead of recreating a
		// second, differently ordered identity graph.
		for (const FUnityRawFbxMaterialSlot& RawSlot : RawMetadata.MaterialSlots)
		{
			AddRawFbxMaterialInfo(Context, MeshGuid, *MaterialMap, RawSlot, MaterialLookupKeys);
		}
		for (const FUnityRawFbxMeshMaterialLayout& RawLayout :
			 RawMetadata.MeshMaterialLayouts)
		{
			AddRawFbxMeshMaterialLayout(*MaterialMap, RawLayout);
		}
		const TArray<USkeletalMesh*>* ImportedSkeletalMeshes =
			Context.SkeletalMeshesByGuid.Find(MeshGuid);
		TSet<USkeletalMesh*> UniqueImportedSkeletalMeshes;
		if (ImportedSkeletalMeshes)
		{
			for (USkeletalMesh* ImportedSkeletalMesh : *ImportedSkeletalMeshes)
			{
				if (ImportedSkeletalMesh)
				{
					UniqueImportedSkeletalMeshes.Add(ImportedSkeletalMesh);
				}
			}
		}
		MaterialMap->bHasReliableSkeletalImportOrder =
			UniqueImportedSkeletalMeshes.Num() == 1;
	}
	if (MorphTargetMap)
	{
		for (const FUnityRawFbxMorphTargetMesh& RawMesh : RawMetadata.MorphTargetMeshes)
		{
			AddRawFbxMorphTargetInfo(*MorphTargetMap, RawMesh);
		}
	}

	UE_LOG(
		LoglilToonUnityPackageImporter,
		Display,
		TEXT("Read FBX metadata with raw uFBX for %s (materials=%d, morphMeshes=%d, cacheHit=%s, readHashMs=%.3f, parseMs=%.3f)."),
		*Entry.UnityPath,
		MaterialLookupKeys.Num(),
		MorphTargetMap ? MorphTargetMap->Meshes.Num() : 0,
		ReadResult.bCacheHit ? TEXT("true") : TEXT("false"),
		ReadResult.FileReadAndHashSeconds * 1000.0,
		ReadResult.ParseSeconds * 1000.0);
	if (OutMaterialCount)
	{
		*OutMaterialCount = MaterialLookupKeys.Num();
	}
	return true;
}

const FUnityFbxMaterialMap* FindOrBuildUnityFbxMaterialMap(FlilToonUnityPackageImportContext& Context, const FString& MeshGuid)
{
	if (MeshGuid.IsEmpty())
	{
		return nullptr;
	}

	if (FUnityFbxMaterialMap* ExistingMap = Context.FbxMaterialMapsByGuid.Find(MeshGuid))
	{
		return ExistingMap;
	}

	FUnityPackageFileEntry* const* EntryPtr = Context.EntriesByGuid.Find(MeshGuid);
	if (!EntryPtr || !*EntryPtr || (*EntryPtr)->AssetTempFilename.IsEmpty() || !IsUnityModelEntry(**EntryPtr))
	{
		return nullptr;
	}

	FUnityFbxMaterialMap MaterialMap;
	InitializeFbxMaterialMap(MaterialMap, **EntryPtr);

	FUnityFbxMorphTargetMap PrebuiltMorphTargetMap;
	FUnityFbxMorphTargetMap* MorphTargetMapToPrebuild = Context.FbxMorphTargetMapsByGuid.Contains(MeshGuid) ? nullptr : &PrebuiltMorphTargetMap;
	if (MorphTargetMapToPrebuild)
	{
		InitializeFbxMorphTargetMap(*MorphTargetMapToPrebuild, **EntryPtr);
	}

	int32 MaterialCount = 0;
	if (!TryBuildUnityFbxMetadataMapsWithRawUfbx(
		Context,
		**EntryPtr,
		MeshGuid,
		&MaterialMap,
		MorphTargetMapToPrebuild,
		TEXT("FbxMaterialMapReadFailed"),
		FString::Printf(TEXT("Failed to read FBX material map for %s."), *(*EntryPtr)->UnityPath),
		&MaterialCount))
	{
		return nullptr;
	}

	if (MorphTargetMapToPrebuild && MorphTargetMapToPrebuild->Meshes.Num() > 0)
	{
		Context.FbxMorphTargetMapsByGuid.Add(MeshGuid, MoveTemp(*MorphTargetMapToPrebuild));
	}

	FUnityFbxMaterialMap& StoredMap = Context.FbxMaterialMapsByGuid.Add(MeshGuid, MoveTemp(MaterialMap));
	if (MaterialCount == 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("FbxMaterialMapEmpty"),
			FString::Printf(TEXT("%s FBX material map contains no material entries."), *(*EntryPtr)->UnityPath),
			(*EntryPtr)->UnityGuid,
			(*EntryPtr)->UnityPath);
	}
	return &StoredMap;
}

const FUnityFbxMorphTargetMap* FindOrBuildUnityFbxMorphTargetMap(FlilToonUnityPackageImportContext& Context, const FString& MeshGuid)
{
	if (MeshGuid.IsEmpty())
	{
		return nullptr;
	}

	if (FUnityFbxMorphTargetMap* ExistingMap = Context.FbxMorphTargetMapsByGuid.Find(MeshGuid))
	{
		return ExistingMap;
	}

	FUnityPackageFileEntry* const* EntryPtr = Context.EntriesByGuid.Find(MeshGuid);
	if (!EntryPtr || !*EntryPtr || (*EntryPtr)->AssetTempFilename.IsEmpty() || !IsUnityModelEntry(**EntryPtr))
	{
		return nullptr;
	}

	if (Context.Options.bTranslateMaterials && !Context.FbxMaterialMapsByGuid.Contains(MeshGuid))
	{
		FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
		if (FUnityFbxMorphTargetMap* ExistingMap = Context.FbxMorphTargetMapsByGuid.Find(MeshGuid))
		{
			return ExistingMap;
		}
	}

	FUnityFbxMorphTargetMap MorphTargetMap;
	InitializeFbxMorphTargetMap(MorphTargetMap, **EntryPtr);

	// Initial values need FBX channel boundaries and every target frame's full
	// weight. Interchange mesh nodes expose flattened imported targets but not
	// that channel metadata; the pinned raw uFBX reader retains it without a
	// second Autodesk FBX SDK parse.
	if (TryBuildUnityFbxMetadataMapsWithRawUfbx(
		Context,
		**EntryPtr,
		MeshGuid,
		nullptr,
		&MorphTargetMap,
		TEXT("FbxMorphTargetMapReadFailed"),
		FString::Printf(TEXT("Failed to read FBX morph target map for %s."), *(*EntryPtr)->UnityPath)))
	{
		const int32 MeshCount = MorphTargetMap.Meshes.Num();
		FUnityFbxMorphTargetMap& StoredMap = Context.FbxMorphTargetMapsByGuid.Add(MeshGuid, MoveTemp(MorphTargetMap));
		if (MeshCount == 0)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("FbxMorphTargetMapEmpty"),
				FString::Printf(TEXT("%s FBX morph target map contains no mesh entries."), *(*EntryPtr)->UnityPath),
				(*EntryPtr)->UnityGuid,
				(*EntryPtr)->UnityPath);
		}
		return &StoredMap;
	}

	// The bounded raw reader and UE's mesh importer intentionally use the same
	// pinned uFBX version. Do not retry a rejected source through the engine's
	// direct FUfbxParser here: that path enables external files and does not apply
	// this importer's allocator, hierarchy, element, or string limits.
	return nullptr;
}
