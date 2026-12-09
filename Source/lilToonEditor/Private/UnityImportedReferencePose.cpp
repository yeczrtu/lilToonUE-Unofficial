#include "UnityImportedReferencePose.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPrefabParser.h"

#include "Engine/SkeletalMesh.h"
#include "Misc/Paths.h"
#include "ReferenceSkeleton.h"

namespace
{
enum class EBuildUnityImportedReferencePoseResult : uint8
{
	InvalidTransform,
	InvalidMapping,
	InvalidPositionUnits,
	NoChange,
	Success
};

template <typename ValueType>
const ValueType* FindReferencePoseGuidValue(
	const TMap<FString, ValueType>& Values,
	const FString& Guid)
{
	if (const ValueType* Exact = Values.Find(Guid))
	{
		return Exact;
	}
	for (const TPair<FString, ValueType>& Pair : Values)
	{
		if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

bool IsFiniteUnityQuaternion(const FVector4& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) &&
		FMath::IsFinite(Value.Z) && FMath::IsFinite(Value.W) &&
		Value.SizeSquared() > UE_SMALL_NUMBER;
}

bool IsValidLocalTransformMapping(
	const FUnityToUnrealLocalTransformMapping& Mapping)
{
	if (!Mapping.bValid ||
		Mapping.PositionFromUnityX.ContainsNaN() ||
		Mapping.PositionFromUnityY.ContainsNaN() ||
		Mapping.PositionFromUnityZ.ContainsNaN() ||
		Mapping.RotationBasis.ContainsNaN() ||
		Mapping.RotationBasis.SizeSquared() <= UE_SMALL_NUMBER ||
		!Mapping.RotationBasis.IsNormalized())
	{
		return false;
	}

	const FVector Columns[] = {
		Mapping.PositionFromUnityX,
		Mapping.PositionFromUnityY,
		Mapping.PositionFromUnityZ,
	};
	bool UsedRows[3] = {};
	for (int32 ColumnIndex = 0; ColumnIndex < 3; ++ColumnIndex)
	{
		int32 SelectedRow = INDEX_NONE;
		for (int32 RowIndex = 0; RowIndex < 3; ++RowIndex)
		{
			const double Value = Columns[ColumnIndex][RowIndex];
			if (FMath::Abs(Value) > 0.5)
			{
				if (SelectedRow != INDEX_NONE ||
					!FMath::IsNearlyEqual(FMath::Abs(Value), 1.0, 1.0e-9))
				{
					return false;
				}
				SelectedRow = RowIndex;
			}
			else if (!FMath::IsNearlyZero(Value, 1.0e-9))
			{
				return false;
			}
		}
		if (SelectedRow == INDEX_NONE || UsedRows[SelectedRow])
		{
			return false;
		}
		UsedRows[SelectedRow] = true;
	}

	const FIntVector& Scale = Mapping.ScaleComponentFromUnity;
	return Scale.X >= 0 && Scale.X < 3 &&
		Scale.Y >= 0 && Scale.Y < 3 &&
		Scale.Z >= 0 && Scale.Z < 3 &&
		Scale.X != Scale.Y && Scale.X != Scale.Z && Scale.Y != Scale.Z;
}

FVector ConvertPositionDelta(
	const FVector& UnityDelta,
	const FUnityToUnrealLocalTransformMapping& Mapping,
	double UnitsToCentimeters)
{
	return (
		Mapping.PositionFromUnityX * UnityDelta.X +
		Mapping.PositionFromUnityY * UnityDelta.Y +
		Mapping.PositionFromUnityZ * UnityDelta.Z) * UnitsToCentimeters;
}

FVector ConvertScale(
	const FVector& UnityScale,
	const FUnityToUnrealLocalTransformMapping& Mapping)
{
	return FVector(
		UnityScale[Mapping.ScaleComponentFromUnity.X],
		UnityScale[Mapping.ScaleComponentFromUnity.Y],
		UnityScale[Mapping.ScaleComponentFromUnity.Z]);
}

FQuat ConvertRotation(
	const FQuat& UnityRotation,
	const FUnityToUnrealLocalTransformMapping& Mapping)
{
	const FQuat RotationBasis = Mapping.RotationBasis.GetNormalized();
	return (
		RotationBasis * UnityRotation.GetNormalized() *
		RotationBasis.Inverse()).GetNormalized();
}

FTransform ConvertUnityLocalTransform(
	const FVector& UnityPosition,
	const FQuat& UnityRotation,
	const FVector& UnityScale,
	const FUnityToUnrealLocalTransformMapping& Mapping,
	double UnitsToCentimeters)
{
	return FTransform(
		ConvertRotation(UnityRotation, Mapping),
		ConvertPositionDelta(UnityPosition, Mapping, UnitsToCentimeters),
		ConvertScale(UnityScale, Mapping));
}

bool AreEquivalentLocalPoses(
	const FTransform& Left,
	const FTransform& Right)
{
	return !Left.ContainsNaN() &&
		!Right.ContainsNaN() &&
		Left.GetTranslation().Equals(
			Right.GetTranslation(),
			1.0e-3) &&
		Left.GetScale3D().Equals(
			Right.GetScale3D(),
			1.0e-5) &&
		FQuat::ErrorAutoNormalize(
			Left.GetRotation(),
			Right.GetRotation()) <= 1.0e-5;
}

bool HasValidTransformOverrideMasks(
	const FUnityPrefabTransformOverrideData& Override)
{
	return (Override.LocalPositionMask & ~0x07) == 0 &&
		(Override.LocalRotationMask & ~0x0f) == 0 &&
		(Override.LocalScaleMask & ~0x07) == 0;
}

bool HasValidPrefabTransformModificationMasks(
	const FUnityPrefabObjectAliasData& Alias)
{
	return (Alias.PrefabModifiedLocalPositionMask & ~0x07) == 0 &&
		(Alias.PrefabModifiedLocalRotationMask & ~0x0f) == 0 &&
		(Alias.PrefabModifiedLocalScaleMask & ~0x07) == 0 &&
		(Alias.PrefabModifiedLocalPositionMask &
		 ~Alias.TransformOverride.LocalPositionMask) == 0 &&
		(Alias.PrefabModifiedLocalRotationMask &
		 ~Alias.TransformOverride.LocalRotationMask) == 0 &&
		(Alias.PrefabModifiedLocalScaleMask &
		 ~Alias.TransformOverride.LocalScaleMask) == 0;
}

bool BuildEffectiveUnityLocalTransform(
	const FUnityPrefabObjectAliasData& Alias,
	FVector& OutPosition,
	FVector4& OutRotation,
	FVector& OutScale)
{
	if (!Alias.bHasSourceLocalTransform ||
		!HasValidTransformOverrideMasks(Alias.TransformOverride) ||
		Alias.SourceLocalPosition.ContainsNaN() ||
		Alias.SourceLocalScale.ContainsNaN() ||
		!IsFiniteUnityQuaternion(Alias.SourceLocalRotation))
	{
		return false;
	}

	OutPosition = Alias.SourceLocalPosition;
	OutRotation = Alias.SourceLocalRotation;
	OutScale = Alias.SourceLocalScale;
	const FUnityPrefabTransformOverrideData& Override = Alias.TransformOverride;
	for (int32 Component = 0; Component < 3; ++Component)
	{
		const uint8 Bit = static_cast<uint8>(1u << Component);
		if ((Override.LocalPositionMask & Bit) != 0)
		{
			OutPosition[Component] = Override.LocalPosition[Component];
		}
		if ((Override.LocalRotationMask & Bit) != 0)
		{
			OutRotation[Component] = Override.LocalRotation[Component];
		}
		if ((Override.LocalScaleMask & Bit) != 0)
		{
			OutScale[Component] = Override.LocalScale[Component];
		}
	}
	if ((Override.LocalRotationMask & 0x08) != 0)
	{
		OutRotation.W = Override.LocalRotation.W;
	}
	return !OutPosition.ContainsNaN() && !OutScale.ContainsNaN() &&
		IsFiniteUnityQuaternion(OutRotation);
}

bool AreEquivalentUnityQuaternions(
	const FVector4& Left,
	const FVector4& Right)
{
	if (!IsFiniteUnityQuaternion(Left) || !IsFiniteUnityQuaternion(Right))
	{
		return false;
	}
	return FQuat::ErrorAutoNormalize(
		FQuat(Left.X, Left.Y, Left.Z, Left.W),
		FQuat(Right.X, Right.Y, Right.Z, Right.W)) <= 1.0e-9;
}

bool AreEquivalentLocalTransformMappings(
	const FUnityToUnrealLocalTransformMapping& Left,
	const FUnityToUnrealLocalTransformMapping& Right)
{
	return Left.bValid && Right.bValid &&
		Left.PositionFromUnityX.Equals(Right.PositionFromUnityX, 1.0e-9) &&
		Left.PositionFromUnityY.Equals(Right.PositionFromUnityY, 1.0e-9) &&
		Left.PositionFromUnityZ.Equals(Right.PositionFromUnityZ, 1.0e-9) &&
		FQuat::ErrorAutoNormalize(
			Left.RotationBasis,
			Right.RotationBasis) <= 1.0e-9 &&
		Left.ScaleComponentFromUnity == Right.ScaleComponentFromUnity;
}

bool AreSemanticallyEquivalentTransformAliases(
	const FUnityPrefabObjectAliasData& Left,
	const FUnityPrefabObjectAliasData& Right)
{
	if (Left.Kind != EUnityPrefabObjectKind::Transform ||
		Right.Kind != EUnityPrefabObjectKind::Transform ||
		Left.bAmbiguous || Right.bAmbiguous ||
		!Left.bHasSourceLocalTransform || !Right.bHasSourceLocalTransform ||
		Left.CanonicalGameObject.FileId != Right.CanonicalGameObject.FileId ||
		!Left.CanonicalGameObject.Guid.Equals(
			Right.CanonicalGameObject.Guid,
			ESearchCase::IgnoreCase) ||
		!Left.ImportedJointUid.Equals(
			Right.ImportedJointUid,
			ESearchCase::CaseSensitive) ||
		!Left.SourceLocalPosition.Equals(Right.SourceLocalPosition, 1.0e-9) ||
		!AreEquivalentUnityQuaternions(
			Left.SourceLocalRotation,
			Right.SourceLocalRotation) ||
		!Left.SourceLocalScale.Equals(Right.SourceLocalScale, 1.0e-9) ||
		!AreEquivalentLocalTransformMappings(
			Left.SourceToUnrealLocalMapping,
			Right.SourceToUnrealLocalMapping))
	{
		return false;
	}

	FVector LeftPosition;
	FVector4 LeftRotation;
	FVector LeftScale;
	FVector RightPosition;
	FVector4 RightRotation;
	FVector RightScale;
	return BuildEffectiveUnityLocalTransform(
			Left,
			LeftPosition,
			LeftRotation,
			LeftScale) &&
		BuildEffectiveUnityLocalTransform(
			Right,
			RightPosition,
			RightRotation,
			RightScale) &&
		LeftPosition.Equals(RightPosition, 1.0e-9) &&
		AreEquivalentUnityQuaternions(LeftRotation, RightRotation) &&
		LeftScale.Equals(RightScale, 1.0e-9);
}

enum class EResolveImportedJointBoneResult : uint8
{
	Missing,
	Unique
};

EResolveImportedJointBoneResult ResolveImportedJointBoneBinding(
	const FUnityImportedBoneIdentityMap& BoneIdentityMap,
	const FString& ImportedNodeUid,
	const FUnityImportedBoneIdentityBinding*& OutBinding)
{
	OutBinding = nullptr;
	if (!BoneIdentityMap.bGraphResolved)
	{
		return EResolveImportedJointBoneResult::Missing;
	}
	if (ImportedNodeUid.IsEmpty())
	{
		return EResolveImportedJointBoneResult::Missing;
	}
	OutBinding = BoneIdentityMap.BindingsByImportedNodeUid.Find(ImportedNodeUid);
	return OutBinding
		? EResolveImportedJointBoneResult::Unique
		: EResolveImportedJointBoneResult::Missing;
}

const FUnityImportedBoneIdentityMap* FindImportedBoneIdentityMap(
	FlilToonUnityPackageImportContext& Context,
	const FString& SourceGuid,
	const USkeletalMesh& SkeletalMesh)
{
	if (const FUnityImportedBoneIdentityMap* Existing =
		Context.ImportedBoneIdentityMapsBySkeletalMesh.Find(
			const_cast<USkeletalMesh*>(&SkeletalMesh)))
	{
		return Existing->bGraphResolved &&
			Existing->SourceGuid.Equals(
				SourceGuid,
				ESearchCase::IgnoreCase)
			? Existing
			: nullptr;
	}
	return nullptr;
}

}

FName ResolveUnityImportedBoneNameBySourceIdentity(
	FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* SkeletalMesh,
	const FString& SourceGuid,
	const FUnityModelSourceTransformData& SourceTransform)
{
	if (!SkeletalMesh)
	{
		return NAME_None;
	}
	const FUnityImportedBoneIdentityMap* BoneIdentityMap =
		FindImportedBoneIdentityMap(
			Context,
			SourceGuid,
			*SkeletalMesh);
	if (!BoneIdentityMap)
	{
		return NAME_None;
	}
	const FUnityImportedBoneIdentityBinding* Binding = nullptr;
	return ResolveImportedJointBoneBinding(
			*BoneIdentityMap,
			SourceTransform.ImportedJointUid,
			Binding) == EResolveImportedJointBoneResult::Unique && Binding
		? Binding->BoneName
		: NAME_None;
}

static EBuildUnityImportedReferencePoseResult BuildUnityImportedReferencePose(
	const FTransform& ImportedSourcePose,
	const FUnityImportedBoneIdentityBinding& BoneBinding,
	const FUnityPrefabObjectAliasData& Alias,
	double ImportedNodeUnitsToCentimeters,
	FTransform& OutEffectivePose,
	bool bDiscardSourceRoundOff = true)
{
	if (ImportedSourcePose.ContainsNaN() ||
		!BoneBinding.bHasImportedNodeLocalTransform ||
		!BoneBinding.bHasImportedNodeReferenceSpaceTransform ||
		BoneBinding.ImportedNodeLocalTransform.ContainsNaN() ||
		BoneBinding.ImportedNodeReferenceSpaceTransform.ContainsNaN() ||
		BoneBinding.ImportedNodeReferenceSpaceParent.ContainsNaN())
	{
		return EBuildUnityImportedReferencePoseResult::InvalidTransform;
	}
	if (!Alias.HasPrefabTransformModification() ||
		!HasValidPrefabTransformModificationMasks(Alias))
	{
		return EBuildUnityImportedReferencePoseResult::InvalidTransform;
	}

	FVector EffectivePosition;
	FVector4 EffectiveRotation;
	FVector EffectiveScale;
	if (!BuildEffectiveUnityLocalTransform(
			Alias,
			EffectivePosition,
			EffectiveRotation,
			EffectiveScale))
	{
		return EBuildUnityImportedReferencePoseResult::InvalidTransform;
	}

	const FQuat SourceRotation(
		Alias.SourceLocalRotation.X,
		Alias.SourceLocalRotation.Y,
		Alias.SourceLocalRotation.Z,
		Alias.SourceLocalRotation.W);
	const FQuat TargetRotation(
		EffectiveRotation.X,
		EffectiveRotation.Y,
		EffectiveRotation.Z,
		EffectiveRotation.W);
	if (!IsValidLocalTransformMapping(Alias.SourceToUnrealLocalMapping))
	{
		return EBuildUnityImportedReferencePoseResult::InvalidMapping;
	}
	if (!FMath::IsFinite(ImportedNodeUnitsToCentimeters) ||
		ImportedNodeUnitsToCentimeters <= UE_SMALL_NUMBER)
	{
		return EBuildUnityImportedReferencePoseResult::InvalidPositionUnits;
	}

	const FTransform ConvertedSourcePose = ConvertUnityLocalTransform(
		Alias.SourceLocalPosition,
		SourceRotation,
		Alias.SourceLocalScale,
		Alias.SourceToUnrealLocalMapping,
		100.0);
	const FTransform ConvertedEffectivePose = ConvertUnityLocalTransform(
		EffectivePosition,
		TargetRotation,
		EffectiveScale,
		Alias.SourceToUnrealLocalMapping,
		100.0);

	// The exact Interchange joint binding is the authoritative UE source pose.
	// Unity and Interchange may decompose the same FBX transform differently
	// (pre/post rotations, pivots, signed scale, or bind poses), so comparing the
	// two absolute TRS values rejects valid Prefab modifications. Transport only
	// Unity's source-to-effective component delta onto the captured joint instead.
	FTransform EffectiveImportedNodeLocal =
		BoneBinding.ImportedNodeLocalTransform;
	EffectiveImportedNodeLocal.SetTranslation(
		BoneBinding.ImportedNodeLocalTransform.GetTranslation() +
		(ConvertedEffectivePose.GetTranslation() -
		 ConvertedSourcePose.GetTranslation()) / ImportedNodeUnitsToCentimeters);
	const FQuat LocalRotationDelta =
		ConvertedEffectivePose.GetRotation().GetNormalized() *
		ConvertedSourcePose.GetRotation().GetNormalized().Inverse();
	EffectiveImportedNodeLocal.SetRotation((
		LocalRotationDelta *
		BoneBinding.ImportedNodeLocalTransform.GetRotation()).GetNormalized());
	const FVector ImportedNodeSourceScale =
		BoneBinding.ImportedNodeLocalTransform.GetScale3D();
	const FVector ConvertedSourceScale = ConvertedSourcePose.GetScale3D();
	const FVector ConvertedEffectiveScale = ConvertedEffectivePose.GetScale3D();
	FVector ImportedNodeEffectiveScale = ImportedNodeSourceScale;
	for (int32 Component = 0; Component < 3; ++Component)
	{
		if (FMath::Abs(ConvertedSourceScale[Component]) > UE_SMALL_NUMBER)
		{
			ImportedNodeEffectiveScale[Component] =
				ImportedNodeSourceScale[Component] *
				(ConvertedEffectiveScale[Component] /
				 ConvertedSourceScale[Component]);
		}
		else if (!FMath::IsNearlyEqual(
			ConvertedSourceScale[Component],
			ConvertedEffectiveScale[Component],
			UE_SMALL_NUMBER))
		{
			ImportedNodeEffectiveScale[Component] =
				ConvertedEffectiveScale[Component];
		}
	}
	EffectiveImportedNodeLocal.SetScale3D(ImportedNodeEffectiveScale);
	// Discard serialization round-off in Unity's metre values before transporting
	// the node into UE reference space. The FBX node pose may still differ from
	// the bind pose, even when Unity has not changed this Transform at all.
	// Animation poses are evaluated, not serialized: FQuat::Error reports 0 below
	// about 0.05 degrees, which would snap every small motion to the node pose.
	if (bDiscardSourceRoundOff && AreEquivalentLocalPoses(ConvertedSourcePose, ConvertedEffectivePose))
	{
		EffectiveImportedNodeLocal = BoneBinding.ImportedNodeLocalTransform;
	}
	if (EffectiveImportedNodeLocal.ContainsNaN())
	{
		return EBuildUnityImportedReferencePoseResult::InvalidTransform;
	}

	FTransform EffectivePoseInReferenceSpace = EffectiveImportedNodeLocal;
	if (BoneBinding.bReferencePoseUsesGlobalTransform)
	{
		// FSkeletonHelper::RecursiveAddBones() replaces only a baked root bone's
		// local transform with node-global * pipeline-offset. Reproduce that exact
		// space for the instance pose; applying a local translation or
		// rotation directly to the global root is wrong whenever an FBX parent or
		// import offset is non-identity.
		EffectivePoseInReferenceSpace *=
			BoneBinding.ImportedNodeReferenceSpaceParent;
	}

	// The Prefab stores the posed Transform, not a delta from the skin bind pose.
	// Adding its small change from the FBX node onto UE's bind pose loses the
	// authored fold when those poses differ (the wings of one base body).
	// Keep inverse bind matrices on the component, but use the effective node
	// pose itself.
	OutEffectivePose = EffectivePoseInReferenceSpace;
	if (OutEffectivePose.ContainsNaN())
	{
		return EBuildUnityImportedReferencePoseResult::InvalidTransform;
	}
	FTransform SourceComparison = ImportedSourcePose;
	FTransform EffectiveComparison = OutEffectivePose;
	const double ReferenceUnitsToCentimeters = BoneBinding.bReferencePoseUsesGlobalTransform
		? 1.0 : ImportedNodeUnitsToCentimeters;
	SourceComparison.ScaleTranslation(ReferenceUnitsToCentimeters);
	EffectiveComparison.ScaleTranslation(ReferenceUnitsToCentimeters);
	return AreEquivalentLocalPoses(SourceComparison, EffectiveComparison)
		? EBuildUnityImportedReferencePoseResult::NoChange
		: EBuildUnityImportedReferencePoseResult::Success;
}

bool ConvertUnityAnimatedBoneLocalTransform(
	const FUnityModelSourceTransformData& Source,
	const FUnityImportedBoneIdentityBinding& Binding,
	bool bBakeAxisConversion,
	double ImportedNodeUnitsToCentimeters,
	const FTransform& UnityLocalPose,
	FTransform& OutPose)
{
	FUnityPrefabObjectAliasData Alias;
	Alias.bHasSourceLocalTransform = bBakeAxisConversion ? Source.bHasBakedLocalTransform : Source.bHasUnbakedLocalTransform;
	Alias.SourceLocalPosition = bBakeAxisConversion ? Source.BakedLocalPosition : Source.UnbakedLocalPosition;
	Alias.SourceLocalRotation = bBakeAxisConversion ? Source.BakedLocalRotation : Source.UnbakedLocalRotation;
	Alias.SourceLocalScale = bBakeAxisConversion ? Source.BakedLocalScale : Source.UnbakedLocalScale;
	Alias.SourceToUnrealLocalMapping = bBakeAxisConversion ? Source.BakedToUnrealLocalMapping : Source.UnbakedToUnrealLocalMapping;
	Alias.TransformOverride.LocalPosition = UnityLocalPose.GetTranslation();
	const FQuat Rotation = UnityLocalPose.GetRotation();
	Alias.TransformOverride.LocalRotation = FVector4(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
	Alias.TransformOverride.LocalScale = UnityLocalPose.GetScale3D();
	Alias.TransformOverride.LocalPositionMask = Alias.PrefabModifiedLocalPositionMask = 7;
	Alias.TransformOverride.LocalRotationMask = Alias.PrefabModifiedLocalRotationMask = 15;
	Alias.TransformOverride.LocalScaleMask = Alias.PrefabModifiedLocalScaleMask = 7;
	const auto Result = BuildUnityImportedReferencePose(Binding.ImportedNodeReferenceSpaceTransform,
		Binding, Alias, ImportedNodeUnitsToCentimeters, OutPose, false);
	return Result == EBuildUnityImportedReferencePoseResult::Success || Result == EBuildUnityImportedReferencePoseResult::NoChange;
}

TArray<FUnitySerializedSkinBoneBinding> ResolveUnitySerializedSkinBones(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, FString& OutFailure,
	bool bSkipUnmatchedPaths)
{
	OutFailure.Reset(); TArray<FUnitySerializedSkinBoneBinding> Result;
	const FString AssetGuid = Renderer.Source ? Renderer.Source->UnityGuid : FString();
	auto ReportUnresolved = [&](const FString& Detail)
	{
		OutFailure = Detail;
	};
	auto FindPlacedAlias = [&](const FUnityObjectRefLite& Ref, EUnityPrefabObjectKind Kind)
		-> const FUnityPrefabObjectAliasData*
	{
		const FUnityPrefabObjectAliasData* Found = nullptr;
		for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
		{
			if (Ref.FileId != 0 && Alias.Kind == Kind &&
				Alias.AssetGuid.Equals(AssetGuid, ESearchCase::IgnoreCase) &&
				Alias.PrefabInstanceIdentity == Renderer.PrefabInstanceIdentity &&
				Alias.CanonicalGuid.Equals(Ref.Guid, ESearchCase::IgnoreCase) &&
				Alias.CanonicalFileId == Ref.FileId)
			{
				if (Found || Alias.bAmbiguous)
				{
					return nullptr;
				}
				Found = &Alias;
			}
		}
		return Found;
	};
	const FUnityPrefabObjectAliasData* PlacedRenderer =
		FindPlacedAlias(Renderer.CanonicalSourceObject, EUnityPrefabObjectKind::Renderer);
	const TMap<int64, FString>* MeshUids = FindReferencePoseGuidValue(
		Context.ModelMeshUidsBySubassetFileId, Renderer.Mesh.Guid);
	const TMap<int64, FUnityModelRendererSourceIdentity>* SourceRenderers = FindReferencePoseGuidValue(
		Context.ModelRendererSourceIdentitiesByGuid, Renderer.Mesh.Guid);
	const TMap<int64, FString>* SourcePaths = FindReferencePoseGuidValue(
		Context.ModelObjectPathsByGuid, Renderer.Mesh.Guid);
	const FString* MeshUid = MeshUids ? MeshUids->Find(Renderer.Mesh.FileId) : nullptr;
	const FString* SourceRendererPath = nullptr;
	if (MeshUid && SourceRenderers && SourcePaths)
	{
		for (const TPair<int64, FUnityModelRendererSourceIdentity>& Pair : *SourceRenderers)
		{
			if (Pair.Value.bSkinned && Pair.Value.MeshUid == *MeshUid)
			{
				if (SourceRendererPath || Pair.Value.bAmbiguous)
				{
					ReportUnresolved(TEXT("the referenced FBX mesh has multiple scene owners"));
					return Result;
				}
				SourceRendererPath = SourcePaths->Find(Pair.Key);
			}
		}
	}
	const FString ModelPrefix = TEXT("//RootNode/root/");
	const FString RendererSuffix = TEXT("/SkinnedMeshRenderer");
	if (!PlacedRenderer || !SourceRendererPath ||
		!SourceRendererPath->StartsWith(ModelPrefix, ESearchCase::CaseSensitive) ||
		!SourceRendererPath->EndsWith(RendererSuffix, ESearchCase::CaseSensitive))
	{
		ReportUnresolved(TEXT("the renderer and its exact FBX mesh hierarchy could not be resolved"));
		return Result;
	}
	const FString RelativeRendererPath = SourceRendererPath->Mid(
		ModelPrefix.Len(), SourceRendererPath->Len() - ModelPrefix.Len() - RendererSuffix.Len());
	if (!PlacedRenderer->Path.EndsWith(TEXT("/") + RelativeRendererPath, ESearchCase::CaseSensitive))
	{
		ReportUnresolved(TEXT("the serialized renderer hierarchy does not match its FBX mesh owner"));
		return Result;
	}
	// Anchor the full hierarchy at the explicitly referenced mesh, not at a bone
	// name. Unpacking removes source fileIDs but preserves m_Bones references and
	// the model-relative Transform paths. A renamed/reparented or ambiguous tree
	// must not silently bind to a similarly named joint elsewhere in the FBX.
	const FString PlacedModelPrefix = PlacedRenderer->Path.LeftChop(RelativeRendererPath.Len());
	TMap<FString, const FUnityPrefabObjectAliasData*> PlacedTransforms;
	TMap<FString, const FUnityPrefabObjectAliasData*> SourceTransforms;
	auto AddUniquePath = [](auto& Paths, const FUnityPrefabObjectAliasData& Alias)
	{
		if (Paths.Contains(Alias.Path))
		{
			Paths[Alias.Path] = nullptr;
		}
		else
		{
			Paths.Add(Alias.Path, Alias.bAmbiguous ? nullptr : &Alias);
		}
	};
	for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.Kind != EUnityPrefabObjectKind::Transform)
		{
			continue;
		}
		if (Alias.AssetGuid.Equals(AssetGuid, ESearchCase::IgnoreCase) &&
			Alias.PrefabInstanceIdentity == Renderer.PrefabInstanceIdentity)
		{
			AddUniquePath(PlacedTransforms, Alias);
		}
		if (Alias.AssetGuid.Equals(Renderer.Mesh.Guid, ESearchCase::IgnoreCase) &&
			Alias.PrefabInstanceIdentity.IsEmpty())
		{
			AddUniquePath(SourceTransforms, Alias);
		}
	}
	TSet<FString> SkinPaths;
	TArray<FUnityObjectRefLite> BoneRefs = Renderer.Bones;
	if (Renderer.RootBone.FileId != 0)
	{
		BoneRefs.Add(Renderer.RootBone);
	}
	for (const FUnityObjectRefLite& BoneRef : BoneRefs)
	{
		const FUnityPrefabObjectAliasData* Bone = FindPlacedAlias(BoneRef, EUnityPrefabObjectKind::Transform);
		if (!Bone || !Bone->Path.StartsWith(PlacedModelPrefix, ESearchCase::CaseSensitive))
		{
			if (bSkipUnmatchedPaths && !OutFailure.IsEmpty()) { continue; }
			ReportUnresolved(FString::Printf(TEXT("bone fileID %lld is outside the resolved model hierarchy"), BoneRef.FileId));
			if (bSkipUnmatchedPaths) { continue; }
			return {};
		}
		FString Path = Bone->Path;
		while (Path.StartsWith(PlacedModelPrefix, ESearchCase::CaseSensitive))
		{
			SkinPaths.Add(Path);
			Path = FPaths::GetPath(Path);
		}
	}
	for (const FString& Path : SkinPaths)
	{
		const FUnityPrefabObjectAliasData* Placed = PlacedTransforms.FindRef(Path);
		const FString SourcePath = ModelPrefix + Path.RightChop(PlacedModelPrefix.Len()) + TEXT("/Transform");
		const FUnityPrefabObjectAliasData* Source = SourceTransforms.FindRef(SourcePath);
		if (!Placed || !Source)
		{
			if (bSkipUnmatchedPaths && !OutFailure.IsEmpty()) { continue; }
			ReportUnresolved(FString::Printf(TEXT("Transform path '%s' is missing or ambiguous in the source hierarchy"), *Path));
			if (bSkipUnmatchedPaths) { continue; }
			return {};
		}
		if (Source->ImportedJointUid.IsEmpty())
		{
			continue;
		}
		Result.Add({Source, Placed});
	}
	return Result;
}

