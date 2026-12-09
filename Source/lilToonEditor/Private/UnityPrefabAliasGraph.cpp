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
#include "UnityAnimatorDescriptor.h"

EUnityPrefabObjectKind ClassifyUnityModelPrefabObject(int64 FileId, const FString& Path)
{
	// A suffix alone is not authoritative because a GameObject may itself use a
	// component-like name. Recreate Unity's type-qualified ModelImporter fileID.
	if (FileId == MakeUnityModelImporterLocalFileId(TEXT("GameObject"), Path))
	{
		return EUnityPrefabObjectKind::GameObject;
	}
	if (FileId == MakeUnityModelImporterLocalFileId(TEXT("Transform"), Path) ||
		FileId == MakeUnityModelImporterLocalFileId(TEXT("RectTransform"), Path))
	{
		return EUnityPrefabObjectKind::Transform;
	}
	if (FileId == MakeUnityModelImporterLocalFileId(TEXT("MeshRenderer"), Path) ||
		FileId == MakeUnityModelImporterLocalFileId(TEXT("SkinnedMeshRenderer"), Path))
	{
		return EUnityPrefabObjectKind::Renderer;
	}
	if (FileId == MakeUnityModelImporterLocalFileId(TEXT("Animator"), Path))
	{
		return EUnityPrefabObjectKind::Animator;
	}
	return EUnityPrefabObjectKind::Unknown;
}

FString GetUnityModelOwningGameObjectPath(FString Path)
{
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	while (Path.RemoveFromEnd(TEXT("/")))
	{
	}
	int32 LastSeparator = INDEX_NONE;
	if (!Path.FindLastChar(TEXT('/'), LastSeparator))
	{
		return Path;
	}
	const FString LastSegment = Path.Mid(LastSeparator + 1);
	if (LastSegment == TEXT("Transform") ||
		LastSegment == TEXT("RectTransform") ||
		LastSegment == TEXT("MeshRenderer") ||
		LastSegment == TEXT("SkinnedMeshRenderer") ||
		LastSegment == TEXT("Animator"))
	{
		Path.LeftInline(LastSeparator, EAllowShrinking::No);
	}
	return Path;
}

FString GetUnityModelParentGameObjectPath(const FString& GameObjectPath)
{
	int32 LastSeparator = INDEX_NONE;
	if (!GameObjectPath.FindLastChar(TEXT('/'), LastSeparator) || LastSeparator <= 1)
	{
		return FString();
	}
	return GameObjectPath.Left(LastSeparator);
}

void MergeUnityPrefabTransformOverrideState(
	const FUnityPrefabTransformOverrideData& Source,
	FUnityPrefabTransformOverrideData& Destination)
{
	ApplyUnityTransformOverride(
		Source,
		Destination.LocalPosition,
		Destination.LocalRotation,
		Destination.LocalScale);
	Destination.LocalPositionMask |= Source.LocalPositionMask;
	Destination.LocalRotationMask |= Source.LocalRotationMask;
	Destination.LocalScaleMask |= Source.LocalScaleMask;
	Destination.Target = Source.Target;
}

bool AreSameUnityPrefabObjectRefs(
	const FUnityObjectRefLite& Left,
	const FUnityObjectRefLite& Right)
{
	return Left.FileId == Right.FileId &&
		Left.Guid.Equals(Right.Guid, ESearchCase::IgnoreCase);
}

void ResizeUnityPrefabAliasMaterialArray(
	FUnityPrefabObjectAliasData& Alias,
	int32 ArraySize)
{
	ArraySize = FMath::Max(ArraySize, 0);
	const int32 PreviousSize = Alias.bHasMaterialArraySizeOverride
		? Alias.MaterialArraySizeOverride
		: (Alias.bHasKnownMaterialArrayBaselineSize
			? FMath::Max(Alias.KnownMaterialArrayBaselineSize, 0)
			: INDEX_NONE);
	Alias.bHasMaterialArraySizeOverride = true;
	Alias.MaterialArraySizeOverride = ArraySize;
	for (auto It = Alias.MaterialOverrides.CreateIterator(); It; ++It)
	{
		if (It.Key() >= ArraySize)
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = Alias.MaterialCopiedSourceIndices.CreateIterator(); It; ++It)
	{
		if (It.Key() >= ArraySize)
		{
			It.RemoveCurrent();
		}
	}
	if (PreviousSize != INDEX_NONE && PreviousSize < ArraySize)
	{
		// When Unity loads a Prefab override that only grows Array.size, the new
		// elements are null. Copies of the last element come only from the
		// editor's SerializedProperty resize, and Unity then writes those copies
		// as explicit data entries (measured in Unity 2022.3).
		for (int32 Index = PreviousSize; Index < ArraySize; ++Index)
		{
			Alias.MaterialCopiedSourceIndices.Remove(Index);
			Alias.MaterialOverrides.Add(Index, FUnityObjectRefLite());
		}
	}
}

void ResizeUnityPrefabAliasBlendShapeArray(
	FUnityPrefabObjectAliasData& Alias,
	int32 ArraySize)
{
	ArraySize = FMath::Max(ArraySize, 0);
	const int32 PreviousSize = Alias.bHasBlendShapeArraySizeOverride
		? Alias.BlendShapeArraySizeOverride
		: (Alias.bHasKnownBlendShapeArrayBaselineSize
			? FMath::Max(Alias.KnownBlendShapeArrayBaselineSize, 0)
			: INDEX_NONE);
	Alias.bHasBlendShapeArraySizeOverride = true;
	Alias.BlendShapeArraySizeOverride = ArraySize;
	for (auto It = Alias.BlendShapeOverrides.CreateIterator(); It; ++It)
	{
		if (It.Key() >= ArraySize)
		{
			It.RemoveCurrent();
		}
	}
	if (PreviousSize != INDEX_NONE && PreviousSize < ArraySize)
	{
		for (int32 Index = PreviousSize; Index < ArraySize; ++Index)
		{
			Alias.BlendShapeOverrides.Add(Index, 0.0f);
		}
	}
}

void ApplyUnityPrefabAliasMaterialOverride(
	FUnityPrefabObjectAliasData& Alias,
	int32 MaterialIndex,
	const FUnityObjectRefLite& Material)
{
	if (MaterialIndex < 0)
	{
		return;
	}
	const int32 EffectiveSize = Alias.bHasMaterialArraySizeOverride
		? Alias.MaterialArraySizeOverride
		: (Alias.bHasKnownMaterialArrayBaselineSize
			? FMath::Max(Alias.KnownMaterialArrayBaselineSize, 0)
			: INDEX_NONE);
	if (EffectiveSize != INDEX_NONE && MaterialIndex >= EffectiveSize)
	{
		// Unity ignores an Array.data[i] override at or past the array end; it does
		// not grow the array (measured in Unity 2022.3).
		return;
	}
	Alias.MaterialCopiedSourceIndices.Remove(MaterialIndex);
	Alias.MaterialOverrides.Add(MaterialIndex, Material);
}

void ApplyUnityPrefabAliasBlendShapeOverride(
	FUnityPrefabObjectAliasData& Alias,
	int32 BlendShapeIndex,
	float Weight)
{
	if (BlendShapeIndex < 0)
	{
		return;
	}
	const int32 EffectiveSize = Alias.bHasBlendShapeArraySizeOverride
		? Alias.BlendShapeArraySizeOverride
		: (Alias.bHasKnownBlendShapeArrayBaselineSize
			? FMath::Max(Alias.KnownBlendShapeArrayBaselineSize, 0)
			: INDEX_NONE);
	if (EffectiveSize != INDEX_NONE && BlendShapeIndex >= EffectiveSize)
	{
		// Unity ignores an Array.data[i] override at or past the array end; it does
		// not grow the array (measured in Unity 2022.3).
		return;
	}
	Alias.BlendShapeOverrides.Add(BlendShapeIndex, Weight);
}

void ApplyUnityPrefabAliasRendererArrayOperations(
	const TArray<FUnityPrefabRendererArrayOperation>& Operations,
	FUnityPrefabObjectAliasData& Alias)
{
	// Unity's result does not depend on where Array.size sits among a set's
	// Array.data[i] entries (measured in Unity 2022.3), so the
	// sizes are applied first and the elements are then checked against them.
	auto IsResize = [](const FUnityPrefabRendererArrayOperation& Operation)
	{
		return Operation.Type == EUnityPrefabRendererArrayOperationType::ResizeMaterials ||
			Operation.Type == EUnityPrefabRendererArrayOperationType::ResizeBlendShapeWeights;
	};
	TArray<const FUnityPrefabRendererArrayOperation*> Ordered;
	Ordered.Reserve(Operations.Num());
	for (const FUnityPrefabRendererArrayOperation& Operation : Operations)
	{
		if (IsResize(Operation)) { Ordered.Add(&Operation); }
	}
	for (const FUnityPrefabRendererArrayOperation& Operation : Operations)
	{
		if (!IsResize(Operation)) { Ordered.Add(&Operation); }
	}
	for (const FUnityPrefabRendererArrayOperation* OperationPtr : Ordered)
	{
		const FUnityPrefabRendererArrayOperation& Operation = *OperationPtr;
		switch (Operation.Type)
		{
		case EUnityPrefabRendererArrayOperationType::ResizeMaterials:
			// Array.size is itself an exact final boundary. A missing inherited
			// baseline leaves the grown indices unknown, but it does not make the
			// serialized size unknown. The resize helper records the boundary
			// without manufacturing elements in that case.
			ResizeUnityPrefabAliasMaterialArray(
				Alias,
				Operation.IndexOrSize);
			break;
		case EUnityPrefabRendererArrayOperationType::SetMaterial:
			ApplyUnityPrefabAliasMaterialOverride(
				Alias,
				Operation.IndexOrSize,
				Operation.Material);
			break;
		case EUnityPrefabRendererArrayOperationType::ResizeBlendShapeWeights:
			ResizeUnityPrefabAliasBlendShapeArray(
				Alias,
				Operation.IndexOrSize);
			break;
		case EUnityPrefabRendererArrayOperationType::SetBlendShapeWeight:
			ApplyUnityPrefabAliasBlendShapeOverride(
				Alias,
				Operation.IndexOrSize,
				Operation.Weight);
			break;
		}
	}
}

void ApplyUnityPrefabAliasOverrideState(
	const FUnityPrefabAliasOverrideState& State,
	FUnityPrefabObjectAliasData& Alias)
{
	if (State.NameOverride.IsSet()) { Alias.Name = State.NameOverride.GetValue(); }
	if (State.AnimatorRootMotionOverride.IsSet())
	{
		Alias.bAnimatorApplyRootMotion = State.AnimatorRootMotionOverride.GetValue(); Alias.bHasAnimatorRootMotionOverride = true;
	}
	if (State.bHasActiveOverride)
	{
		Alias.bActive = State.bActive;
		Alias.bHasActiveOverride = true;
		Alias.bHasPrefabActiveOverride = true;
	}
	if (State.bHasRendererEnabledOverride)
	{
		Alias.bRendererEnabled = State.bRendererEnabled;
		Alias.bHasRendererEnabledOverride = true;
		Alias.bHasPrefabRendererEnabledOverride = true;
	}
	ApplyUnityPrefabAliasRendererArrayOperations(
		State.RendererArrayOperations,
		Alias);
	if (State.TransformOverride.HasAnyOverride())
	{
		MergeUnityPrefabTransformOverrideState(
			State.TransformOverride,
			Alias.TransformOverride);
		Alias.PrefabModifiedLocalPositionMask |=
			State.TransformOverride.LocalPositionMask;
		Alias.PrefabModifiedLocalRotationMask |=
			State.TransformOverride.LocalRotationMask;
		Alias.PrefabModifiedLocalScaleMask |=
			State.TransformOverride.LocalScaleMask;
	}
	if (State.bHasAnimatorAvatarOverride)
	{
		Alias.AnimatorAvatarGuid = State.AnimatorAvatarGuid;
		Alias.bHasAnimatorAvatarOverride = true;
	}
	if (State.bHasAnimatorControllerOverride)
	{
		Alias.AnimatorController = State.AnimatorController; Alias.bHasAnimatorControllerOverride = true;
	}
	for (const auto& Override : State.AnimatorDescriptorOverrides)
	{
		if (!ApplyUnityAnimatorDescriptorOverride(Alias.AnimatorDescriptor, Override))
		{
			Alias.AnimatorDescriptor.Unresolved.AddUnique(TEXT("Invalid Animator Descriptor modification: ") + Override.Property);
		}
	}
}

