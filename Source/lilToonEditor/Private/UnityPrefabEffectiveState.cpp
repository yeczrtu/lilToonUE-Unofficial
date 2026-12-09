#include "UnityPrefabEffectiveState.h"

namespace
{
bool AreSameUnityObjectRefs(
	const FUnityObjectRefLite& Left,
	const FUnityObjectRefLite& Right)
{
	return Left.FileId == Right.FileId &&
		Left.Guid.Equals(Right.Guid, ESearchCase::IgnoreCase);
}

bool AreSameUnityObjectRefMaps(
	const TMap<int32, FUnityObjectRefLite>& Left,
	const TMap<int32, FUnityObjectRefLite>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (const TPair<int32, FUnityObjectRefLite>& Pair : Left)
	{
		const FUnityObjectRefLite* Other = Right.Find(Pair.Key);
		if (!Other || !AreSameUnityObjectRefs(Pair.Value, *Other))
		{
			return false;
		}
	}
	return true;
}

bool AreSameIntMaps(
	const TMap<int32, int32>& Left,
	const TMap<int32, int32>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (const TPair<int32, int32>& Pair : Left)
	{
		const int32* Other = Right.Find(Pair.Key);
		if (!Other || *Other != Pair.Value)
		{
			return false;
		}
	}
	return true;
}

bool AreSameFloatMaps(
	const TMap<int32, float>& Left,
	const TMap<int32, float>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (const TPair<int32, float>& Pair : Left)
	{
		const float* Other = Right.Find(Pair.Key);
		if (!Other || !FMath::IsNearlyEqual(*Other, Pair.Value, 1.0e-6f))
		{
			return false;
		}
	}
	return true;
}

bool AreSameTransformOverrides(
	const FUnityPrefabTransformOverrideData& Left,
	const FUnityPrefabTransformOverrideData& Right)
{
	if (Left.LocalPositionMask != Right.LocalPositionMask ||
		Left.LocalRotationMask != Right.LocalRotationMask ||
		Left.LocalScaleMask != Right.LocalScaleMask)
	{
		return false;
	}
	for (int32 Component = 0; Component < 3; ++Component)
	{
		const uint8 Bit = static_cast<uint8>(1u << Component);
		if (((Left.LocalPositionMask & Bit) != 0 &&
			 !FMath::IsNearlyEqual(
				 Left.LocalPosition[Component],
				 Right.LocalPosition[Component],
				 1.0e-9)) ||
			((Left.LocalScaleMask & Bit) != 0 &&
			 !FMath::IsNearlyEqual(
				 Left.LocalScale[Component],
				 Right.LocalScale[Component],
				 1.0e-9)))
		{
			return false;
		}
	}
	if (Left.LocalRotationMask == 0x0f)
	{
		const FQuat LeftRotation(
			Left.LocalRotation.X,
			Left.LocalRotation.Y,
			Left.LocalRotation.Z,
			Left.LocalRotation.W);
		const FQuat RightRotation(
			Right.LocalRotation.X,
			Right.LocalRotation.Y,
			Right.LocalRotation.Z,
			Right.LocalRotation.W);
		return LeftRotation.SizeSquared() > UE_SMALL_NUMBER &&
			RightRotation.SizeSquared() > UE_SMALL_NUMBER &&
			FQuat::ErrorAutoNormalize(
				LeftRotation,
				RightRotation) <= 1.0e-9;
	}
	for (int32 Component = 0; Component < 4; ++Component)
	{
		const uint8 Bit = static_cast<uint8>(1u << Component);
		if ((Left.LocalRotationMask & Bit) != 0 &&
			!FMath::IsNearlyEqual(
				Left.LocalRotation[Component],
				Right.LocalRotation[Component],
				1.0e-9))
		{
			return false;
		}
	}
	return true;
}

bool AreSameCombinedModelPlacementCarriers(
	const FUnityPrefabRendererData& Left,
	const FUnityPrefabRendererData& Right)
{
	return Left.Source && Right.Source &&
		Left.bSynthesizedFromModelPrefab &&
		Right.bSynthesizedFromModelPrefab &&
		!Left.Source->UnityGuid.IsEmpty() &&
		Left.Source->UnityGuid.Equals(
			Right.Source->UnityGuid,
			ESearchCase::IgnoreCase) &&
		!Left.Mesh.Guid.IsEmpty() &&
		Left.Mesh.Guid.Equals(
			Right.Mesh.Guid,
			ESearchCase::IgnoreCase) &&
		!Left.PrefabInstanceIdentity.IsEmpty() &&
		Left.PrefabInstanceIdentity.Equals(
		Right.PrefabInstanceIdentity,
		ESearchCase::IgnoreCase);
}

bool AreSameQuaternionVectors(
	const FVector4& Left,
	const FVector4& Right)
{
	const FQuat LeftQuat(Left.X, Left.Y, Left.Z, Left.W);
	const FQuat RightQuat(Right.X, Right.Y, Right.Z, Right.W);
	return LeftQuat.SizeSquared() > UE_SMALL_NUMBER &&
		RightQuat.SizeSquared() > UE_SMALL_NUMBER &&
		FQuat::ErrorAutoNormalize(LeftQuat, RightQuat) <= 1.0e-9;
}

bool AreEquivalentCombinedModelPlacementCarriers(
	const FUnityPrefabRendererData& Left,
	const FUnityPrefabRendererData& Right)
{
	return AreSameCombinedModelPlacementCarriers(Left, Right) &&
		Left.Mesh.FileId == Right.Mesh.FileId &&
		Left.bHasResolvedFinalVisibility ==
			Right.bHasResolvedFinalVisibility &&
		Left.bActive == Right.bActive &&
		Left.bRendererEnabled == Right.bRendererEnabled &&
		Left.bHasBaselineRendererState ==
			Right.bHasBaselineRendererState &&
		(!Left.bHasBaselineRendererState ||
		 (Left.bBaselineActive == Right.bBaselineActive &&
		  Left.bBaselineRendererEnabled ==
			  Right.bBaselineRendererEnabled)) &&
		Left.bHasPrefabTransform == Right.bHasPrefabTransform &&
		(!Left.bHasPrefabTransform ||
		 (Left.PrefabPosition.Equals(Right.PrefabPosition, 1.0e-9) &&
		  AreSameQuaternionVectors(
			  Left.PrefabRotation,
			  Right.PrefabRotation) &&
		  Left.PrefabScale.Equals(Right.PrefabScale, 1.0e-9))) &&
		Left.bHasPrefabAttachmentTransform ==
			Right.bHasPrefabAttachmentTransform &&
		(!Left.bHasPrefabAttachmentTransform ||
		 (AreSameUnityObjectRefs(
			  Left.PrefabAttachmentSourceObject,
			  Right.PrefabAttachmentSourceObject) &&
		  Left.PrefabAttachmentInstanceIdentity.Equals(
			  Right.PrefabAttachmentInstanceIdentity,
			  ESearchCase::IgnoreCase) &&
		  Left.PrefabAttachmentPosition.Equals(
			  Right.PrefabAttachmentPosition,
			  1.0e-9) &&
		  AreSameQuaternionVectors(
			  Left.PrefabAttachmentRotation,
			  Right.PrefabAttachmentRotation) &&
		  Left.PrefabAttachmentScale.Equals(
			  Right.PrefabAttachmentScale,
			  1.0e-9))) &&
		Left.AnimatorAvatarGuid.Equals(
			Right.AnimatorAvatarGuid,
			ESearchCase::IgnoreCase);
}

}