static TArray<FUnityPrefabObjectAliasData> ResolveSerializedSkinPoses(
	FlilToonUnityPackageImportContext& Context, USkeletalMesh& SkeletalMesh,
	const FUnityPrefabRendererData& Renderer, const FString& ReportLabel)
{
	TArray<FUnityPrefabObjectAliasData> Result; FString Failure;
	const auto Bones = ResolveUnitySerializedSkinBones(Context, Renderer, Failure);
	auto ReportUnresolved = [&](const FString& Detail)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("ImportedReferencePoseOverrideAliasUnresolved"),
			FString::Printf(TEXT("%s: skipped serialized skin pose: %s."), *ReportLabel, *Detail),
			Renderer.Source ? Renderer.Source->UnityGuid : FString(), Renderer.Source ? Renderer.Source->UnityPath : FString(), &SkeletalMesh);
	};
	if (!Failure.IsEmpty()) { ReportUnresolved(Failure); return Result; }
	for (const auto& Bone : Bones)
	{
		FUnityPrefabObjectAliasData Pose = *Bone.Source;
		if (!BuildEffectiveUnityLocalTransform(*Bone.Placed,
			Pose.TransformOverride.LocalPosition,
			Pose.TransformOverride.LocalRotation,
			Pose.TransformOverride.LocalScale))
		{
			ReportUnresolved(FString::Printf(TEXT("Transform path '%s' has no complete finite local pose"), *Bone.Placed->Path));
			return {};
		}
		// The serialized instance TRS replaces all components of the FBX default;
		// the shared conversion below still discards float round-trips/no changes.
		Pose.TransformOverride.LocalPositionMask = Pose.PrefabModifiedLocalPositionMask = 0x07;
		Pose.TransformOverride.LocalRotationMask = Pose.PrefabModifiedLocalRotationMask = 0x0f;
		Pose.TransformOverride.LocalScaleMask = Pose.PrefabModifiedLocalScaleMask = 0x07;
		Result.Add(MoveTemp(Pose));
	}
	return Result;
}