FString MakeUnityPrefabSerializedSourceLookupKey(
	const FString& AssetGuid,
	int64 PrefabInstanceFileId,
	const FString& SourceTargetKey)
{
	return AssetGuid.ToLower() + TEXT("|") +
		LexToString(PrefabInstanceFileId) + TEXT("|") + SourceTargetKey.ToLower();
}

namespace
{
/** Owns the indexes and diagnostics for one forward composition of a Prefab graph. */
class FUnityPrefabAliasGraphBuilder final
{
public:
	explicit FUnityPrefabAliasGraphBuilder(FlilToonUnityPackageImportContext& InContext) : Context(InContext) {}

	void Build()
	{
		Context.PrefabObjectAliases.Reset();
		Context.PrefabVariantExpansionOrder.Reset();
		IndexInputs();
		GatherModelEvidence();
		ReconcileModelEvidence();
		SeedModelAliases();
		SeedLocalAliases();
		ComposeAssets();
		Finalize();
	}

private:
	FlilToonUnityPackageImportContext& Context;
	TMap<FString, TMap<int64, int32>> AliasIndicesByAsset;
	int32 CollisionCount = 0;
	int32 ExplicitMismatchCount = 0;
	int32 InvalidComposedIdCount = 0;
	int32 DependencyCycleCount = 0;
	int32 MissingDependencyCount = 0;
	int32 UnresolvedOverrideCount = 0;
	int32 OverrideTypeMismatchCount = 0;
	int32 UnresolvedParentCount = 0;
	int32 ModelLeafEvidenceConflictCount = 0;

	TMap<FString, TArray<int32>> VariantIndicesByAsset;
	TMultiMap<FString, int32> SerializedIndicesBySource;
	TMap<FString, FUnityPrefabObjectAliasData> ModelLeafEvidenceByTargetKey;
	TMap<FString, uint8> AssetVisitState;
	TSet<FString> CyclicAssets;

	void IndexInputs()
	{
		for (int32 VariantIndex = 0; VariantIndex < Context.PrefabVariants.Num(); ++VariantIndex)
		{
			const FUnityPrefabVariantData& Variant = Context.PrefabVariants[VariantIndex];
			if (Variant.Source && !Variant.Source->UnityGuid.IsEmpty())
			{
				VariantIndicesByAsset.FindOrAdd(Variant.Source->UnityGuid.ToLower()).Add(VariantIndex);
			}
		}

		for (int32 SerializedIndex = 0;
			 SerializedIndex < Context.PrefabSerializedObjects.Num();
			 ++SerializedIndex)
		{
			const FUnityPrefabObjectAliasData& Serialized =
				Context.PrefabSerializedObjects[SerializedIndex];
			if (Serialized.PrefabInstanceFileId != 0 &&
				Serialized.CorrespondingSourceObject.FileId != 0)
			{
				const FString SourceTargetKey = MakeUnityPrefabTargetKey(
					Serialized.CorrespondingSourceObject);
				if (!SourceTargetKey.IsEmpty())
				{
					SerializedIndicesBySource.Add(
						MakeUnityPrefabSerializedSourceLookupKey(
							Serialized.AssetGuid,
							Serialized.PrefabInstanceFileId,
							SourceTargetKey),
						SerializedIndex);
				}
			}
		}
	}

	void AddAlias(FUnityPrefabObjectAliasData Alias)
	{
		if (Alias.AssetGuid.IsEmpty() || Alias.LocalFileId == 0)
		{
			return;
		}
		Alias.AssetGuid = Alias.AssetGuid.ToLower();
		Alias.CanonicalGuid = Alias.CanonicalGuid.ToLower();
		TMap<int64, int32>& AssetIndices = AliasIndicesByAsset.FindOrAdd(Alias.AssetGuid);
		if (const int32* ExistingIndex = AssetIndices.Find(Alias.LocalFileId))
		{
			FUnityPrefabObjectAliasData& Existing = Context.PrefabObjectAliases[*ExistingIndex];
			const bool bSameObject = Existing.Kind == Alias.Kind &&
				Existing.CanonicalFileId == Alias.CanonicalFileId &&
				Existing.CanonicalGuid.Equals(Alias.CanonicalGuid, ESearchCase::IgnoreCase) &&
				Existing.PrefabInstanceIdentity.Equals(
					Alias.PrefabInstanceIdentity,
					ESearchCase::IgnoreCase);
			if (bSameObject)
			{
				auto HasConflictingExactString = [](
					const FString& Left,
					const FString& Right)
				{
					return !Left.IsEmpty() && !Right.IsEmpty() &&
						!Left.Equals(Right, ESearchCase::CaseSensitive);
				};
				auto SameVector4 = [](const FVector4& Left, const FVector4& Right)
				{
					return FMath::IsNearlyEqual(Left.X, Right.X, 1.0e-9) &&
						FMath::IsNearlyEqual(Left.Y, Right.Y, 1.0e-9) &&
						FMath::IsNearlyEqual(Left.Z, Right.Z, 1.0e-9) &&
						FMath::IsNearlyEqual(Left.W, Right.W, 1.0e-9);
				};
				auto SameMapping = [](
					const FUnityToUnrealLocalTransformMapping& Left,
					const FUnityToUnrealLocalTransformMapping& Right)
				{
					return Left.bValid == Right.bValid &&
						Left.PositionFromUnityX.Equals(
							Right.PositionFromUnityX,
							1.0e-9) &&
						Left.PositionFromUnityY.Equals(
							Right.PositionFromUnityY,
							1.0e-9) &&
						Left.PositionFromUnityZ.Equals(
							Right.PositionFromUnityZ,
							1.0e-9) &&
						FQuat::ErrorAutoNormalize(
							Left.RotationBasis,
							Right.RotationBasis) <= 1.0e-9 &&
						Left.ScaleComponentFromUnity ==
							Right.ScaleComponentFromUnity;
				};
				const bool bGameObjectConflict =
					Existing.CanonicalGameObject.IsValid() &&
					Alias.CanonicalGameObject.IsValid() &&
					!AreSameUnityPrefabObjectRefs(
						Existing.CanonicalGameObject,
						Alias.CanonicalGameObject);
				const bool bCorrespondingSourceConflict =
					Existing.CorrespondingSourceObject.FileId != 0 &&
					Alias.CorrespondingSourceObject.FileId != 0 &&
					!AreSameUnityPrefabObjectRefs(
						Existing.CorrespondingSourceObject,
						Alias.CorrespondingSourceObject);
				const bool bPrefabInstanceConflict =
					Existing.PrefabInstanceFileId != 0 &&
					Alias.PrefabInstanceFileId != 0 &&
					Existing.PrefabInstanceFileId !=
						Alias.PrefabInstanceFileId;
				const bool bParentConflict =
					Existing.Kind == EUnityPrefabObjectKind::GameObject &&
					Existing.bCanonicalParentResolved &&
					Alias.bCanonicalParentResolved &&
					(!AreSameUnityPrefabObjectRefs(
						Existing.CanonicalParentGameObject,
						Alias.CanonicalParentGameObject) ||
						 (Existing.CanonicalParentGameObject.IsValid() &&
						  !Existing.CanonicalParentPrefabInstanceIdentity.Equals(
							  Alias.CanonicalParentPrefabInstanceIdentity,
							  ESearchCase::IgnoreCase)));
				const bool bSerializedParentConflict =
					Existing.Kind == EUnityPrefabObjectKind::Transform &&
					Existing.bHasSerializedParentTransform &&
					Alias.bHasSerializedParentTransform &&
					Existing.SerializedParentTransformFileId !=
						Alias.SerializedParentTransformFileId;
				const bool bPlacementParentConflict =
					Existing.Kind == EUnityPrefabObjectKind::GameObject &&
					Existing.PlacementParentTransformFileId != 0 &&
					Alias.PlacementParentTransformFileId != 0 &&
					Existing.PlacementParentTransformFileId !=
						Alias.PlacementParentTransformFileId;
				const bool bJointIdentityConflict =
					Existing.Kind == EUnityPrefabObjectKind::Transform &&
					HasConflictingExactString(
						Existing.ImportedJointUid,
						Alias.ImportedJointUid);
				const bool bSourceTransformConflict =
					Existing.Kind == EUnityPrefabObjectKind::Transform &&
					Existing.bHasSourceLocalTransform &&
					Alias.bHasSourceLocalTransform &&
					(!Existing.SourceLocalPosition.Equals(
						Alias.SourceLocalPosition,
						1.0e-9) ||
					 !SameVector4(
						Existing.SourceLocalRotation,
						Alias.SourceLocalRotation) ||
					 !Existing.SourceLocalScale.Equals(
						Alias.SourceLocalScale,
						1.0e-9) ||
						 !SameMapping(
							Existing.SourceToUnrealLocalMapping,
							Alias.SourceToUnrealLocalMapping));
				const bool bMaterialBaselineConflict =
					Existing.bHasKnownMaterialArrayBaselineSize &&
					Alias.bHasKnownMaterialArrayBaselineSize &&
					Existing.KnownMaterialArrayBaselineSize !=
						Alias.KnownMaterialArrayBaselineSize;
				const bool bBlendShapeBaselineConflict =
					Existing.bHasKnownBlendShapeArrayBaselineSize &&
					Alias.bHasKnownBlendShapeArrayBaselineSize &&
					Existing.KnownBlendShapeArrayBaselineSize !=
						Alias.KnownBlendShapeArrayBaselineSize;
				const bool bExistingHasEffectiveState =
					HasUnityPrefabAliasEffectiveState(Existing);
				const bool bAliasHasEffectiveState =
					HasUnityPrefabAliasEffectiveState(Alias);
				const bool bEffectiveStateConflict =
					bExistingHasEffectiveState &&
					bAliasHasEffectiveState &&
					!AreUnityPrefabAliasEffectiveStatesEquivalent(
						Existing,
						Alias);
				if (bGameObjectConflict || bCorrespondingSourceConflict ||
					bPrefabInstanceConflict || bParentConflict ||
					bSerializedParentConflict || bPlacementParentConflict ||
					bJointIdentityConflict || bSourceTransformConflict ||
					bMaterialBaselineConflict || bBlendShapeBaselineConflict ||
					bEffectiveStateConflict)
				{
					++CollisionCount;
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("UnityPrefabObjectAliasStructureConflict"),
						FString::Printf(
							TEXT("Skipped conflicting Prefab object fileID %lld in asset %s; identity, hierarchy, source Transform, or final state evidence disagreed."),
							Alias.LocalFileId,
							*Alias.AssetGuid),
						Alias.AssetGuid,
						FString());
					Existing.bAmbiguous = true;
					return;
				}
				if (!bExistingHasEffectiveState && bAliasHasEffectiveState)
				{
					CopyUnityPrefabAliasEffectiveState(Alias, Existing);
				}
				for (const FString& TargetKey : Alias.TargetKeys)
				{
					Existing.TargetKeys.AddUnique(TargetKey);
				}
				Existing.bExplicitSerializedMapping |= Alias.bExplicitSerializedMapping;
				if (Existing.CorrespondingSourceObject.FileId == 0 &&
					Alias.CorrespondingSourceObject.FileId != 0)
				{
					Existing.CorrespondingSourceObject =
						Alias.CorrespondingSourceObject;
				}
				if (Existing.PrefabInstanceFileId == 0)
				{
					Existing.PrefabInstanceFileId =
						Alias.PrefabInstanceFileId;
				}
				if (!Existing.CanonicalGameObject.IsValid() &&
					Alias.CanonicalGameObject.IsValid())
				{
					Existing.CanonicalGameObject = Alias.CanonicalGameObject;
				}
				if (Existing.Kind == EUnityPrefabObjectKind::GameObject &&
					!Existing.bCanonicalParentResolved &&
					Alias.bCanonicalParentResolved)
				{
					Existing.CanonicalParentGameObject =
						Alias.CanonicalParentGameObject;
					Existing.CanonicalParentPrefabInstanceIdentity =
						Alias.CanonicalParentPrefabInstanceIdentity;
					Existing.bCanonicalParentResolved = true;
				}
				if (Existing.Kind == EUnityPrefabObjectKind::Transform &&
					!Existing.bHasSerializedParentTransform &&
					Alias.bHasSerializedParentTransform)
				{
					Existing.SerializedParentTransformFileId =
						Alias.SerializedParentTransformFileId;
					Existing.bHasSerializedParentTransform = true;
				}
				if (Existing.Kind == EUnityPrefabObjectKind::GameObject &&
					Existing.PlacementParentTransformFileId == 0)
				{
					Existing.PlacementParentTransformFileId =
						Alias.PlacementParentTransformFileId;
				}
				if (Existing.Name.IsEmpty())
				{
					Existing.Name = Alias.Name;
				}
				if (Existing.Path.IsEmpty())
				{
					Existing.Path = Alias.Path;
				}
				if (!Existing.bHasSourceLocalTransform &&
					Alias.bHasSourceLocalTransform)
				{
					Existing.bHasSourceLocalTransform = true;
					Existing.SourceLocalPosition = Alias.SourceLocalPosition;
					Existing.SourceLocalRotation = Alias.SourceLocalRotation;
					Existing.SourceLocalScale = Alias.SourceLocalScale;
					Existing.SourceToUnrealLocalMapping =
						Alias.SourceToUnrealLocalMapping;
				}
				if (Existing.ImportedJointUid.IsEmpty())
				{
					Existing.ImportedJointUid = Alias.ImportedJointUid;
				}
				if (!Existing.bHasKnownMaterialArrayBaselineSize &&
					Alias.bHasKnownMaterialArrayBaselineSize)
				{
					Existing.bHasKnownMaterialArrayBaselineSize = true;
					Existing.KnownMaterialArrayBaselineSize =
						Alias.KnownMaterialArrayBaselineSize;
				}
				if (!Existing.bHasKnownBlendShapeArrayBaselineSize &&
					Alias.bHasKnownBlendShapeArrayBaselineSize)
				{
					Existing.bHasKnownBlendShapeArrayBaselineSize = true;
					Existing.KnownBlendShapeArrayBaselineSize =
						Alias.KnownBlendShapeArrayBaselineSize;
				}
				return;
			}
			if (!Existing.bAmbiguous)
			{
				++CollisionCount;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("UnityPrefabObjectAliasCollision"),
					FString::Printf(
						TEXT("Skipped ambiguous Prefab object fileID %lld in asset %s; it resolved to both %s:%lld and %s:%lld."),
						Alias.LocalFileId,
						*Alias.AssetGuid,
						*Existing.CanonicalGuid,
						Existing.CanonicalFileId,
						*Alias.CanonicalGuid,
						Alias.CanonicalFileId),
					Alias.AssetGuid,
					FString());
			}
			Existing.bAmbiguous = true;
			return;
		}