bool HasUnityPrefabAliasEffectiveState(
	const FUnityPrefabObjectAliasData& Alias)
{
	return !Alias.LightProperties.IsEmpty() || Alias.bRemoved || Alias.bHasMeshReference || Alias.bHasBoneReferences || Alias.bHasRootBoneReference || Alias.bHasActiveOverride ||
		Alias.bHasPrefabActiveOverride ||
		Alias.bHasRendererEnabledOverride ||
		Alias.bHasPrefabRendererEnabledOverride ||
		!Alias.MaterialOverrides.IsEmpty() ||
		!Alias.MaterialCopiedSourceIndices.IsEmpty() ||
		!Alias.BlendShapeOverrides.IsEmpty() ||
		Alias.bHasMaterialArraySizeOverride ||
		Alias.bHasBlendShapeArraySizeOverride ||
		Alias.TransformOverride.HasAnyOverride() ||
		Alias.HasPrefabTransformModification() ||
		Alias.bHasAnimatorAvatarOverride || Alias.bHasAnimatorControllerOverride ||
		Alias.SecondaryMotion.bPresent;
}

bool AreUnityPrefabAliasEffectiveStatesEquivalent(
	const FUnityPrefabObjectAliasData& Left,
	const FUnityPrefabObjectAliasData& Right)
{
	if (!Left.LightProperties.OrderIndependentCompareEqual(Right.LightProperties)) { return false; }
	if (!Left.SecondaryMotion.Equals(Right.SecondaryMotion)) { return false; }
	if (Left.bRemoved != Right.bRemoved || Left.bHasMeshReference != Right.bHasMeshReference ||
		Left.bHasBoneReferences != Right.bHasBoneReferences || Left.bHasRootBoneReference != Right.bHasRootBoneReference ||
		!AreSameUnityObjectRefs(Left.MeshReference, Right.MeshReference) ||
		!AreSameUnityObjectRefs(Left.RootBoneReference, Right.RootBoneReference) || Left.BoneReferences.Num() != Right.BoneReferences.Num()) { return false; }
	for (int32 I = 0; I < Left.BoneReferences.Num(); ++I)
	{
		if (!AreSameUnityObjectRefs(Left.BoneReferences[I], Right.BoneReferences[I])) { return false; }
	}
	return Left.bHasActiveOverride == Right.bHasActiveOverride &&
		(!Left.bHasActiveOverride || Left.bActive == Right.bActive) &&
		Left.bHasPrefabActiveOverride == Right.bHasPrefabActiveOverride &&
		Left.bHasRendererEnabledOverride ==
			Right.bHasRendererEnabledOverride &&
		(!Left.bHasRendererEnabledOverride ||
		 Left.bRendererEnabled == Right.bRendererEnabled) &&
		Left.bHasPrefabRendererEnabledOverride ==
			Right.bHasPrefabRendererEnabledOverride &&
		Left.bHasMaterialArraySizeOverride ==
			Right.bHasMaterialArraySizeOverride &&
		(!Left.bHasMaterialArraySizeOverride ||
		 Left.MaterialArraySizeOverride == Right.MaterialArraySizeOverride) &&
		Left.bHasBlendShapeArraySizeOverride ==
			Right.bHasBlendShapeArraySizeOverride &&
		(!Left.bHasBlendShapeArraySizeOverride ||
		 Left.BlendShapeArraySizeOverride == Right.BlendShapeArraySizeOverride) &&
		AreSameUnityObjectRefMaps(
			Left.MaterialOverrides,
			Right.MaterialOverrides) &&
		AreSameIntMaps(
			Left.MaterialCopiedSourceIndices,
			Right.MaterialCopiedSourceIndices) &&
		AreSameFloatMaps(
			Left.BlendShapeOverrides,
			Right.BlendShapeOverrides) &&
		AreSameTransformOverrides(
			Left.TransformOverride,
			Right.TransformOverride) &&
		Left.PrefabModifiedLocalPositionMask ==
			Right.PrefabModifiedLocalPositionMask &&
		Left.PrefabModifiedLocalRotationMask ==
			Right.PrefabModifiedLocalRotationMask &&
		Left.PrefabModifiedLocalScaleMask ==
			Right.PrefabModifiedLocalScaleMask &&
		Left.bHasAnimatorControllerOverride == Right.bHasAnimatorControllerOverride &&
		(!Left.bHasAnimatorControllerOverride || AreSameUnityObjectRefs(Left.AnimatorController, Right.AnimatorController)) &&
		Left.bHasAnimatorAvatarOverride ==
			Right.bHasAnimatorAvatarOverride &&
		(!Left.bHasAnimatorAvatarOverride ||
		 Left.AnimatorAvatarGuid.Equals(
			 Right.AnimatorAvatarGuid,
			 ESearchCase::IgnoreCase));
}