static TMap<FName, FTransform> BuildUnityImportedReferencePoseOverrides(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FUnityPrefabRendererData* RendererData,
	const FString& ReportLabel)
{
	TMap<FName, FTransform> Result;
	if (!SkeletalMesh || !RendererData || RendererData->Mesh.Guid.IsEmpty())
	{
		return Result;
	}

	const TSet<int64>* BoneTransformFileIds =
		FindReferencePoseGuidValue(
			Context.ModelBoneTransformFileIdsByGuid,
			RendererData->Mesh.Guid);
	if (!BoneTransformFileIds)
	{
		return Result;
	}

	const FString AssetGuid = RendererData->Source
		? RendererData->Source->UnityGuid
		: FString();
	const FString AssetPath = RendererData->Source
		? RendererData->Source->UnityPath
		: FString();
	const bool bHasSerializedSkin = !RendererData->Bones.IsEmpty() &&
		!RendererData->CanonicalSourceObject.Guid.Equals(RendererData->Mesh.Guid, ESearchCase::IgnoreCase);
	const TArray<FUnityPrefabObjectAliasData> SerializedSkinPoses = bHasSerializedSkin
		? ResolveSerializedSkinPoses(Context, *SkeletalMesh, *RendererData, ReportLabel)
		: TArray<FUnityPrefabObjectAliasData>();
	const bool bHasCandidateTransformOverride =
		!SerializedSkinPoses.IsEmpty() || Context.PrefabObjectAliases.ContainsByPredicate(
			[&](const FUnityPrefabObjectAliasData& Alias)
			{
				return Alias.Kind == EUnityPrefabObjectKind::Transform &&
					Alias.HasPrefabTransformModification() &&
					Alias.CanonicalGuid.Equals(
						RendererData->Mesh.Guid,
						ESearchCase::IgnoreCase) &&
					Alias.PrefabInstanceIdentity ==
						RendererData->PrefabInstanceIdentity &&
					BoneTransformFileIds->Contains(Alias.CanonicalFileId) &&
					(!RendererData->Source ||
					 Alias.AssetGuid.Equals(
						AssetGuid,
						ESearchCase::IgnoreCase));
			});
	if (!bHasCandidateTransformOverride)
	{
		return Result;
	}
	int64 ModelRootTransformFileId = 0;
	if (!bHasSerializedSkin && !FindUnityModelPrefabRootTransformTarget(
			Context,
			RendererData->Mesh.Guid,
			ModelRootTransformFileId))
	{
		// The ModelPrefab root is component placement and has already been
		// consumed by ApplyUnityPrefabInstanceTransform(). Without its exact
		// source identity, an apparent joint override could move the whole mesh
		// for a second time, so no reference-pose claim is safe to apply.
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("ImportedReferencePoseModelRootUnresolved"),
			FString::Printf(
				TEXT("%s: skipped bone Transform overrides because the ModelPrefab placement root is not unique for %s."),
				*ReportLabel,
				*SkeletalMesh->GetName()),
			AssetGuid,
			AssetPath,
			SkeletalMesh);
		return Result;
	}
	TMap<int64, TArray<const FUnityPrefabObjectAliasData*>> ClaimsByTransform;
	bool bHasPrefabTransformOverrideClaim = false;
	for (const FUnityPrefabObjectAliasData& Pose : SerializedSkinPoses)
	{
		ClaimsByTransform.FindOrAdd(Pose.CanonicalFileId).Add(&Pose);
		bHasPrefabTransformOverrideClaim = true;
	}
	for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (!bHasSerializedSkin && Alias.CanonicalGuid.Equals(
				RendererData->Mesh.Guid,
				ESearchCase::IgnoreCase) &&
			Alias.PrefabInstanceIdentity == RendererData->PrefabInstanceIdentity &&
			Alias.CanonicalFileId != ModelRootTransformFileId &&
			BoneTransformFileIds->Contains(Alias.CanonicalFileId) &&
			(!RendererData->Source ||
			 Alias.AssetGuid.Equals(AssetGuid, ESearchCase::IgnoreCase)))
		{
			ClaimsByTransform.FindOrAdd(Alias.CanonicalFileId).Add(&Alias);
			bHasPrefabTransformOverrideClaim |=
				Alias.Kind == EUnityPrefabObjectKind::Transform &&
				Alias.HasPrefabTransformModification();
		}
	}
	if (!bHasPrefabTransformOverrideClaim)
	{
		return Result;
	}

	// Unity aliases contain normalized metre values. UE's uFBX translator uses
	// ADJUST_TRANSFORMS: top-level nodes carry the file-to-centimetre scale, but
	// descendant translations remain in file units. A baked skeleton root may
	// itself be a descendant (e.g. the importer removes an Armature wrapper).
	// Convert the metre delta to that exact node-local unit before multiplying
	// by its captured parent/global import offset. Assuming every local pose is
	// already in centimetres applies the source-unit scale twice.
	const double* SourceUnitsToCentimeters = FindReferencePoseGuidValue(
		Context.ModelUnitScaleToCentimetersByGuid, RendererData->Mesh.Guid);
	const TMap<int64, FUnityModelSourceTransformData>* SourceTransforms = FindReferencePoseGuidValue(
		Context.ModelSourceTransformsByGuid, RendererData->Mesh.Guid);
	const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
	const TArray<FTransform>& ImportedRefPose = RefSkeleton.GetRawRefBonePose();
	const FUnityImportedBoneIdentityMap* BoneIdentityMap =
		FindImportedBoneIdentityMap(
			Context,
			RendererData->Mesh.Guid,
			*SkeletalMesh);
	if (!BoneIdentityMap)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("ImportedReferencePoseSourceGraphUnresolved"),
			FString::Printf(
				TEXT("%s: skipped bone Transform overrides because no complete import-time UE 5.8 joint mapping was captured for %s."),
				*ReportLabel,
				*SkeletalMesh->GetName()),
			AssetGuid,
			AssetPath,
			SkeletalMesh);
		return Result;
	}
	TMap<int32, TPair<FName, FTransform>> OverridesByBoneIndex;
	TSet<int32> AmbiguousBoneIndices;

	for (const TPair<int64, TArray<const FUnityPrefabObjectAliasData*>>& Pair :
		ClaimsByTransform)
	{
		bool bHasPrefabTransformOverride = false;
		const FUnityPrefabObjectAliasData* RepresentativeAlias = nullptr;
		const FUnityPrefabObjectAliasData* OverrideAlias = nullptr;
		bool bClaimsAreEquivalent = true;
		for (const FUnityPrefabObjectAliasData* Claim : Pair.Value)
		{
			if (Claim && Claim->Kind == EUnityPrefabObjectKind::Transform)
			{
				const bool bClaimHasPrefabTransformOverride =
					Claim->HasPrefabTransformModification();
				bHasPrefabTransformOverride |=
					bClaimHasPrefabTransformOverride;
				if (bClaimHasPrefabTransformOverride && !OverrideAlias)
				{
					OverrideAlias = Claim;
				}
			}
			if (!Claim || Claim->Kind != EUnityPrefabObjectKind::Transform ||
				Claim->bAmbiguous || !Claim->bHasSourceLocalTransform ||
				Claim->ImportedJointUid.IsEmpty())
			{
				bClaimsAreEquivalent = false;
				continue;
			}
			if (!RepresentativeAlias)
			{
				RepresentativeAlias = Claim;
			}
			else if (!AreSemanticallyEquivalentTransformAliases(
					*RepresentativeAlias,
					*Claim))
			{
				bClaimsAreEquivalent = false;
			}
		}
		if (!bHasPrefabTransformOverride)
		{
			continue;
		}
		if (!bClaimsAreEquivalent || !OverrideAlias)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("ImportedReferencePoseOverrideAliasUnresolved"),
				FString::Printf(
					TEXT("%s: skipped Transform %lld in placement '%s' because its typed source mapping was not unique and complete."),
					*ReportLabel,
					Pair.Key,
					*RendererData->PrefabInstanceIdentity),
				AssetGuid,
				AssetPath,
				SkeletalMesh);
			continue;
		}

		const FUnityImportedBoneIdentityBinding* BoneBinding = nullptr;
		const EResolveImportedJointBoneResult BoneResolution =
			ResolveImportedJointBoneBinding(
				*BoneIdentityMap,
				OverrideAlias->ImportedJointUid,
				BoneBinding);
		if (BoneResolution != EResolveImportedJointBoneResult::Unique ||
			!BoneBinding ||
			BoneBinding->BoneName.IsNone() ||
			!ImportedRefPose.IsValidIndex(BoneBinding->BoneIndex))
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("ImportedReferencePoseOverrideBoneMissing"),
				FString::Printf(
					TEXT("%s: the exact imported joint UID for Transform %lld does not resolve uniquely in %s; the override was skipped."),
					*ReportLabel,
					Pair.Key,
					*SkeletalMesh->GetName()),
				AssetGuid,
				AssetPath,
				SkeletalMesh);
			continue;
		}
		const FName BoneName = BoneBinding->BoneName;
		const int32 BoneIndex = BoneBinding->BoneIndex;

		FTransform EffectivePose;
		const FUnityModelSourceTransformData* SourceTransform = SourceTransforms
			? SourceTransforms->Find(OverrideAlias->CanonicalFileId) : nullptr;
		const double ImportedNodeUnitsToCentimeters = SourceTransform && SourceUnitsToCentimeters &&
			FMath::IsFinite(*SourceUnitsToCentimeters) && *SourceUnitsToCentimeters > UE_SMALL_NUMBER
				? (SourceTransform->bIsTopLevel ? 1.0 : *SourceUnitsToCentimeters) : 0.0;
		const EBuildUnityImportedReferencePoseResult BuildResult =
			BuildUnityImportedReferencePose(
				ImportedRefPose[BoneIndex],
				*BoneBinding,
				*OverrideAlias,
				ImportedNodeUnitsToCentimeters,
				EffectivePose);
		if (BuildResult == EBuildUnityImportedReferencePoseResult::NoChange)
		{
			continue;
		}
		if (BuildResult != EBuildUnityImportedReferencePoseResult::Success)
		{
			const FString Code =
				BuildResult == EBuildUnityImportedReferencePoseResult::InvalidMapping
					? TEXT("ImportedReferencePoseOverrideMappingInvalid")
					: (BuildResult == EBuildUnityImportedReferencePoseResult::InvalidPositionUnits
						? TEXT("ImportedReferencePoseOverrideUnitScaleInvalid")
						: TEXT("ImportedReferencePoseOverrideTransformInvalid"));
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				Code,
				FString::Printf(
					TEXT("%s: Transform %lld could not be converted exactly to UE 5.8 reference-pose space; the override was skipped."),
					*ReportLabel,
					Pair.Key),
				AssetGuid,
				AssetPath,
				SkeletalMesh);
			continue;
		}

		if (OverridesByBoneIndex.Contains(BoneIndex))
		{
			OverridesByBoneIndex.Remove(BoneIndex);
			AmbiguousBoneIndices.Add(BoneIndex);
		}
		else if (!AmbiguousBoneIndices.Contains(BoneIndex))
		{
			OverridesByBoneIndex.Add(BoneIndex, TPair<FName, FTransform>(BoneName, EffectivePose));
		}
	}

	for (const int32 BoneIndex : AmbiguousBoneIndices)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("ImportedReferencePoseOverrideBoneAmbiguous"),
			FString::Printf(
				TEXT("%s: multiple source Transforms resolve to bone index %d; all overrides for that bone were skipped."),
				*ReportLabel,
				BoneIndex),
			AssetGuid,
			AssetPath,
			SkeletalMesh);
	}
	for (const TPair<int32, TPair<FName, FTransform>>& Pair : OverridesByBoneIndex)
	{
		Result.Add(Pair.Value.Key, Pair.Value.Value);
	}
	return Result;
}

TMap<FName, FTransform> ResolveUnityImportedReferencePoseOverrides(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FUnityPrefabRendererData* RendererData,
	const FString& ReportLabel)
{
	TMap<FName, FTransform> Overrides = BuildUnityImportedReferencePoseOverrides(
		Context,
		SkeletalMesh,
		RendererData,
		ReportLabel);
	if (!Overrides.IsEmpty())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("ImportedReferencePoseOverridesResolved"),
			FString::Printf(
				TEXT("%s: resolved %d Prefab bone overrides of %s for its initial-state animation."),
				*ReportLabel,
				Overrides.Num(),
				*SkeletalMesh->GetName()),
			RendererData && RendererData->Source
				? RendererData->Source->UnityGuid
				: FString(),
			RendererData && RendererData->Source
				? RendererData->Source->UnityPath
				: FString(),
			SkeletalMesh);
	}
	return Overrides;
}