		const int32 NewIndex = Context.PrefabObjectAliases.Add(MoveTemp(Alias));
		AssetIndices.Add(Context.PrefabObjectAliases[NewIndex].LocalFileId, NewIndex);
	}

	void GatherModelEvidence()
	{
		// Raw FBX reconstruction is normally the complete ModelPrefab inventory, but
		// Unity YAML can identify additional model objects authoritatively: a typed
		// Prefab modification target or a stripped object's corresponding source. Use
		// only those explicit addresses to fill inventory gaps; never infer an object
		// from its name or archive order.
		auto MakeSerializedLocalAddressKey = [](
			const FString& AssetGuid,
			int64 LocalFileId)
		{
			return AssetGuid.IsEmpty() || LocalFileId == 0
				? FString()
				: AssetGuid.ToLower() + TEXT("|") + LexToString(LocalFileId);
		};
		TMap<FString, int32> UniqueSerializedIndexByLocalAddress;
		TSet<FString> AmbiguousSerializedLocalAddresses;
		TMap<FString, int32> UniqueTransformIndexByOwningGameObject;
		TSet<FString> AmbiguousTransformOwners;
		auto AddUniqueSerializedIndex = [](
			const FString& Key,
			int32 Index,
			TMap<FString, int32>& UniqueIndices,
			TSet<FString>& AmbiguousKeys)
		{
			if (Key.IsEmpty() || AmbiguousKeys.Contains(Key))
			{
				return;
			}
			if (UniqueIndices.Contains(Key))
			{
				UniqueIndices.Remove(Key);
				AmbiguousKeys.Add(Key);
				return;
			}
			UniqueIndices.Add(Key, Index);
		};
		for (int32 SerializedIndex = 0;
			 SerializedIndex < Context.PrefabSerializedObjects.Num();
			 ++SerializedIndex)
		{
			const FUnityPrefabObjectAliasData& Serialized =
				Context.PrefabSerializedObjects[SerializedIndex];
			AddUniqueSerializedIndex(
				MakeSerializedLocalAddressKey(
					Serialized.AssetGuid,
					Serialized.LocalFileId),
				SerializedIndex,
				UniqueSerializedIndexByLocalAddress,
				AmbiguousSerializedLocalAddresses);
			if (Serialized.Kind == EUnityPrefabObjectKind::Transform &&
				Serialized.CanonicalGameObject.FileId != 0)
			{
				AddUniqueSerializedIndex(
					MakeSerializedLocalAddressKey(
						Serialized.AssetGuid,
						Serialized.CanonicalGameObject.FileId),
					SerializedIndex,
					UniqueTransformIndexByOwningGameObject,
					AmbiguousTransformOwners);
			}
		}
		auto FindSerializedObject = [this, &MakeSerializedLocalAddressKey, &UniqueSerializedIndexByLocalAddress](
				const FString& AssetGuid,
				int64 LocalFileId) -> const FUnityPrefabObjectAliasData*
		{
			const int32* Index = UniqueSerializedIndexByLocalAddress.Find(
				MakeSerializedLocalAddressKey(AssetGuid, LocalFileId));
			return Index && Context.PrefabSerializedObjects.IsValidIndex(*Index)
				? &Context.PrefabSerializedObjects[*Index]
				: nullptr;
		};
		auto FindOwningTransform = [this, &MakeSerializedLocalAddressKey, &UniqueTransformIndexByOwningGameObject](
				const FString& AssetGuid,
				int64 GameObjectFileId) -> const FUnityPrefabObjectAliasData*
		{
			const int32* Index = UniqueTransformIndexByOwningGameObject.Find(
				MakeSerializedLocalAddressKey(AssetGuid, GameObjectFileId));
			return Index && Context.PrefabSerializedObjects.IsValidIndex(*Index)
				? &Context.PrefabSerializedObjects[*Index]
				: nullptr;
		};
		auto SameObjectRef = [](const FUnityObjectRefLite& Left, const FUnityObjectRefLite& Right)
		{
			return Left.FileId == Right.FileId &&
				Left.Guid.Equals(Right.Guid, ESearchCase::IgnoreCase);
		};
		auto AddModelLeafEvidence = [this, &SameObjectRef](FUnityPrefabObjectAliasData Evidence)
		{
			if (Evidence.LocalFileId == 0 ||
				Evidence.Kind == EUnityPrefabObjectKind::Unknown ||
				!IsUnityModelSourceGuidForPrefabSynthesis(
					Context,
					Evidence.AssetGuid))
			{
				return;
			}
			Evidence.AssetGuid = Evidence.AssetGuid.ToLower();
			Evidence.CanonicalGuid = Evidence.AssetGuid;
			Evidence.CanonicalFileId = Evidence.LocalFileId;
			if (Evidence.Kind == EUnityPrefabObjectKind::GameObject)
			{
				Evidence.CanonicalGameObject.Guid = Evidence.AssetGuid;
				Evidence.CanonicalGameObject.FileId = Evidence.LocalFileId;
			}
			const FString TargetKey = MakeUnityPrefabTargetKey(
				Evidence.AssetGuid,
				Evidence.LocalFileId);
			if (TargetKey.IsEmpty())
			{
				return;
			}
			AddUnityPrefabTargetKey(
				Evidence.TargetKeys,
				Evidence.AssetGuid,
				Evidence.LocalFileId);
			FUnityPrefabObjectAliasData* Existing =
				ModelLeafEvidenceByTargetKey.Find(TargetKey);
			if (!Existing)
			{
				ModelLeafEvidenceByTargetKey.Add(TargetKey, MoveTemp(Evidence));
				return;
			}
			if (Existing->bAmbiguous)
			{
				return;
			}
			const bool bKindConflict = Existing->Kind != Evidence.Kind;
			const bool bOwnerConflict =
				Existing->CanonicalGameObject.IsValid() &&
				Evidence.CanonicalGameObject.IsValid() &&
				!SameObjectRef(
					Existing->CanonicalGameObject,
					Evidence.CanonicalGameObject);
			const bool bParentConflict =
				Existing->Kind == EUnityPrefabObjectKind::GameObject &&
				Existing->bCanonicalParentResolved &&
				Evidence.bCanonicalParentResolved &&
				!SameObjectRef(
					Existing->CanonicalParentGameObject,
					Evidence.CanonicalParentGameObject);
			if (bKindConflict || bOwnerConflict || bParentConflict)
			{
				Existing->bAmbiguous = true;
				++ModelLeafEvidenceConflictCount;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("UnityPrefabModelLeafEvidenceConflict"),
					FString::Printf(
						TEXT("Skipped conflicting typed YAML evidence for model object %s:%lld."),
						*Evidence.AssetGuid,
						Evidence.LocalFileId),
					Evidence.AssetGuid,
					FString());
				return;
			}
			if (!Existing->CanonicalGameObject.IsValid())
			{
				Existing->CanonicalGameObject = Evidence.CanonicalGameObject;
			}
			if (Existing->Kind == EUnityPrefabObjectKind::GameObject &&
				!Existing->bCanonicalParentResolved &&
				Evidence.bCanonicalParentResolved)
			{
				Existing->CanonicalParentGameObject =
					Evidence.CanonicalParentGameObject;
				Existing->bCanonicalParentResolved = true;
			}
		};

		for (const FUnityPrefabObjectAliasData& Serialized :
			 Context.PrefabSerializedObjects)
		{
			if (!Serialized.CorrespondingSourceObject.IsValid() ||
				Serialized.CorrespondingSourceObject.FileId == 0 ||
				!IsUnityModelSourceGuidForPrefabSynthesis(
					Context,
					Serialized.CorrespondingSourceObject.Guid))
			{
				continue;
			}

			FUnityPrefabObjectAliasData Evidence;
			Evidence.AssetGuid = Serialized.CorrespondingSourceObject.Guid;
			Evidence.LocalFileId = Serialized.CorrespondingSourceObject.FileId;
			Evidence.Kind = Serialized.Kind;
			if (Evidence.Kind != EUnityPrefabObjectKind::GameObject &&
				Serialized.CanonicalGameObject.FileId != 0)
			{
				const FUnityPrefabObjectAliasData* LocalGameObject =
					FindSerializedObject(
						Serialized.AssetGuid,
						Serialized.CanonicalGameObject.FileId);
				if (LocalGameObject &&
					LocalGameObject->Kind == EUnityPrefabObjectKind::GameObject &&
					LocalGameObject->CorrespondingSourceObject.FileId != 0 &&
					LocalGameObject->CorrespondingSourceObject.Guid.Equals(
						Evidence.AssetGuid,
						ESearchCase::IgnoreCase))
				{
					Evidence.CanonicalGameObject =
						LocalGameObject->CorrespondingSourceObject;
				}
			}
			else if (Evidence.Kind == EUnityPrefabObjectKind::GameObject)
			{
				const FUnityPrefabObjectAliasData* LocalTransform =
					FindOwningTransform(
						Serialized.AssetGuid,
						Serialized.LocalFileId);
				if (LocalTransform && LocalTransform->bHasSerializedParentTransform)
				{
					if (LocalTransform->SerializedParentTransformFileId == 0)
					{
						Evidence.bCanonicalParentResolved = true;
					}
					else if (const FUnityPrefabObjectAliasData* ParentTransform =
						FindSerializedObject(
							Serialized.AssetGuid,
							LocalTransform->SerializedParentTransformFileId))
					{
						const FUnityPrefabObjectAliasData* ParentGameObject =
							FindSerializedObject(
								Serialized.AssetGuid,
								ParentTransform->CanonicalGameObject.FileId);
						if (ParentTransform->Kind == EUnityPrefabObjectKind::Transform &&
							ParentGameObject &&
							ParentGameObject->Kind == EUnityPrefabObjectKind::GameObject &&
							ParentGameObject->CorrespondingSourceObject.FileId != 0 &&
							ParentGameObject->CorrespondingSourceObject.Guid.Equals(
								Evidence.AssetGuid,
								ESearchCase::IgnoreCase))
						{
							Evidence.CanonicalParentGameObject =
								ParentGameObject->CorrespondingSourceObject;
							Evidence.bCanonicalParentResolved = true;
						}
					}
				}
			}
			AddModelLeafEvidence(MoveTemp(Evidence));
		}

		auto AddModelTargetEvidence = [this, &AddModelLeafEvidence](
				const FUnityPrefabVariantData& Variant,
				const FUnityObjectRefLite& Target,
				EUnityPrefabObjectKind Kind)
		{
			FString TargetGuid = Target.Guid;
			if (TargetGuid.IsEmpty() &&
				IsUnityModelSourceGuidForPrefabSynthesis(
					Context,
					Variant.SourcePrefabGuid))
			{
				TargetGuid = Variant.SourcePrefabGuid;
			}
			FUnityPrefabObjectAliasData Evidence;
			Evidence.AssetGuid = TargetGuid;
			Evidence.LocalFileId = Target.FileId;
			Evidence.Kind = Kind;
			AddModelLeafEvidence(MoveTemp(Evidence));
		};
		for (const FUnityPrefabVariantData& Variant : Context.PrefabVariants)
		{
			for (const FUnityPrefabActiveOverrideData& Override : Variant.OrderedActiveOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::GameObject);
			}
			for (const FUnityPrefabRendererEnabledOverrideData& Override :
				 Variant.OrderedRendererEnabledOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
			}
			for (const FUnityPrefabMaterialOverrideData& Override : Variant.OrderedMaterialOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
			}
			for (const FUnityPrefabBlendShapeOverrideData& Override : Variant.OrderedBlendShapeOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
			}
			for (const FUnityPrefabRendererArraySizeOverrideData& Override :
				Variant.OrderedRendererArraySizeOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
			}
			for (const FUnityPrefabTransformComponentOverrideData& Override : Variant.OrderedTransformOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::Transform);
			}
			for (const FUnityPrefabAnimatorAvatarOverrideData& Override : Variant.OrderedAnimatorAvatarOverrides)
			{
				AddModelTargetEvidence(
					Variant,
					Override.Target,
					EUnityPrefabObjectKind::Animator);
			}
			for (const auto& Override : Variant.OrderedAnimatorControllerOverrides)
			{
				AddModelTargetEvidence(Variant, Override.Target, EUnityPrefabObjectKind::Animator);
			}
			for (const auto& Override : Variant.OrderedAnimatorRootMotionOverrides)
			{
				AddModelTargetEvidence(Variant, Override.Key, EUnityPrefabObjectKind::Animator);
			}
		}
	}

	void ReconcileModelEvidence()
	{
		// A raw mesh can be classified as MeshRenderer or SkinnedMeshRenderer from
		// its deformers. When typed Unity YAML proves the other component type, the
		// fileID hash itself must match that exact path. Replace only that generated
		// alternative; conflicting or non-unique candidates remain unresolved.
		for (TPair<FString, FUnityPrefabObjectAliasData>& EvidencePair :
			 ModelLeafEvidenceByTargetKey)
		{
			FUnityPrefabObjectAliasData& Evidence = EvidencePair.Value;
			if (Evidence.bAmbiguous)
			{
				continue;
			}
			TMap<int64, FString>* ObjectPaths = FindMutableUnityGuidValue(
				Context.ModelObjectPathsByGuid,
				Evidence.AssetGuid);
			TMap<int64, FString>* ObjectNames = FindMutableUnityGuidValue(
				Context.ModelObjectNamesByGuid,
				Evidence.AssetGuid);
			TSet<int64>* AmbiguousObjectFileIds = FindMutableUnityGuidValue(
				Context.ModelAmbiguousObjectFileIdsByGuid,
				Evidence.AssetGuid);
			if (!ObjectPaths || !ObjectNames)
			{
				continue;
			}
			if (AmbiguousObjectFileIds &&
				AmbiguousObjectFileIds->Contains(Evidence.LocalFileId))
			{
				continue;
			}
			Evidence.Path = ObjectPaths->FindRef(Evidence.LocalFileId);
			Evidence.Name = ObjectNames->FindRef(Evidence.LocalFileId);
			if (!Evidence.Path.IsEmpty())
			{
				const EUnityPrefabObjectKind RegisteredKind =
					ClassifyUnityModelPrefabObject(
						Evidence.LocalFileId,
						Evidence.Path);
				bool bConflictingRegisteredObject =
					RegisteredKind != Evidence.Kind;
				if (!bConflictingRegisteredObject &&
					Evidence.Kind == EUnityPrefabObjectKind::Renderer &&
					Evidence.CanonicalGameObject.FileId != 0)
				{
					const FString ExpectedOwningPath = ObjectPaths->FindRef(
						Evidence.CanonicalGameObject.FileId);
					bConflictingRegisteredObject =
						!ExpectedOwningPath.IsEmpty() &&
						!GetUnityModelOwningGameObjectPath(Evidence.Path).Equals(
							ExpectedOwningPath,
							ESearchCase::CaseSensitive);
				}
				if (bConflictingRegisteredObject)
				{
					Evidence.bAmbiguous = true;
					if (!AmbiguousObjectFileIds)
					{
						AmbiguousObjectFileIds =
							&Context.ModelAmbiguousObjectFileIdsByGuid.FindOrAdd(
								Evidence.AssetGuid);
					}
					AmbiguousObjectFileIds->Add(Evidence.LocalFileId);
					ObjectNames->Remove(Evidence.LocalFileId);
					ObjectPaths->Remove(Evidence.LocalFileId);
					if (TMap<int64, FUnityModelSourceTransformData>* SourceTransforms =
						FindMutableUnityGuidValue(
							Context.ModelSourceTransformsByGuid,
							Evidence.AssetGuid))
					{
						SourceTransforms->Remove(Evidence.LocalFileId);
					}
					if (TSet<int64>* BoneTransforms = FindMutableUnityGuidValue(
						Context.ModelBoneTransformFileIdsByGuid,
						Evidence.AssetGuid))
					{
						BoneTransforms->Remove(Evidence.LocalFileId);
					}
					if (TMap<int64, FUnityModelRendererSourceIdentity>* Identities =
						FindMutableUnityGuidValue(
							Context.ModelRendererSourceIdentitiesByGuid,
							Evidence.AssetGuid))
					{
						Identities->Remove(Evidence.LocalFileId);
					}
					if (TMap<int64, int32>* Baselines = FindMutableUnityGuidValue(
						Context.ModelRendererMaterialArrayBaselineSizesByGuid,
						Evidence.AssetGuid))
					{
						Baselines->Remove(Evidence.LocalFileId);
					}
					if (TMap<int64, int32>* Baselines = FindMutableUnityGuidValue(
						Context.ModelRendererBlendShapeArrayBaselineSizesByGuid,
						Evidence.AssetGuid))
					{
						Baselines->Remove(Evidence.LocalFileId);
					}
					++ModelLeafEvidenceConflictCount;
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("UnityPrefabModelObjectFileIdCollision"),
						FString::Printf(
							TEXT("Skipped model object %s:%lld because exact typed YAML and generated type/path evidence claim different objects."),
							*Evidence.AssetGuid,
							Evidence.LocalFileId),
						Evidence.AssetGuid,
						FString());
					continue;
				}
			}
			if (Evidence.Kind != EUnityPrefabObjectKind::Renderer ||
				!Evidence.Path.IsEmpty())
			{
				continue;
			}

			TArray<FString> CandidatePaths;
			auto AddRendererPathCandidate = [
				&CandidatePaths,
				&Evidence](const FString& OwningGameObjectPath)
			{
				if (OwningGameObjectPath.IsEmpty())
				{
					return;
				}
				for (const TCHAR* ComponentType : {
					TEXT("MeshRenderer"),
					TEXT("SkinnedMeshRenderer")})
				{
					const FString CandidatePath =
						OwningGameObjectPath / ComponentType;
					if (MakeUnityModelImporterLocalFileId(
							ComponentType,
							CandidatePath) == Evidence.LocalFileId)
					{
						CandidatePaths.AddUnique(CandidatePath);
					}
				}
			};
			if (Evidence.CanonicalGameObject.FileId != 0)
			{
				AddRendererPathCandidate(
					ObjectPaths->FindRef(Evidence.CanonicalGameObject.FileId));
			}
			for (const TPair<int64, FString>& PathPair : *ObjectPaths)
			{
				if (ClassifyUnityModelPrefabObject(
						PathPair.Key,
						PathPair.Value) == EUnityPrefabObjectKind::Renderer)
				{
					AddRendererPathCandidate(
						GetUnityModelOwningGameObjectPath(PathPair.Value));
				}
			}
			if (CandidatePaths.Num() != 1)
			{
				continue;
			}

			Evidence.Path = CandidatePaths[0];
			ObjectPaths->Add(Evidence.LocalFileId, Evidence.Path);
			const FString OwningPath =
				GetUnityModelOwningGameObjectPath(Evidence.Path);
			const bool bSkinned = Evidence.Path.EndsWith(
				TEXT("/SkinnedMeshRenderer"),
				ESearchCase::CaseSensitive);
			const TCHAR* OtherType = bSkinned
				? TEXT("MeshRenderer")
				: TEXT("SkinnedMeshRenderer");
			const FString OtherPath = OwningPath / OtherType;
			const int64 OtherFileId = MakeUnityModelImporterLocalFileId(
				OtherType,
				OtherPath);
			const FString OtherTargetKey = MakeUnityPrefabTargetKey(
				Evidence.AssetGuid,
				OtherFileId);
			if (OtherFileId != Evidence.LocalFileId &&
				!ModelLeafEvidenceByTargetKey.Contains(OtherTargetKey) &&
				ObjectPaths->FindRef(OtherFileId) == OtherPath)
			{
				// Raw FBX can only tell whether a mesh is deformed; Unity YAML is the
				// authoritative component type. Keep the raw node provenance, but move
				// every renderer-keyed datum to the explicitly typed fileID atomically.
				// Leaving RendererSourceIdentities (or an array baseline) on OtherFileId
				// makes the alias graph and material/visibility consumers name different
				// canonical objects even though both came from this exact raw node.
				FUnityModelRendererSourceIdentity CorrectedRendererIdentity;
				bool bHasCorrectedRendererIdentity = false;
				if (TMap<int64, FUnityModelRendererSourceIdentity>* RendererIdentities =
					FindMutableUnityGuidValue(
						Context.ModelRendererSourceIdentitiesByGuid,
						Evidence.AssetGuid))
				{
					FUnityModelRendererSourceIdentity* OtherIdentity =
						RendererIdentities->Find(OtherFileId);
					FUnityModelRendererSourceIdentity* ExplicitIdentity =
						RendererIdentities->Find(Evidence.LocalFileId);
					if (OtherIdentity)
					{
						FUnityModelRendererSourceIdentity CorrectedIdentity =
							*OtherIdentity;
						CorrectedIdentity.bSkinned = bSkinned;
						if (!ExplicitIdentity)
						{
							RendererIdentities->Add(
								Evidence.LocalFileId,
								MoveTemp(CorrectedIdentity));
						}
						else
						{
							const bool bSameRawNode =
								!ExplicitIdentity->ImportedNodeUid.IsEmpty() &&
								ExplicitIdentity->ImportedNodeUid.Equals(
									CorrectedIdentity.ImportedNodeUid,
									ESearchCase::CaseSensitive) &&
								ExplicitIdentity->MeshUid.Equals(
									CorrectedIdentity.MeshUid,
									ESearchCase::CaseSensitive) &&
								ExplicitIdentity->bSkinned == CorrectedIdentity.bSkinned;
							ExplicitIdentity->bAmbiguous |=
								CorrectedIdentity.bAmbiguous || !bSameRawNode;
						}
						if (const FUnityModelRendererSourceIdentity* DestinationIdentity =
							RendererIdentities->Find(Evidence.LocalFileId);
							DestinationIdentity && !DestinationIdentity->bAmbiguous &&
							!DestinationIdentity->ImportedNodeUid.IsEmpty())
						{
							CorrectedRendererIdentity = *DestinationIdentity;
							bHasCorrectedRendererIdentity = true;
						}
						RendererIdentities->Remove(OtherFileId);
					}
				}
				if (bHasCorrectedRendererIdentity)
				{
					if (FUnityFbxMaterialMap* MaterialMap = FindMutableUnityGuidValue(
							Context.FbxMaterialMapsByGuid,
							Evidence.AssetGuid))
					{
						auto RemapMaterialInfo = [
							OtherFileId,
							NewFileId = Evidence.LocalFileId,
							&CorrectedRendererIdentity](FUnityFbxMaterialInfo& Info)
						{
							if (Info.RendererFileId == OtherFileId &&
								!Info.ImportedNodeUid.IsEmpty() &&
								Info.ImportedNodeUid.Equals(
									CorrectedRendererIdentity.ImportedNodeUid,
									ESearchCase::CaseSensitive) &&
								(CorrectedRendererIdentity.MeshUid.IsEmpty() ||
								 (!Info.MeshUid.IsEmpty() &&
								  Info.MeshUid.Equals(
									  CorrectedRendererIdentity.MeshUid,
									  ESearchCase::CaseSensitive))))
							{
								Info.RendererFileId = NewFileId;
							}
						};
						for (FUnityFbxMaterialInfo& Info : MaterialMap->NodeMaterials)
						{
							RemapMaterialInfo(Info);
						}
						for (FUnityFbxMaterialInfo& Info :
							 MaterialMap->NodeMaterialsInSkeletalImportOrder)
						{
							RemapMaterialInfo(Info);
						}
					}
				}

				auto MoveExactArrayBaseline = [
					&Evidence,
					OtherFileId](TMap<int64, int32>* Baselines)
				{
					if (!Baselines)
					{
						return;
					}
					const int32* OtherSize = Baselines->Find(OtherFileId);
					if (!OtherSize)
					{
						return;
					}
					if (const int32* ExplicitSize =
						Baselines->Find(Evidence.LocalFileId))
					{
						if (*ExplicitSize != *OtherSize)
						{
							// Conflicting complete-array evidence has no safe
							// precedence. Drop both baselines; element differences can
							// still be applied without inventing an array length.
							Baselines->Remove(Evidence.LocalFileId);
						}
					}
					else
					{
						Baselines->Add(Evidence.LocalFileId, *OtherSize);
					}
					Baselines->Remove(OtherFileId);
				};
				MoveExactArrayBaseline(FindMutableUnityGuidValue(
					Context.ModelRendererMaterialArrayBaselineSizesByGuid,
					Evidence.AssetGuid));
				if (TMap<int64, int32>* BlendShapeBaselines =
					FindMutableUnityGuidValue(
						Context.ModelRendererBlendShapeArrayBaselineSizesByGuid,
						Evidence.AssetGuid))
				{
					if (bSkinned)
					{
						MoveExactArrayBaseline(BlendShapeBaselines);
					}
					else
					{
						// A typed MeshRenderer has no serialized
						// m_BlendShapeWeights array even if the source FBX mesh
						// contains blend-shape deformers.
						BlendShapeBaselines->Remove(OtherFileId);
						BlendShapeBaselines->Remove(Evidence.LocalFileId);
					}
				}

				ObjectPaths->Remove(OtherFileId);
				ObjectNames->Remove(OtherFileId);
			}
			if (Evidence.Name.IsEmpty() &&
				Evidence.CanonicalGameObject.FileId != 0)
			{
				Evidence.Name = ObjectNames->FindRef(
					Evidence.CanonicalGameObject.FileId);
			}
			ObjectNames->FindOrAdd(
				Evidence.LocalFileId,
				Evidence.Name.IsEmpty() ? FPaths::GetCleanFilename(OwningPath) : Evidence.Name);
		}
	}

	void SeedModelAliases()
	{
		// Imported models are graph leaves. Their complete known object inventory is
		// seeded first, then every Prefab placement is composed forward from it.
		for (const TPair<FString, TMap<int64, FString>>& ModelNamesPair :
			Context.ModelObjectNamesByGuid)
		{
			const FString ModelGuid = ModelNamesPair.Key.ToLower();
			const TSet<int64>* AmbiguousObjectFileIds = FindUnityGuidValue(
				Context.ModelAmbiguousObjectFileIdsByGuid,
				ModelGuid);
			const TMap<int64, FString>* Paths = FindUnityGuidValue(
				Context.ModelObjectPathsByGuid,
				ModelGuid);
			const TMap<int64, FUnityModelSourceTransformData>* SourceTransforms =
				FindUnityGuidValue(
					Context.ModelSourceTransformsByGuid,
					ModelGuid);
			const TMap<int64, int32>* MaterialArrayBaselineSizes = FindUnityGuidValue(
				Context.ModelRendererMaterialArrayBaselineSizesByGuid,
				ModelGuid);
			const TMap<int64, int32>* BlendShapeArrayBaselineSizes = FindUnityGuidValue(
				Context.ModelRendererBlendShapeArrayBaselineSizesByGuid,
				ModelGuid);
			const FUnityModelImportSettings* ImportSettings = FindUnityGuidValue(
				Context.ModelImportSettingsByGuid,
				ModelGuid);
			const bool bBakeAxisConversion = ImportSettings &&
				ImportSettings->bHasBakeAxisConversion &&
				ImportSettings->bBakeAxisConversion;
			const double* SourceUnitScaleToCentimeters = FindUnityGuidValue(
				Context.ModelUnitScaleToCentimetersByGuid,
				ModelGuid);
			double SourcePositionToUnityScale = ImportSettings &&
				ImportSettings->bHasGlobalScale
					? ImportSettings->GlobalScale
					: 1.0;
			if (SourceUnitScaleToCentimeters &&
				FMath::IsFinite(*SourceUnitScaleToCentimeters) &&
				*SourceUnitScaleToCentimeters > UE_SMALL_NUMBER)
			{
				// Raw uFBX node translations remain in source-file units so metadata
				// extraction does not run MODIFY_GEOMETRY over the entire scene. Convert
				// only the retained node-local values to Unity metres. Disabling
				// ModelImporter.useFileScale cancels this file-unit factor exactly.
				SourcePositionToUnityScale *=
					*SourceUnitScaleToCentimeters / 100.0;
				if (ImportSettings && ImportSettings->bHasUseFileScale &&
					!ImportSettings->bUseFileScale)
				{
					SourcePositionToUnityScale *=
						100.0 / *SourceUnitScaleToCentimeters;
				}
			}
			else
			{
				SourcePositionToUnityScale = 0.0;
			}
			const bool bHasValidSourcePositionScale =
				FMath::IsFinite(SourcePositionToUnityScale) &&
				SourcePositionToUnityScale > UE_SMALL_NUMBER;
			TMap<FString, int64> ModelGameObjectsByPath;
			if (Paths)
			{
				for (const TPair<int64, FString>& ObjectPair : ModelNamesPair.Value)
				{
					const FString ObjectPath = Paths->FindRef(ObjectPair.Key);
					if (ClassifyUnityModelPrefabObject(ObjectPair.Key, ObjectPath) ==
						EUnityPrefabObjectKind::GameObject)
					{
						ModelGameObjectsByPath.Add(
							GetUnityModelOwningGameObjectPath(ObjectPath),
							ObjectPair.Key);
					}
				}
			}
			bool bHasAnimator = false;
			for (const TPair<int64, FString>& ObjectPair : ModelNamesPair.Value)
			{
				if (AmbiguousObjectFileIds &&
					AmbiguousObjectFileIds->Contains(ObjectPair.Key))
				{
					continue;
				}
				const FString Path = Paths ? Paths->FindRef(ObjectPair.Key) : FString();
				FUnityPrefabObjectAliasData Alias;
				Alias.AssetGuid = ModelGuid;
				Alias.LocalFileId = ObjectPair.Key;
				Alias.CanonicalGuid = ModelGuid;
				Alias.CanonicalFileId = ObjectPair.Key;
				Alias.Kind = ClassifyUnityModelPrefabObject(ObjectPair.Key, Path);
				if (Alias.Kind == EUnityPrefabObjectKind::Unknown)
				{
					continue;
				}
				const FString OwningGameObjectPath =
					GetUnityModelOwningGameObjectPath(Path);
				const int64 OwningGameObjectFileId =
					Alias.Kind == EUnityPrefabObjectKind::GameObject
						? ObjectPair.Key
						: ModelGameObjectsByPath.FindRef(OwningGameObjectPath);
				if (OwningGameObjectFileId != 0)
				{
					Alias.CanonicalGameObject.Guid = ModelGuid;
					Alias.CanonicalGameObject.FileId = OwningGameObjectFileId;
				}
				if (Alias.Kind == EUnityPrefabObjectKind::GameObject)
				{
					const FString ParentGameObjectPath =
						GetUnityModelParentGameObjectPath(OwningGameObjectPath);
					const int64 ParentGameObjectFileId =
						ModelGameObjectsByPath.FindRef(ParentGameObjectPath);
					if (ParentGameObjectFileId != 0)
					{
						Alias.CanonicalParentGameObject.Guid = ModelGuid;
						Alias.CanonicalParentGameObject.FileId = ParentGameObjectFileId;
						Alias.bCanonicalParentResolved = true;
					}
					else if (OwningGameObjectPath.Equals(
						TEXT("//RootNode/root"),
						ESearchCase::CaseSensitive))
					{
						Alias.bCanonicalParentResolved = true;
					}
				}
				Alias.Name = ObjectPair.Value;
				Alias.Path = Path;
				if (Alias.Kind == EUnityPrefabObjectKind::Renderer)
				{
					if (MaterialArrayBaselineSizes)
					{
						if (const int32* BaselineSize =
							MaterialArrayBaselineSizes->Find(ObjectPair.Key))
						{
							Alias.bHasKnownMaterialArrayBaselineSize = true;
							Alias.KnownMaterialArrayBaselineSize = *BaselineSize;
						}
					}
					if (BlendShapeArrayBaselineSizes)
					{
						if (const int32* BaselineSize =
							BlendShapeArrayBaselineSizes->Find(ObjectPair.Key))
						{
							Alias.bHasKnownBlendShapeArrayBaselineSize = true;
							Alias.KnownBlendShapeArrayBaselineSize = *BaselineSize;
						}
					}
				}
				if (Alias.Kind == EUnityPrefabObjectKind::Transform && SourceTransforms)
				{
					if (const FUnityModelSourceTransformData* SourceTransform =
						SourceTransforms->Find(ObjectPair.Key))
					{
						Alias.ImportedJointUid = SourceTransform->ImportedJointUid;
						if (bBakeAxisConversion)
						{
							Alias.bHasSourceLocalTransform =
								SourceTransform->bHasBakedLocalTransform;
							Alias.SourceLocalPosition = SourceTransform->BakedLocalPosition;
							Alias.SourceLocalRotation = SourceTransform->BakedLocalRotation;
							Alias.SourceLocalScale = SourceTransform->BakedLocalScale;
							Alias.SourceToUnrealLocalMapping =
								SourceTransform->BakedToUnrealLocalMapping;
						}
						else
						{
							Alias.bHasSourceLocalTransform =
								SourceTransform->bHasUnbakedLocalTransform;
							Alias.SourceLocalPosition = SourceTransform->UnbakedLocalPosition;
							Alias.SourceLocalRotation = SourceTransform->UnbakedLocalRotation;
							Alias.SourceLocalScale = SourceTransform->UnbakedLocalScale;
							Alias.SourceToUnrealLocalMapping =
								SourceTransform->UnbakedToUnrealLocalMapping;
						}
						if (Alias.bHasSourceLocalTransform)
						{
							if (bHasValidSourcePositionScale)
							{
								Alias.SourceLocalPosition *= SourcePositionToUnityScale;
							}
							else
							{
								Alias.bHasSourceLocalTransform = false;
							}
						}
					}
				}
				bHasAnimator |= Alias.Kind == EUnityPrefabObjectKind::Animator;
				AddUnityPrefabTargetKey(Alias.TargetKeys, ModelGuid, ObjectPair.Key);
				AddAlias(MoveTemp(Alias));
			}

			const bool bModelCreatesAnimator = ImportSettings &&
				ImportSettings->bHasAnimationType &&
				(ImportSettings->AnimationType == 2 ||
				 ImportSettings->AnimationType == 3) &&
				!(ImportSettings->AnimationType == 2 && ImportSettings->bHasAvatarSetup && ImportSettings->AvatarSetup == 0);
			if (!bHasAnimator && bModelCreatesAnimator)
			{
				FUnityPrefabObjectAliasData Animator;
				Animator.AssetGuid = ModelGuid;
				Animator.LocalFileId = UnityImportedModelAnimatorComponentFileId;
				Animator.CanonicalGuid = ModelGuid;
				Animator.CanonicalFileId = UnityImportedModelAnimatorComponentFileId;
				Animator.Kind = EUnityPrefabObjectKind::Animator;
				// ModelImporter creates this component on the model's root GameObject.
				// Retain that exact owner so inherited Animator/Descriptor references can
				// resolve through placement aliases without a prefab-wide model guess.
				int64 RootGameObject = 0; FString RootPath; bool bUniqueRoot = true;
				for (const auto& Object : ModelGameObjectsByPath)
				{
					if (ModelGameObjectsByPath.Contains(GetUnityModelParentGameObjectPath(Object.Key))) { continue; }
					if (RootGameObject) { bUniqueRoot = false; break; }
					RootGameObject = Object.Value; RootPath = Object.Key;
				}
				if (bUniqueRoot && RootGameObject)
				{
					Animator.CanonicalGameObject.Guid = ModelGuid; Animator.CanonicalGameObject.FileId = RootGameObject;
					Animator.Path = RootPath + TEXT("/Animator");
					if (ImportSettings->bHasFileIdsGeneration && ImportSettings->FileIdsGeneration == 2)
					{
						const int64 ModernId = MakeUnityModelImporterLocalFileId(TEXT("Animator"), Animator.Path);
						bool bLegacyReference = false, bModernReference = false;
						for (const auto& Evidence : ModelLeafEvidenceByTargetKey)
						{
							if (Evidence.Value.CanonicalGuid != ModelGuid || Evidence.Value.Kind != EUnityPrefabObjectKind::Animator || Evidence.Value.bAmbiguous) { continue; }
							bLegacyReference |= Evidence.Value.CanonicalFileId == UnityImportedModelAnimatorComponentFileId;
							bModernReference |= Evidence.Value.CanonicalFileId == ModernId;
						}
						// Older imported assets may retain a serialized legacy component ID.
						// Preserve that explicit reference; new model imports use the exact
						// type-qualified root/Animator identity, as other model objects do.
						if (!bLegacyReference || bModernReference) { Animator.LocalFileId = Animator.CanonicalFileId = ModernId; }
					}
				}
				AddUnityPrefabTargetKey(
					Animator.TargetKeys,
					ModelGuid,
					Animator.CanonicalFileId);
				AddAlias(MoveTemp(Animator));
			}
		}
		for (const TPair<FString, FUnityPrefabObjectAliasData>& EvidencePair :
			 ModelLeafEvidenceByTargetKey)
		{
			if (!EvidencePair.Value.bAmbiguous)
			{
				AddAlias(EvidencePair.Value);
			}
		}
	}

	void SeedLocalAliases()
	{
		// Locally-authored YAML objects are roots in their own asset namespace.
		// Stripped objects are added only when their direct source placement is
		// expanded, otherwise a stale stripped row could masquerade as a real object.
		for (const FUnityPrefabObjectAliasData& Serialized : Context.PrefabSerializedObjects)
		{
			if (Serialized.CorrespondingSourceObject.FileId == 0)
			{
				AddAlias(Serialized);
			}
		}
	}

	bool BuildAsset(const FString& InAssetGuid)
	{
		const FString AssetGuid = InAssetGuid.ToLower();
		const uint8 State = AssetVisitState.FindRef(AssetGuid);
		if (State == 2)
		{
			return true;
		}
		if (State == 1)
		{
			if (!CyclicAssets.Contains(AssetGuid))
			{
				CyclicAssets.Add(AssetGuid);
				++DependencyCycleCount;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("UnityPrefabDependencyCycle"),
					FString::Printf(
						TEXT("Skipped cyclic Prefab dependency rooted at asset %s."),
						*AssetGuid),
					AssetGuid,
					FString());
			}
			return false;
		}

		AssetVisitState.Add(AssetGuid, 1);
		const TArray<int32>* OwnedVariantIndices = VariantIndicesByAsset.Find(AssetGuid);
		if (!OwnedVariantIndices)
		{
			AssetVisitState.Add(AssetGuid, 2);
			return true;
		}
		for (const int32 VariantIndex : *OwnedVariantIndices)
		{
			const FUnityPrefabVariantData& Variant = Context.PrefabVariants[VariantIndex];
			if (!Variant.Source || Variant.SourcePrefabGuid.IsEmpty() ||
				Variant.PrefabInstanceFileId == 0)
			{
				continue;
			}

			const FString SourceGuid = Variant.SourcePrefabGuid.ToLower();
			const bool bSourceIsModel = IsUnityModelSourceGuidForPrefabSynthesis(Context, SourceGuid);
			if (!bSourceIsModel && !BuildAsset(SourceGuid))
			{
				// A cyclic edge is invalid, not the entire containing asset. Local
				// objects and independent placements remain importable.
				continue;
			}
			if (!AliasIndicesByAsset.Contains(SourceGuid))
			{
				++MissingDependencyCount;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("UnityPrefabDependencyUnresolved"),
					FString::Printf(
						TEXT("Skipped PrefabInstance %lld because source asset %s has no resolved object inventory."),
						Variant.PrefabInstanceFileId,
						*SourceGuid),
					Variant.Source ? Variant.Source->UnityGuid : FString(),
					Variant.Source ? Variant.Source->UnityPath : FString());
				continue;
			}

			Context.PrefabVariantExpansionOrder.Add(VariantIndex);
			TArray<FUnityPrefabObjectAliasData> SourceAliases;
			for (const TPair<int64, int32>& Pair : AliasIndicesByAsset.FindChecked(SourceGuid))
			{
				const FUnityPrefabObjectAliasData& Candidate =
					Context.PrefabObjectAliases[Pair.Value];
				if (!Candidate.bAmbiguous)
				{
					SourceAliases.Add(Candidate);
				}
			}

			TMap<FString, EUnityPrefabObjectKind> SourceKindsByTargetKey;
			TMap<FString, int32> SourceAddressUseCounts;
			TMap<FString, int32> UniqueSourceAliasIndexByTargetKey;
			TMap<int64, int64> PlacementLocalIds;
			TArray<int32> PlacementAliasIndices;
			for (int32 SourceAliasIndex = 0;
				 SourceAliasIndex < SourceAliases.Num();
				 ++SourceAliasIndex)
			{
				const FUnityPrefabObjectAliasData& SourceAlias =
					SourceAliases[SourceAliasIndex];
				for (const FString& TargetKey : SourceAlias.TargetKeys)
				{
					if (!TargetKey.IsEmpty())
					{
						const int32 AddressUseCount =
							++SourceAddressUseCounts.FindOrAdd(TargetKey);
						if (AddressUseCount == 1)
						{
							UniqueSourceAliasIndexByTargetKey.Add(
								TargetKey,
								SourceAliasIndex);
						}
						else
						{
							UniqueSourceAliasIndexByTargetKey.Remove(TargetKey);
						}
						if (!SourceKindsByTargetKey.Contains(TargetKey))
						{
							SourceKindsByTargetKey.Add(TargetKey, SourceAlias.Kind);
						}
					}
				}
			}

			auto ResolveOverrideAliasIndex = [
				&SourceGuid,
				&SourceAliases,
				&UniqueSourceAliasIndexByTargetKey](
					const FUnityObjectRefLite& Target,
					EUnityPrefabObjectKind ExpectedKind) -> int32
			{
				if (Target.FileId == 0)
				{
					return INDEX_NONE;
				}
				const FString TargetGuid = Target.Guid.IsEmpty()
					? SourceGuid
					: Target.Guid;
				const int32* SourceAliasIndex =
					UniqueSourceAliasIndexByTargetKey.Find(
						MakeUnityPrefabTargetKey(TargetGuid, Target.FileId));
				if (!SourceAliasIndex ||
					!SourceAliases.IsValidIndex(*SourceAliasIndex) ||
					SourceAliases[*SourceAliasIndex].Kind != ExpectedKind)
				{
					return INDEX_NONE;
				}
				return *SourceAliasIndex;
			};

			TArray<FUnityPrefabAliasOverrideState> OverrideStates;
			OverrideStates.SetNum(SourceAliases.Num());
			for (const FUnityPrefabActiveOverrideData& Override :
				Variant.OrderedActiveOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::GameObject);
				if (OverrideStates.IsValidIndex(SourceAliasIndex))
				{
					FUnityPrefabAliasOverrideState& OverrideState =
						OverrideStates[SourceAliasIndex];
					OverrideState.bHasActiveOverride = true;
					OverrideState.bActive = Override.bActive;
				}
			}
			for (const FUnityPrefabRendererEnabledOverrideData& Override :
				Variant.OrderedRendererEnabledOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
				if (OverrideStates.IsValidIndex(SourceAliasIndex))
				{
					FUnityPrefabAliasOverrideState& OverrideState =
						OverrideStates[SourceAliasIndex];
					OverrideState.bHasRendererEnabledOverride = true;
					OverrideState.bRendererEnabled = Override.bEnabled;
				}
			}
			for (const FUnityPrefabMaterialOverrideData& Override :
				Variant.OrderedMaterialOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
				if (OverrideStates.IsValidIndex(SourceAliasIndex) &&
					Override.MaterialIndex >= 0)
				{
					FUnityPrefabRendererArrayOperation& Operation =
						OverrideStates[SourceAliasIndex]
							.RendererArrayOperations.AddDefaulted_GetRef();
					Operation.Type =
						EUnityPrefabRendererArrayOperationType::SetMaterial;
					Operation.Order = Override.Order;
					Operation.IndexOrSize = Override.MaterialIndex;
					Operation.Material = Override.Material;
				}
			}
			for (const FUnityPrefabRendererArraySizeOverrideData& Override :
				Variant.OrderedRendererArraySizeOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
				if (OverrideStates.IsValidIndex(SourceAliasIndex))
				{
					FUnityPrefabRendererArrayOperation& Operation =
						OverrideStates[SourceAliasIndex]
							.RendererArrayOperations.AddDefaulted_GetRef();
					Operation.Type = Override.ArrayKind ==
							EUnityPrefabRendererArrayKind::Materials
						? EUnityPrefabRendererArrayOperationType::ResizeMaterials
						: EUnityPrefabRendererArrayOperationType::ResizeBlendShapeWeights;
					Operation.Order = Override.Order;
					Operation.IndexOrSize = Override.ArraySize;
				}
			}
			for (const FUnityPrefabBlendShapeOverrideData& Override :
				Variant.OrderedBlendShapeOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::Renderer);
				if (OverrideStates.IsValidIndex(SourceAliasIndex) &&
					Override.BlendShapeIndex >= 0)
				{
					FUnityPrefabRendererArrayOperation& Operation =
						OverrideStates[SourceAliasIndex]
							.RendererArrayOperations.AddDefaulted_GetRef();
					Operation.Type =
						EUnityPrefabRendererArrayOperationType::SetBlendShapeWeight;
					Operation.Order = Override.Order;
					Operation.IndexOrSize = Override.BlendShapeIndex;
					Operation.Weight = Override.Weight;
				}
			}
			for (FUnityPrefabAliasOverrideState& OverrideState : OverrideStates)
			{
				OverrideState.RendererArrayOperations.StableSort([](
					const FUnityPrefabRendererArrayOperation& Left,
					const FUnityPrefabRendererArrayOperation& Right)
				{
					return Left.Order < Right.Order;
				});
			}
			for (const FUnityPrefabAnimatorAvatarOverrideData& Override :
				Variant.OrderedAnimatorAvatarOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::Animator);
				if (OverrideStates.IsValidIndex(SourceAliasIndex))
				{
					FUnityPrefabAliasOverrideState& OverrideState =
						OverrideStates[SourceAliasIndex];
					OverrideState.bHasAnimatorAvatarOverride = true;
					OverrideState.AnimatorAvatarGuid = Override.AvatarGuid;
				}
			}
			for (const auto& Override : Variant.OrderedAnimatorControllerOverrides)
			{
				const int32 Index = ResolveOverrideAliasIndex(Override.Target, EUnityPrefabObjectKind::Animator);
				if (OverrideStates.IsValidIndex(Index))
				{
					OverrideStates[Index].bHasAnimatorControllerOverride = true; OverrideStates[Index].AnimatorController = Override.Controller;
				}
			}
			for (const auto& Override : Variant.OrderedNameOverrides)
			{
				const int32 Index = ResolveOverrideAliasIndex(Override.Key, EUnityPrefabObjectKind::GameObject);
				if (OverrideStates.IsValidIndex(Index)) { OverrideStates[Index].NameOverride = Override.Value; }
			}
			for (const auto& Override : Variant.OrderedAnimatorRootMotionOverrides)
			{
				const int32 Index = ResolveOverrideAliasIndex(Override.Key, EUnityPrefabObjectKind::Animator);
				if (OverrideStates.IsValidIndex(Index)) { OverrideStates[Index].AnimatorRootMotionOverride = Override.Value; }
			}
			for (const auto& Override : Variant.OrderedAnimatorDescriptorOverrides)
			{
				const int32 Index = ResolveOverrideAliasIndex(Override.Target, EUnityPrefabObjectKind::MonoBehaviour);
				if (OverrideStates.IsValidIndex(Index))
				{
					OverrideStates[Index].AnimatorDescriptorOverrides.Add(Override);
				}
			}
			for (const FUnityPrefabTransformComponentOverrideData& Override :
				Variant.OrderedTransformOverrides)
			{
				const int32 SourceAliasIndex = ResolveOverrideAliasIndex(
					Override.Target,
					EUnityPrefabObjectKind::Transform);
				if (!OverrideStates.IsValidIndex(SourceAliasIndex))
				{
					continue;
				}
				FUnityPrefabTransformOverrideData& TransformOverride =
					OverrideStates[SourceAliasIndex].TransformOverride;
				TransformOverride.Target = Override.Target;
				SetUnityTransformOverrideComponent(
					TransformOverride,
					Override.TransformGroup,
					Override.ComponentIndex,
					Override.Value);
			}
			auto DiagnoseOverrideTarget = [this, &Variant, &SourceGuid, &SourceKindsByTargetKey, &SourceAddressUseCounts](
					const FUnityObjectRefLite& Target,
					EUnityPrefabObjectKind ExpectedKind,
					const TCHAR* PropertyLabel)
			{
				const FString TargetGuid = Target.Guid.IsEmpty() ? SourceGuid : Target.Guid;
				const FString TargetKey = MakeUnityPrefabTargetKey(TargetGuid, Target.FileId);
				const EUnityPrefabObjectKind* ActualKind = SourceKindsByTargetKey.Find(TargetKey);
				const int32 MatchCount = SourceAddressUseCounts.FindRef(TargetKey);
				// m_Enabled is also serialized by Light and MonoBehaviour. Their values are
				// composed by the light and secondary motion paths, not the renderer path above.
				if (ActualKind && (*ActualKind == EUnityPrefabObjectKind::Light || *ActualKind == EUnityPrefabObjectKind::MonoBehaviour) &&
					FCString::Strcmp(PropertyLabel, TEXT("m_Enabled")) == 0)
				{
					ExpectedKind = *ActualKind;
				}
				if (MatchCount == 1 && ActualKind && *ActualKind == ExpectedKind)
				{
					return;
				}

				const bool bTypeMismatch = MatchCount == 1 && ActualKind != nullptr;
				if (bTypeMismatch)
				{
					++OverrideTypeMismatchCount;
				}
				else
				{
					++UnresolvedOverrideCount;
				}
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					bTypeMismatch
						? TEXT("UnityPrefabOverrideTargetTypeMismatch")
						: TEXT("UnityPrefabOverrideTargetUnresolved"),
					FString::Printf(
						TEXT("Skipped Prefab override %s targeting %s:%lld because the source address was %s."),
						PropertyLabel,
						*TargetGuid,
						Target.FileId,
						bTypeMismatch
							? TEXT("a different serialized type")
							: (MatchCount > 1 ? TEXT("ambiguous") : TEXT("not resolved"))),
					Variant.Source ? Variant.Source->UnityGuid : FString(),
					Variant.Source ? Variant.Source->UnityPath : FString());
			};

			for (const FUnityPrefabActiveOverrideData& Override : Variant.OrderedActiveOverrides)
			{
				DiagnoseOverrideTarget(
					Override.Target,
					EUnityPrefabObjectKind::GameObject,
					TEXT("m_IsActive"));
			}
			for (const FUnityPrefabRendererEnabledOverrideData& Override :
				Variant.OrderedRendererEnabledOverrides)
			{
				DiagnoseOverrideTarget(
					Override.Target,
					EUnityPrefabObjectKind::Renderer,
					TEXT("m_Enabled"));
			}
			for (const FUnityPrefabMaterialOverrideData& Override : Variant.OrderedMaterialOverrides)
			{
				DiagnoseOverrideTarget(
					Override.Target,
					EUnityPrefabObjectKind::Renderer,
					TEXT("m_Materials"));
			}
			for (const FUnityPrefabBlendShapeOverrideData& Override : Variant.OrderedBlendShapeOverrides)
			{
				DiagnoseOverrideTarget(
					Override.Target,
					EUnityPrefabObjectKind::Renderer,
					TEXT("m_BlendShapeWeights"));
			}
			for (const FUnityPrefabRendererArraySizeOverrideData& Override :
				Variant.OrderedRendererArraySizeOverrides)
			{
				DiagnoseOverrideTarget(
					Override.Target,
					EUnityPrefabObjectKind::Renderer,
					Override.ArrayKind == EUnityPrefabRendererArrayKind::Materials
						? TEXT("m_Materials.Array.size")
						: TEXT("m_BlendShapeWeights.Array.size"));
			}
			for (const FUnityPrefabAnimatorAvatarOverrideData& Override :
				Variant.OrderedAnimatorAvatarOverrides)
			{
				DiagnoseOverrideTarget(
					Override.Target,
					EUnityPrefabObjectKind::Animator,
					TEXT("m_Avatar"));
			}
			for (const auto& Override : Variant.OrderedAnimatorControllerOverrides)
			{
				DiagnoseOverrideTarget(Override.Target, EUnityPrefabObjectKind::Animator, TEXT("m_Controller"));
			}
			for (const auto& Override : Variant.OrderedAnimatorRootMotionOverrides)
			{
				DiagnoseOverrideTarget(Override.Key, EUnityPrefabObjectKind::Animator, TEXT("m_ApplyRootMotion"));
			}
			for (const TPair<FString, FUnityPrefabTransformOverrideData>& Pair :
				Variant.TransformOverridesByTargetKey)
			{
				DiagnoseOverrideTarget(
					Pair.Value.Target,
					EUnityPrefabObjectKind::Transform,
					TEXT("Transform"));
			}
			for (const TPair<int64, FUnityPrefabTransformOverrideData>& Pair :
				Variant.TransformOverridesByTarget)
			{
				DiagnoseOverrideTarget(
					Pair.Value.Target,
					EUnityPrefabObjectKind::Transform,
					TEXT("Transform"));
			}

			for (int32 SourceAliasIndex = 0;
				 SourceAliasIndex < SourceAliases.Num();
				 ++SourceAliasIndex)
			{
				const FUnityPrefabObjectAliasData& SourceAlias =
					SourceAliases[SourceAliasIndex];
				FUnityPrefabObjectAliasData Alias = SourceAlias;
				Alias.AssetGuid = AssetGuid;
				Alias.PrefabInstanceFileId = Variant.PrefabInstanceFileId;
				Alias.PrefabInstanceIdentity = AppendUnityPrefabInstanceIdentity(
					SourceAlias.PrefabInstanceIdentity,
					AssetGuid,
					Variant.PrefabInstanceFileId);
				Alias.PlacementParentTransformFileId = 0;
				if (Alias.Kind == EUnityPrefabObjectKind::GameObject &&
					SourceAlias.bCanonicalParentResolved &&
					SourceAlias.CanonicalParentGameObject.IsValid())
				{
					Alias.CanonicalParentPrefabInstanceIdentity =
						AppendUnityPrefabInstanceIdentity(
							SourceAlias.CanonicalParentPrefabInstanceIdentity,
							AssetGuid,
							Variant.PrefabInstanceFileId);
				}
				else if (Alias.Kind == EUnityPrefabObjectKind::GameObject &&
					SourceAlias.bCanonicalParentResolved)
				{
					// Only a proven source root may cross the Prefab boundary. An
					// unresolved source parent is not equivalent to a hierarchy root.
					Alias.CanonicalParentGameObject = FUnityObjectRefLite();
					Alias.CanonicalParentPrefabInstanceIdentity.Reset();
					if (Variant.TransformParent.FileId != 0)
					{
						// Resolve this local Transform after every sibling placement is
						// built; Unity does not require parent instances to precede it.
						Alias.PlacementParentTransformFileId =
							Variant.TransformParent.FileId;
						Alias.bCanonicalParentResolved = false;
					}
				}
				else if (Alias.Kind == EUnityPrefabObjectKind::GameObject)
				{
					Alias.CanonicalParentGameObject = FUnityObjectRefLite();
					Alias.CanonicalParentPrefabInstanceIdentity.Reset();
					Alias.bCanonicalParentResolved = false;
				}
				Alias.CorrespondingSourceObject.Guid = SourceGuid;
				Alias.CorrespondingSourceObject.FileId = SourceAlias.LocalFileId;
				Alias.bExplicitSerializedMapping = false;

				TArray<const FUnityPrefabObjectAliasData*> ExplicitMatches;
				bool bHasWrongKindExplicitMatch = false;
				TArray<int32> ExplicitCandidateIndices;
				auto CollectExplicitCandidates = [this, &ExplicitCandidateIndices, &AssetGuid, &Variant](const FString& SourceTargetKey)
				{
					TArray<int32> AddressCandidates;
					SerializedIndicesBySource.MultiFind(
						MakeUnityPrefabSerializedSourceLookupKey(
							AssetGuid,
							Variant.PrefabInstanceFileId,
							SourceTargetKey),
						AddressCandidates);
					for (const int32 CandidateIndex : AddressCandidates)
					{
						ExplicitCandidateIndices.AddUnique(CandidateIndex);
					}
				};
				const FString DirectSourceTargetKey =
					MakeUnityPrefabTargetKey(
						SourceGuid,
						SourceAlias.LocalFileId);
				CollectExplicitCandidates(DirectSourceTargetKey);
				if (ExplicitCandidateIndices.IsEmpty())
				{
					// An immediate source address is placement-specific and therefore
					// authoritative. Only when Unity did not serialize it may inherited
					// canonical addresses participate; shared canonical objects across
					// multiple placements then remain intentionally ambiguous.
					for (const FString& SourceTargetKey : SourceAlias.TargetKeys)
					{
						if (SourceTargetKey != DirectSourceTargetKey)
						{
							CollectExplicitCandidates(SourceTargetKey);
						}
					}
				}
				for (const int32 SerializedIndex : ExplicitCandidateIndices)
				{
					const FUnityPrefabObjectAliasData& Serialized =
						Context.PrefabSerializedObjects[SerializedIndex];
					if (Serialized.Kind != SourceAlias.Kind)
					{
						bHasWrongKindExplicitMatch = true;
						continue;
					}
					ExplicitMatches.Add(&Serialized);
				}

				const int64 ComposedFileId = MakeUnityPrefabComposedFileId(
					SourceAlias.LocalFileId,
					Variant.PrefabInstanceFileId);
				if (ExplicitMatches.Num() == 1 && !bHasWrongKindExplicitMatch)
				{
					const FUnityPrefabObjectAliasData& Explicit = *ExplicitMatches[0];
					Alias.LocalFileId = Explicit.LocalFileId;
					Alias.bExplicitSerializedMapping = true;
					for (const auto& Field : Explicit.LightProperties) { Alias.LightProperties.Add(Field.Key, Field.Value); }
					if (Explicit.bHasMeshReference) { Alias.bHasMeshReference = true; Alias.MeshReference = Explicit.MeshReference; }
					if (Explicit.bHasBoneReferences) { Alias.bHasBoneReferences = true; Alias.BoneReferences = Explicit.BoneReferences; }
					if (Explicit.bHasRootBoneReference) { Alias.bHasRootBoneReference = true; Alias.RootBoneReference = Explicit.RootBoneReference; }
					if (Explicit.bHasActiveOverride)
					{
						Alias.bActive = Explicit.bActive;
						Alias.bHasActiveOverride = true;
					}
					if (Explicit.bHasRendererEnabledOverride)
					{
						Alias.bRendererEnabled = Explicit.bRendererEnabled;
						Alias.bHasRendererEnabledOverride = true;
					}
					if (Explicit.bHasKnownMaterialArrayBaselineSize)
					{
						// m_Materials on a serialized Renderer is a complete array,
						// not merely evidence about the source-model baseline. Turn
						// it into persistent effective state before replacing its
						// elements so an outer Prefab inherits the exact length and a
						// shorter array removes stale inner values.
						ResizeUnityPrefabAliasMaterialArray(
							Alias,
							Explicit.KnownMaterialArrayBaselineSize);
						Alias.bHasKnownMaterialArrayBaselineSize = true;
						Alias.KnownMaterialArrayBaselineSize =
							Explicit.KnownMaterialArrayBaselineSize;
					}
					if (Explicit.bHasKnownBlendShapeArrayBaselineSize)
					{
						// As above, a serialized m_BlendShapeWeights field replaces
						// the complete inherited array. Preserve that replacement
						// across any number of outer Prefab levels.
						ResizeUnityPrefabAliasBlendShapeArray(
							Alias,
							Explicit.KnownBlendShapeArrayBaselineSize);
						Alias.bHasKnownBlendShapeArrayBaselineSize = true;
						Alias.KnownBlendShapeArrayBaselineSize =
							Explicit.KnownBlendShapeArrayBaselineSize;
					}
					for (const TPair<int32, FUnityObjectRefLite>& Pair :
						 Explicit.MaterialOverrides)
					{
						Alias.MaterialCopiedSourceIndices.Remove(Pair.Key);
						Alias.MaterialOverrides.Add(Pair.Key, Pair.Value);
					}
					for (const TPair<int32, float>& Pair :
						 Explicit.BlendShapeOverrides)
					{
						Alias.BlendShapeOverrides.Add(Pair.Key, Pair.Value);
					}
					if (Explicit.TransformOverride.HasAnyOverride())
					{
						// A complete serialized Transform value is object state, not
						// evidence of a Prefab property modification. It replaces the
						// inherited value and therefore clears modification provenance
						// only for the components that it actually serializes.
						Alias.PrefabModifiedLocalPositionMask &=
							~Explicit.TransformOverride.LocalPositionMask;
						Alias.PrefabModifiedLocalRotationMask &=
							~Explicit.TransformOverride.LocalRotationMask;
						Alias.PrefabModifiedLocalScaleMask &=
							~Explicit.TransformOverride.LocalScaleMask;
						MergeUnityPrefabTransformOverrideState(
							Explicit.TransformOverride,
							Alias.TransformOverride);
					}
					if (Explicit.bHasAnimatorAvatarOverride)
					{
						Alias.AnimatorAvatarGuid = Explicit.AnimatorAvatarGuid;
						Alias.bHasAnimatorAvatarOverride = true;
					}
					if (Explicit.bHasAnimatorControllerOverride)
					{
						Alias.AnimatorController = Explicit.AnimatorController; Alias.bHasAnimatorControllerOverride = true;
					}
					if (Explicit.bHasAnimatorRootMotionOverride)
					{
						Alias.bAnimatorApplyRootMotion = Explicit.bAnimatorApplyRootMotion; Alias.bHasAnimatorRootMotionOverride = true;
					}
					if (Explicit.AnimatorDescriptor.bPresent) { Alias.AnimatorDescriptor = Explicit.AnimatorDescriptor; }
					if (Explicit.SecondaryMotion.bPresent) { Alias.SecondaryMotion = Explicit.SecondaryMotion; }
					if (Alias.LocalFileId != ComposedFileId)
					{
						++ExplicitMismatchCount;
						AddDiagnostic(
							Context,
							ElilToonUnityPackageDiagnosticSeverity::Warning,
							TEXT("UnityPrefabExplicitAliasMismatch"),
							FString::Printf(
								TEXT("Serialized stripped object fileID %lld disagrees with composed fileID %lld for source %s:%lld; the serialized mapping was used."),
								Alias.LocalFileId,
								ComposedFileId,
								*SourceGuid,
								SourceAlias.LocalFileId),
							Variant.Source ? Variant.Source->UnityGuid : FString(),
							Variant.Source ? Variant.Source->UnityPath : FString());
					}
				}
				else if (ExplicitMatches.Num() > 1 || bHasWrongKindExplicitMatch)
				{
					++CollisionCount;
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("UnityPrefabExplicitAliasAmbiguous"),
						FString::Printf(
							TEXT("Skipped ambiguous stripped-object mapping for source %s:%lld in PrefabInstance %lld; candidates=%d, type mismatch=%s."),
							*SourceGuid,
							SourceAlias.LocalFileId,
							Variant.PrefabInstanceFileId,
							ExplicitMatches.Num(),
							bHasWrongKindExplicitMatch ? TEXT("true") : TEXT("false")),
						Variant.Source ? Variant.Source->UnityGuid : FString(),
						Variant.Source ? Variant.Source->UnityPath : FString());
					Alias.bAmbiguous = true;
					continue;
				}
				else
				{
					Alias.LocalFileId = ComposedFileId;
				}

				if (Alias.LocalFileId == 0)
				{
					++InvalidComposedIdCount;
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("UnityPrefabComposedFileIdInvalid"),
						FString::Printf(
							TEXT("Skipped source object %s:%lld because PrefabInstance %lld composed to fileID 0."),
							*SourceGuid,
							SourceAlias.LocalFileId,
							Variant.PrefabInstanceFileId),
						Variant.Source ? Variant.Source->UnityGuid : FString(),
						Variant.Source ? Variant.Source->UnityPath : FString());
					continue;
				}
				AddUnityPrefabTargetKey(
					Alias.TargetKeys,
					SourceGuid,
					SourceAlias.LocalFileId);
				AddUnityPrefabTargetKey(Alias.TargetKeys, AssetGuid, Alias.LocalFileId);
				ApplyUnityPrefabAliasOverrideState(
					OverrideStates[SourceAliasIndex],
					Alias);
				ApplyUnityPrefabStructuralOverrides(Variant, SourceAliases, SourceAliasIndex, Alias);
				PlacementLocalIds.Add(SourceAlias.LocalFileId, Alias.LocalFileId);
				const int64 LocalId = Alias.LocalFileId;
				AddAlias(MoveTemp(Alias));
				if (const auto* Indices = AliasIndicesByAsset.Find(AssetGuid))
				{
					if (const int32* Index = Indices->Find(LocalId)) { PlacementAliasIndices.AddUnique(*Index); }
				}
			}
			for (int32 Index : PlacementAliasIndices)
			{
				RemapUnityHierarchyReferences(Context.PrefabObjectAliases[Index], SourceGuid, AssetGuid, PlacementLocalIds);
			}
		}

		// Resolve cross-Prefab root parents by the exact Transform address in the
		// current asset. Parent and child may deliberately have different instance
		// identities (for example inner>outer versus outer), so the identity is
		// stored explicitly instead of inferred during the final hierarchy walk.
		if (TMap<int64, int32>* AssetAliasIndices =
			AliasIndicesByAsset.Find(AssetGuid))
		{
			for (const TPair<int64, int32>& Pair : *AssetAliasIndices)
			{
				FUnityPrefabObjectAliasData& Alias =
					Context.PrefabObjectAliases[Pair.Value];
				if (Alias.Kind != EUnityPrefabObjectKind::GameObject ||
					Alias.PlacementParentTransformFileId == 0)
				{
					continue;
				}

				const int32* ParentTransformIndex = AssetAliasIndices->Find(
					Alias.PlacementParentTransformFileId);
				const FUnityPrefabObjectAliasData* ParentTransform =
					ParentTransformIndex
						? &Context.PrefabObjectAliases[*ParentTransformIndex]
						: nullptr;
				if (!ParentTransform || ParentTransform->bAmbiguous ||
					ParentTransform->Kind != EUnityPrefabObjectKind::Transform ||
					!ParentTransform->CanonicalGameObject.IsValid())
				{
					++UnresolvedParentCount;
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("UnityPrefabParentTransformUnresolved"),
						FString::Printf(
							TEXT("Skipped active-hierarchy parent for GameObject %s:%lld because Transform %lld was not uniquely resolved."),
							*AssetGuid,
							Alias.LocalFileId,
							Alias.PlacementParentTransformFileId),
						AssetGuid,
						FString());
					Alias.PlacementParentTransformFileId = 0;
					Alias.bCanonicalParentResolved = false;
					continue;
				}

				Alias.CanonicalParentGameObject =
					ParentTransform->CanonicalGameObject;
				Alias.CanonicalParentPrefabInstanceIdentity =
					ParentTransform->PrefabInstanceIdentity;
				Alias.PlacementParentTransformFileId = 0;
				Alias.bCanonicalParentResolved = true;
			}
		}

		AssetVisitState.Add(AssetGuid, 2);
		return true;
	}

	void ComposeAssets()
	{
		for (const FUnityPackageFileEntry& Entry : Context.Entries)
		{
			if (Entry.Extension.Equals(TEXT("prefab"), ESearchCase::IgnoreCase) || Entry.Extension.Equals(TEXT("unity"), ESearchCase::IgnoreCase))
			{
				BuildAsset(Entry.UnityGuid);
			}
		}
	}

	void Finalize()
	{
		Context.PrefabObjectAliases.Sort(
			[](const FUnityPrefabObjectAliasData& Left, const FUnityPrefabObjectAliasData& Right)
			{
				if (Left.AssetGuid != Right.AssetGuid)
				{
					return Left.AssetGuid < Right.AssetGuid;
				}
				if (Left.PrefabInstanceIdentity != Right.PrefabInstanceIdentity)
				{
					return Left.PrefabInstanceIdentity < Right.PrefabInstanceIdentity;
				}
				return Left.LocalFileId < Right.LocalFileId;
			});

		const int32 IssueCount = CollisionCount + ExplicitMismatchCount +
			InvalidComposedIdCount + DependencyCycleCount + MissingDependencyCount +
			UnresolvedOverrideCount + OverrideTypeMismatchCount + UnresolvedParentCount +
			ModelLeafEvidenceConflictCount;
		AddDiagnostic(
			Context,
			IssueCount > 0
				? ElilToonUnityPackageDiagnosticSeverity::Warning
				: ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityPrefabObjectAliasSummary"),
			FString::Printf(
				TEXT("Resolved %d Prefab object aliases; collisions=%d, explicit mismatches=%d, model leaf evidence conflicts=%d, invalid composed IDs=%d, dependency cycles=%d, missing dependencies=%d, unresolved overrides=%d, type mismatches=%d, unresolved parents=%d."),
				Context.PrefabObjectAliases.Num(),
				CollisionCount,
				ExplicitMismatchCount,
				ModelLeafEvidenceConflictCount,
				InvalidComposedIdCount,
				DependencyCycleCount,
				MissingDependencyCount,
				UnresolvedOverrideCount,
				OverrideTypeMismatchCount,
				UnresolvedParentCount),
			FString(),
			FString());
	}

};
}