void CopyUnityPrefabAliasEffectiveState(
	const FUnityPrefabObjectAliasData& Source,
	FUnityPrefabObjectAliasData& Destination)
{
	Destination.LightProperties = Source.LightProperties;
	Destination.bRemoved = Source.bRemoved;
	Destination.bHasMeshReference = Source.bHasMeshReference; Destination.MeshReference = Source.MeshReference;
	Destination.bHasBoneReferences = Source.bHasBoneReferences; Destination.BoneReferences = Source.BoneReferences;
	Destination.bHasRootBoneReference = Source.bHasRootBoneReference; Destination.RootBoneReference = Source.RootBoneReference;
	Destination.bActive = Source.bActive;
	Destination.bHasActiveOverride = Source.bHasActiveOverride;
	Destination.bHasPrefabActiveOverride = Source.bHasPrefabActiveOverride;
	Destination.bRendererEnabled = Source.bRendererEnabled;
	Destination.bHasRendererEnabledOverride =
		Source.bHasRendererEnabledOverride;
	Destination.bHasPrefabRendererEnabledOverride =
		Source.bHasPrefabRendererEnabledOverride;
	Destination.MaterialOverrides = Source.MaterialOverrides;
	Destination.MaterialCopiedSourceIndices =
		Source.MaterialCopiedSourceIndices;
	Destination.BlendShapeOverrides = Source.BlendShapeOverrides;
	Destination.bHasMaterialArraySizeOverride =
		Source.bHasMaterialArraySizeOverride;
	Destination.MaterialArraySizeOverride =
		Source.MaterialArraySizeOverride;
	Destination.bHasBlendShapeArraySizeOverride =
		Source.bHasBlendShapeArraySizeOverride;
	Destination.BlendShapeArraySizeOverride =
		Source.BlendShapeArraySizeOverride;
	Destination.TransformOverride = Source.TransformOverride;
	Destination.PrefabModifiedLocalPositionMask =
		Source.PrefabModifiedLocalPositionMask;
	Destination.PrefabModifiedLocalRotationMask =
		Source.PrefabModifiedLocalRotationMask;
	Destination.PrefabModifiedLocalScaleMask =
		Source.PrefabModifiedLocalScaleMask;
	Destination.AnimatorAvatarGuid = Source.AnimatorAvatarGuid;
	Destination.bHasAnimatorAvatarOverride =
		Source.bHasAnimatorAvatarOverride;
	Destination.AnimatorController = Source.AnimatorController;
	Destination.bHasAnimatorControllerOverride = Source.bHasAnimatorControllerOverride;
	Destination.SecondaryMotion = Source.SecondaryMotion;
}