void BuildUnityPrefabObjectAliasGraph(FlilToonUnityPackageImportContext& Context)
{
	FUnityPrefabAliasGraphBuilder(Context).Build();
	FinalizeUnityHierarchyState(Context);
	// Model identity paths intentionally retain FBX's synthetic root. Animation
	// bindings instead address the effective named hierarchy in each placement.
	auto Key = [](const FString& Asset, const FString& Guid, int64 Id, const FString& Instance)
	{
		return Asset + TEXT("|") + Guid + TEXT(":") + LexToString(Id) + TEXT("|") + Instance;
	};
	TMap<FString, int32> GameObjects; TSet<FString> Ambiguous;
	auto& Aliases = Context.PrefabObjectAliases;
	for (int32 I = 0; I < Aliases.Num(); ++I)
	{
		auto& Alias = Aliases[I]; Alias.HierarchyPath.Reset(); Alias.bHasHierarchyPath = false;
		if (Alias.Kind != EUnityPrefabObjectKind::GameObject) { continue; }
		const FString Identity = Key(Alias.AssetGuid, Alias.CanonicalGuid, Alias.CanonicalFileId, Alias.PrefabInstanceIdentity);
		if (Alias.bAmbiguous) { Ambiguous.Add(Identity); }
		if (const int32* Existing = GameObjects.Find(Identity))
		{
			const auto& Other = Aliases[*Existing];
			if (!Other.Name.Equals(Alias.Name, ESearchCase::CaseSensitive) || !AreSameUnityPrefabObjectRefs(Other.CanonicalParentGameObject, Alias.CanonicalParentGameObject) ||
				Other.CanonicalParentPrefabInstanceIdentity != Alias.CanonicalParentPrefabInstanceIdentity) { Ambiguous.Add(Identity); }
		}
		else { GameObjects.Add(Identity, I); }
	}
	TArray<uint8> Status; Status.SetNumZeroed(Aliases.Num());
	TFunction<bool(int32)> Resolve = [&](int32 Index)
	{
		auto& Alias = Aliases[Index];
		if (Status[Index] != 0) { return Status[Index] == 2; }
		Status[Index] = 1;
		if (Alias.bAmbiguous) { return false; }
		const bool bGameObject = Alias.Kind == EUnityPrefabObjectKind::GameObject;
		const auto& Object = bGameObject ? Alias.CanonicalParentGameObject : Alias.CanonicalGameObject;
		const FString& Placement = bGameObject ? Alias.CanonicalParentPrefabInstanceIdentity : Alias.PrefabInstanceIdentity;
		if (bGameObject && !Alias.bCanonicalParentResolved) { return false; }
		if (Object.IsValid())
		{
			const FString Identity = Key(Alias.AssetGuid, Object.Guid, Object.FileId, Placement);
			const int32* Parent = GameObjects.Find(Identity);
			if (!Parent || Ambiguous.Contains(Identity) || !Resolve(*Parent)) { return false; }
			Alias.HierarchyPath = Aliases[*Parent].HierarchyPath;
			if (bGameObject) { Alias.HierarchyPath += TEXT("/") + Alias.Name; }
		}
		else if (bGameObject) { Alias.HierarchyPath = Alias.Name; }
		else { return false; }
		Alias.bHasHierarchyPath = true; Status[Index] = 2; return true;
	};
	for (int32 I = 0; I < Aliases.Num(); ++I) { Resolve(I); }
}