bool AreUnityPrefabRendererAliasesSemanticallyEquivalent(
	const FUnityPrefabObjectAliasData& Left,
	const FUnityPrefabObjectAliasData& Right)
{
	return Left.Kind == EUnityPrefabObjectKind::Renderer &&
		Right.Kind == EUnityPrefabObjectKind::Renderer &&
		!Left.bAmbiguous && !Right.bAmbiguous &&
		AreSameUnityObjectRefs(
			Left.CanonicalGameObject,
			Right.CanonicalGameObject) &&
		Left.bHasResolvedHierarchyActive ==
			Right.bHasResolvedHierarchyActive &&
		Left.bHierarchyActive == Right.bHierarchyActive &&
		Left.bHierarchyHasPrefabActiveOverride ==
			Right.bHierarchyHasPrefabActiveOverride &&
		AreUnityPrefabAliasEffectiveStatesEquivalent(Left, Right) &&
		Left.bHasKnownMaterialArrayBaselineSize ==
			Right.bHasKnownMaterialArrayBaselineSize &&
		(!Left.bHasKnownMaterialArrayBaselineSize ||
		 Left.KnownMaterialArrayBaselineSize ==
			 Right.KnownMaterialArrayBaselineSize) &&
		Left.bHasKnownBlendShapeArrayBaselineSize ==
			Right.bHasKnownBlendShapeArrayBaselineSize &&
		(!Left.bHasKnownBlendShapeArrayBaselineSize ||
		 Left.KnownBlendShapeArrayBaselineSize ==
			 Right.KnownBlendShapeArrayBaselineSize);
}

const FUnityPrefabObjectAliasData*
FUnityCombinedModelPrefabPlacementState::FindRendererAlias(
	int64 CanonicalRendererFileId) const
{
	if (CanonicalRendererFileId == 0 ||
		AmbiguousCanonicalRendererFileIds.Contains(CanonicalRendererFileId))
	{
		return nullptr;
	}
	const FUnityPrefabObjectAliasData* const* Alias =
		RendererAliasesByCanonicalFileId.Find(CanonicalRendererFileId);
	return Alias ? *Alias : nullptr;
}

TArray<const FUnityPrefabObjectAliasData*>
FUnityCombinedModelPrefabPlacementState::GetRendererAliases() const
{
	TArray<const FUnityPrefabObjectAliasData*> Result;
	RendererAliasesByCanonicalFileId.GenerateValueArray(Result);
	Result.Sort([](
		const FUnityPrefabObjectAliasData& Left,
		const FUnityPrefabObjectAliasData& Right)
	{
		return Left.CanonicalFileId < Right.CanonicalFileId;
	});
	return Result;
}

bool FUnityCombinedModelPrefabPlacementState::IsPlacementCarrier(
	const FUnityPrefabRendererData* Renderer) const
{
	return Carrier && Renderer &&
		AreSameCombinedModelPlacementCarriers(*Carrier, *Renderer);
}

bool BuildUnityCombinedModelPrefabPlacementState(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Carrier,
	FUnityCombinedModelPrefabPlacementState& OutState)
{
	OutState = FUnityCombinedModelPrefabPlacementState();
	if (!Carrier || !Carrier->Source ||
		!Carrier->bSynthesizedFromModelPrefab ||
		Carrier->Source->UnityGuid.IsEmpty() ||
		Carrier->Mesh.Guid.IsEmpty() ||
		Carrier->PrefabInstanceIdentity.IsEmpty())
	{
		return false;
	}

	OutState.Carrier = Carrier;
	OutState.AssetGuid = Carrier->Source->UnityGuid;
	OutState.ModelGuid = Carrier->Mesh.Guid;
	OutState.PrefabInstanceIdentity = Carrier->PrefabInstanceIdentity;

	for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.Kind != EUnityPrefabObjectKind::Renderer ||
			Alias.CanonicalFileId == 0 ||
			!Alias.AssetGuid.Equals(
				OutState.AssetGuid,
				ESearchCase::IgnoreCase) ||
			!Alias.CanonicalGuid.Equals(
				OutState.ModelGuid,
				ESearchCase::IgnoreCase) ||
			!Alias.PrefabInstanceIdentity.Equals(
				OutState.PrefabInstanceIdentity,
				ESearchCase::IgnoreCase))
		{
			continue;
		}

		const int64 RendererFileId = Alias.CanonicalFileId;
		if (Alias.bAmbiguous ||
			OutState.AmbiguousCanonicalRendererFileIds.Contains(RendererFileId))
		{
			OutState.RendererAliasesByCanonicalFileId.Remove(RendererFileId);
			OutState.AmbiguousCanonicalRendererFileIds.Add(RendererFileId);
			continue;
		}
		if (const FUnityPrefabObjectAliasData* const* Existing =
			OutState.RendererAliasesByCanonicalFileId.Find(RendererFileId))
		{
			if (!*Existing ||
				!AreUnityPrefabRendererAliasesSemanticallyEquivalent(
					**Existing,
					Alias))
			{
				OutState.RendererAliasesByCanonicalFileId.Remove(RendererFileId);
				OutState.AmbiguousCanonicalRendererFileIds.Add(RendererFileId);
			}
			continue;
		}
		OutState.RendererAliasesByCanonicalFileId.Add(RendererFileId, &Alias);
	}

	return true;
}

EUnityCombinedModelPrefabPlacementResolution ResolveUnityCombinedModelPrefabPlacementState(
	const FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& ModelGuid,
	FUnityCombinedModelPrefabPlacementState& OutState)
{
	OutState = FUnityCombinedModelPrefabPlacementState();
	if (ModelGuid.IsEmpty())
	{
		return EUnityCombinedModelPrefabPlacementResolution::Missing;
	}

	const FUnityPrefabRendererData* Carrier = nullptr;
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer || !Renderer->bSynthesizedFromModelPrefab ||
			!Renderer->Mesh.Guid.Equals(ModelGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		if (Carrier &&
			!AreEquivalentCombinedModelPlacementCarriers(*Carrier, *Renderer))
		{
			return EUnityCombinedModelPrefabPlacementResolution::Ambiguous;
		}
		Carrier = Renderer;
	}
	if (!Carrier)
	{
		return EUnityCombinedModelPrefabPlacementResolution::Missing;
	}
	return BuildUnityCombinedModelPrefabPlacementState(Context, Carrier, OutState)
		? EUnityCombinedModelPrefabPlacementResolution::Unique
		: EUnityCombinedModelPrefabPlacementResolution::Ambiguous;
}

bool ResolveUnityPrefabAliasFinalVisibility(
	const FUnityPrefabObjectAliasData& Alias,
	bool& bOutVisible)
{
	bOutVisible = true;
	if (Alias.bAmbiguous || Alias.Kind != EUnityPrefabObjectKind::Renderer)
	{
		return false;
	}
	if (Alias.bSourceMeshReplaced)
	{
		// The Renderer draws another mesh (or none), never its node's own geometry.
		bOutVisible = false;
		return true;
	}
	if (Alias.bHasResolvedHierarchyActive)
	{
		bOutVisible = Alias.bHierarchyActive && Alias.bRendererEnabled;
		return true;
	}
	if (!Alias.bRendererEnabled)
	{
		// A disabled Renderer is hidden regardless of an unresolved ancestor.
		bOutVisible = false;
		return true;
	}
	return false;
}

bool BuildUnityPrefabAliasBlendShapeWeights(
	const FUnityPrefabObjectAliasData& Alias,
	TArray<float>& OutWeights)
{
	constexpr int32 MaxDenseBlendShapeWeightCount = 1000000;
	OutWeights.Reset();
	if (Alias.bAmbiguous || Alias.Kind != EUnityPrefabObjectKind::Renderer ||
		(!Alias.bHasBlendShapeArraySizeOverride &&
		 Alias.BlendShapeOverrides.IsEmpty()))
	{
		return false;
	}

	if (Alias.bHasBlendShapeArraySizeOverride &&
		(Alias.BlendShapeArraySizeOverride < 0 ||
		 Alias.BlendShapeArraySizeOverride > MaxDenseBlendShapeWeightCount))
	{
		return false;
	}
	int32 ArraySize = Alias.bHasBlendShapeArraySizeOverride
		? Alias.BlendShapeArraySizeOverride
		: (Alias.bHasKnownBlendShapeArrayBaselineSize
			? FMath::Max(Alias.KnownBlendShapeArrayBaselineSize, 0)
			: 0);
	for (const TPair<int32, float>& Pair : Alias.BlendShapeOverrides)
	{
		if (Pair.Key < 0 || Pair.Key >= MaxDenseBlendShapeWeightCount ||
			!FMath::IsFinite(Pair.Value))
		{
			return false;
		}
		ArraySize = FMath::Max(ArraySize, Pair.Key + 1);
	}
	if (ArraySize > MaxDenseBlendShapeWeightCount)
	{
		return false;
	}
	OutWeights.SetNumZeroed(ArraySize);
	for (const TPair<int32, float>& Pair : Alias.BlendShapeOverrides)
	{
		if (OutWeights.IsValidIndex(Pair.Key))
		{
			OutWeights[Pair.Key] = Pair.Value;
		}
	}
	return true;
}
