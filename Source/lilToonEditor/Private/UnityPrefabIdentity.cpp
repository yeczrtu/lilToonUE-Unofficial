#include "UnityPrefabParser.h"

#include "UnityModelMetaParser.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityYamlPrimitives.h"
#include "Misc/Paths.h"

#include <initializer_list>

#include "UnityPrefabInternal.h"

int64 MakeUnityPrefabComposedFileId(int64 SourceFileId, int64 PrefabInstanceFileId)
{
	// In Prefab files (nested instances and Variants) Unity names an object of a
	// PrefabInstance by XOR-ing both fileIDs as 64-bit patterns and clearing the
	// sign bit. Scene files allocate their own fileIDs instead, so a scene's
	// stripped blocks are the only authority there. Measured on Unity-written
	// files in Unity 2022.3. Forward composition avoids the
	// ambiguity of trying to reverse a negative source fileID.
	const uint64 Composed =
		(static_cast<uint64>(SourceFileId) ^ static_cast<uint64>(PrefabInstanceFileId)) &
		0x7fffffffffffffffull;
	return static_cast<int64>(Composed);
}

FString MakeUnityPrefabTargetKey(const FString& Guid, int64 FileId)
{
	if (Guid.IsEmpty() || FileId == 0)
	{
		return FString();
	}
	return Guid.ToLower() + TEXT(":") + LexToString(FileId);
}

FString MakeUnityPrefabTargetKey(const FUnityObjectRefLite& Ref)
{
	return MakeUnityPrefabTargetKey(Ref.Guid, Ref.FileId);
}

void AddUnityPrefabTargetKey(TArray<FString>& Keys, const FString& Guid, int64 FileId)
{
	const FString Key = MakeUnityPrefabTargetKey(Guid, FileId);
	if (!Key.IsEmpty())
	{
		Keys.AddUnique(Key);
	}
}

FString MakeUnityPrefabInstanceSegment(const FString& OuterPrefabGuid, int64 PrefabInstanceFileId)
{
	if (OuterPrefabGuid.IsEmpty() || PrefabInstanceFileId == 0)
	{
		return FString();
	}
	return OuterPrefabGuid.ToLower() + TEXT(":") + LexToString(PrefabInstanceFileId);
}

FString AppendUnityPrefabInstanceIdentity(
	const FString& InnerIdentity,
	const FString& OuterPrefabGuid,
	int64 PrefabInstanceFileId)
{
	const FString Segment = MakeUnityPrefabInstanceSegment(OuterPrefabGuid, PrefabInstanceFileId);
	if (Segment.IsEmpty())
	{
		return InnerIdentity;
	}
	return InnerIdentity.IsEmpty() ? Segment : InnerIdentity + TEXT(">") + Segment;
}

FQuat MakeUnityTransformQuat(const FVector4& Rotation)
{
	return FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W).GetNormalized();
}

FVector4 MakeUnityTransformQuatVector(const FQuat& Rotation)
{
	const FQuat NormalizedRotation = Rotation.GetNormalized();
	return FVector4(NormalizedRotation.X, NormalizedRotation.Y, NormalizedRotation.Z, NormalizedRotation.W);
}

FTransform MakeUnityTransform(const FVector& Position, const FVector4& Rotation, const FVector& Scale)
{
	return FTransform(MakeUnityTransformQuat(Rotation), Position, Scale);
}

void StoreUnityTransform(const FTransform& Transform, FVector& OutPosition, FVector4& OutRotation, FVector& OutScale)
{
	OutPosition = Transform.GetTranslation();
	OutRotation = MakeUnityTransformQuatVector(Transform.GetRotation());
	OutScale = Transform.GetScale3D();
}

void SetUnityTransformOverrideComponent(
	FUnityPrefabTransformOverrideData& Override,
	int32 TransformGroup,
	int32 ComponentIndex,
	float Value)
{
	const uint8 ComponentMask = uint8(1u << ComponentIndex);
	switch (TransformGroup)
	{
	case 0:
		if (ComponentIndex == 0) Override.LocalPosition.X = Value;
		else if (ComponentIndex == 1) Override.LocalPosition.Y = Value;
		else if (ComponentIndex == 2) Override.LocalPosition.Z = Value;
		Override.LocalPositionMask |= ComponentMask;
		break;
	case 1:
		if (ComponentIndex == 0) Override.LocalRotation.X = Value;
		else if (ComponentIndex == 1) Override.LocalRotation.Y = Value;
		else if (ComponentIndex == 2) Override.LocalRotation.Z = Value;
		else if (ComponentIndex == 3) Override.LocalRotation.W = Value;
		Override.LocalRotationMask |= ComponentMask;
		break;
	case 2:
		if (ComponentIndex == 0) Override.LocalScale.X = Value;
		else if (ComponentIndex == 1) Override.LocalScale.Y = Value;
		else if (ComponentIndex == 2) Override.LocalScale.Z = Value;
		Override.LocalScaleMask |= ComponentMask;
		break;
	default:
		break;
	}
}

void ApplyUnityPrefabMaterialOverride(FUnityPrefabRendererData& Renderer, int32 MaterialIndex, const FUnityObjectRefLite& MaterialRef)
{
	if (MaterialIndex < 0)
	{
		return;
	}

	// The parser appends serialized list elements through this helper (index ==
	// Num()). A larger index only reaches here when the array length is unknown;
	// that gap is filled with the last element as a fallback, not as a Unity rule
	// (Unity ignores data past a known array end).
	const FUnityObjectRefLite PreviousLastMaterial = Renderer.Materials.IsEmpty()
		? FUnityObjectRefLite()
		: Renderer.Materials.Last();
	while (Renderer.Materials.Num() <= MaterialIndex)
	{
		Renderer.Materials.Add(PreviousLastMaterial);
	}
	Renderer.Materials[MaterialIndex] = MaterialRef;
	Renderer.SerializedMaterialIndices.Add(MaterialIndex);
}

bool IsUnityModelSourceGuidForPrefabSynthesis(const FlilToonUnityPackageImportContext& Context, const FString& SourceGuid)
{
	if (SourceGuid.IsEmpty())
	{
		return false;
	}

	FUnityPackageFileEntry* SourceEntry = nullptr;
	if (FUnityPackageFileEntry* const* ExactEntry =
		Context.EntriesByGuid.Find(SourceGuid))
	{
		SourceEntry = *ExactEntry;
	}
	if (!SourceEntry)
	{
		for (const TPair<FString, FUnityPackageFileEntry*>& Pair :
			Context.EntriesByGuid)
		{
			if (Pair.Key.Equals(SourceGuid, ESearchCase::IgnoreCase))
			{
				SourceEntry = Pair.Value;
				break;
			}
		}
	}
	if (!SourceEntry)
	{
		return false;
	}

	const FString Extension = SourceEntry->Extension.ToLower();
	return Extension == TEXT("fbx") ||
		Extension == TEXT("obj") ||
		Extension == TEXT("blend") ||
		Extension == TEXT("dae");
}

bool BuildUnityPrefabRootTransformOverride(
	const FUnityPrefabVariantData& Variant,
	const FUnityPrefabRendererData& BaseRenderer,
	FUnityPrefabTransformOverrideData& OutOverride)
{
	OutOverride = FUnityPrefabTransformOverrideData();
	TArray<FString> TargetKeys = BaseRenderer.PrefabRootTransformTargetKeys;
	AddUnityPrefabTargetKey(TargetKeys, Variant.SourcePrefabGuid, BaseRenderer.PrefabRootTransformFileId);
	for (const FUnityPrefabTransformComponentOverrideData& Component :
		 Variant.OrderedTransformOverrides)
	{
		FUnityObjectRefLite Target = Component.Target;
		if (Target.Guid.IsEmpty())
		{
			Target.Guid = Variant.SourcePrefabGuid;
		}
		const FString TargetKey = MakeUnityPrefabTargetKey(Target);
		if (!TargetKeys.Contains(TargetKey))
		{
			continue;
		}
		OutOverride.Target = Component.Target;
		SetUnityTransformOverrideComponent(
			OutOverride,
			Component.TransformGroup,
			Component.ComponentIndex,
			Component.Value);
	}
	return OutOverride.HasAnyOverride();
}

void ApplyUnityTransformOverride(
	const FUnityPrefabTransformOverrideData& Override,
	FVector& InOutPosition,
	FVector4& InOutRotation,
	FVector& InOutScale)
{
	if ((Override.LocalPositionMask & 1u) != 0) InOutPosition.X = Override.LocalPosition.X;
	if ((Override.LocalPositionMask & 2u) != 0) InOutPosition.Y = Override.LocalPosition.Y;
	if ((Override.LocalPositionMask & 4u) != 0) InOutPosition.Z = Override.LocalPosition.Z;
	if ((Override.LocalRotationMask & 1u) != 0) InOutRotation.X = Override.LocalRotation.X;
	if ((Override.LocalRotationMask & 2u) != 0) InOutRotation.Y = Override.LocalRotation.Y;
	if ((Override.LocalRotationMask & 4u) != 0) InOutRotation.Z = Override.LocalRotation.Z;
	if ((Override.LocalRotationMask & 8u) != 0) InOutRotation.W = Override.LocalRotation.W;
	if ((Override.LocalScaleMask & 1u) != 0) InOutScale.X = Override.LocalScale.X;
	if ((Override.LocalScaleMask & 2u) != 0) InOutScale.Y = Override.LocalScale.Y;
	if ((Override.LocalScaleMask & 4u) != 0) InOutScale.Z = Override.LocalScale.Z;
}

bool IsUnityTransformScaleInvertible(const FVector& Scale)
{
	return FMath::Abs(Scale.X) > UE_SMALL_NUMBER &&
		FMath::Abs(Scale.Y) > UE_SMALL_NUMBER &&
		FMath::Abs(Scale.Z) > UE_SMALL_NUMBER;
}

void ApplyUnityPrefabInstanceTransform(
	const FUnityPrefabVariantData& Variant,
	const FUnityPrefabRendererData& BaseRenderer,
	FUnityPrefabRendererData& VariantRenderer)
{
	FUnityPrefabTransformOverrideData RootOverride;
	const bool bHasRootOverride = BuildUnityPrefabRootTransformOverride(
		Variant,
		BaseRenderer,
		RootOverride);

	FVector SourceRootPosition = BaseRenderer.PrefabRootDefaultPosition;
	FVector4 SourceRootRotation = BaseRenderer.PrefabRootDefaultRotation;
	FVector SourceRootScale = BaseRenderer.PrefabRootDefaultScale;
	FVector PlacedRootPosition = SourceRootPosition;
	FVector4 PlacedRootRotation = SourceRootRotation;
	FVector PlacedRootScale = SourceRootScale;
	if (bHasRootOverride)
	{
		ApplyUnityTransformOverride(
			RootOverride,
			PlacedRootPosition,
			PlacedRootRotation,
			PlacedRootScale);
	}

	const bool bHasSourceRoot = BaseRenderer.bHasPrefabRootDefaultTransform;
	const bool bCanReplaceSourceRoot = bHasSourceRoot && IsUnityTransformScaleInvertible(SourceRootScale);
	const FTransform SourceRootTransform = MakeUnityTransform(SourceRootPosition, SourceRootRotation, SourceRootScale);
	const FTransform PlacedRootTransform = MakeUnityTransform(PlacedRootPosition, PlacedRootRotation, PlacedRootScale);
	FTransform ResultTransform = BaseRenderer.bHasPrefabTransform
		? MakeUnityTransform(BaseRenderer.PrefabPosition, BaseRenderer.PrefabRotation, BaseRenderer.PrefabScale)
		: (bHasSourceRoot ? SourceRootTransform : FTransform::Identity);
	FTransform AttachmentTransform = BaseRenderer.bHasPrefabAttachmentTransform
		? MakeUnityTransform(
			BaseRenderer.PrefabAttachmentPosition,
			BaseRenderer.PrefabAttachmentRotation,
			BaseRenderer.PrefabAttachmentScale)
		: FTransform::Identity;

	if (bCanReplaceSourceRoot)
	{
		// Unity's PrefabInstance root values replace the source root's local TRS.
		// Preserve only the renderer-to-root relative transform; multiplying the
		// placed root onto the full source transform would apply source defaults twice.
		const FTransform RendererRelativeToSourceRoot = ResultTransform * SourceRootTransform.Inverse();
		ResultTransform = RendererRelativeToSourceRoot * PlacedRootTransform;
		if (BaseRenderer.bHasPrefabAttachmentTransform)
		{
			const FTransform AttachmentRelativeToSourceRoot =
				AttachmentTransform * SourceRootTransform.Inverse();
			AttachmentTransform = AttachmentRelativeToSourceRoot * PlacedRootTransform;
		}
	}
	if (Variant.bHasResolvedTransformParent)
	{
		const FTransform ParentTransform = MakeUnityTransform(
			Variant.ResolvedTransformParentPosition,
			Variant.ResolvedTransformParentRotation,
			Variant.ResolvedTransformParentScale);
		ResultTransform = ResultTransform * ParentTransform;
	}

	if (BaseRenderer.bHasPrefabTransform || bCanReplaceSourceRoot || Variant.bHasResolvedTransformParent)
	{
		VariantRenderer.bHasPrefabTransform = true;
		StoreUnityTransform(
			ResultTransform,
			VariantRenderer.PrefabPosition,
			VariantRenderer.PrefabRotation,
			VariantRenderer.PrefabScale);
	}
	if (BaseRenderer.bHasPrefabAttachmentTransform)
	{
		VariantRenderer.PrefabAttachmentSourceObject =
			BaseRenderer.PrefabAttachmentSourceObject;
		VariantRenderer.PrefabAttachmentInstanceIdentity =
			AppendUnityPrefabInstanceIdentity(
				BaseRenderer.PrefabAttachmentInstanceIdentity,
				Variant.Source ? Variant.Source->UnityGuid : FString(),
				Variant.PrefabInstanceFileId);
		VariantRenderer.bHasPrefabAttachmentTransform = true;
		StoreUnityTransform(
			AttachmentTransform,
			VariantRenderer.PrefabAttachmentPosition,
			VariantRenderer.PrefabAttachmentRotation,
			VariantRenderer.PrefabAttachmentScale);
	}

	if (Variant.ResolvedTransformParentSourceObject.IsValid())
	{
		// ResultTransform stops at the stripped imported-model Transform. Keep a
		// stable copy in that source object's local space: later prefab variants
		// may add actor-root transforms, but they must not turn a bone-local child
		// back into a root-relative component.
		VariantRenderer.PrefabAttachmentSourceObject =
			Variant.ResolvedTransformParentSourceObject;
		VariantRenderer.PrefabAttachmentInstanceIdentity =
			Variant.ResolvedTransformParentInstanceIdentity;
		VariantRenderer.bHasPrefabAttachmentTransform = true;
		StoreUnityTransform(
			ResultTransform,
			VariantRenderer.PrefabAttachmentPosition,
			VariantRenderer.PrefabAttachmentRotation,
			VariantRenderer.PrefabAttachmentScale);
	}

	if (Variant.bHasOuterRootDefaultTransform)
	{
		VariantRenderer.PrefabRootTransformFileId = Variant.OuterRootTransformFileId;
		VariantRenderer.PrefabRootTransformTargetKeys.Reset();
		VariantRenderer.bHasPrefabRootDefaultTransform = true;
		VariantRenderer.PrefabRootDefaultPosition = Variant.OuterRootDefaultPosition;
		VariantRenderer.PrefabRootDefaultRotation = Variant.OuterRootDefaultRotation;
		VariantRenderer.PrefabRootDefaultScale = Variant.OuterRootDefaultScale;
	}
	else if (Variant.TransformParent.FileId == 0 && bHasSourceRoot)
	{
		// A root-level stripped Transform is the same inherited source root under
		// a new local fileID. Keep its source aliases for deeper prefab variants.
		VariantRenderer.PrefabRootTransformFileId = Variant.OuterRootTransformFileId != 0
			? Variant.OuterRootTransformFileId
			: BaseRenderer.PrefabRootTransformFileId;
		VariantRenderer.bHasPrefabRootDefaultTransform = true;
		VariantRenderer.PrefabRootDefaultPosition = PlacedRootPosition;
		VariantRenderer.PrefabRootDefaultRotation = MakeUnityTransformQuatVector(
			MakeUnityTransformQuat(PlacedRootRotation));
		VariantRenderer.PrefabRootDefaultScale = PlacedRootScale;
	}

	if (VariantRenderer.bHasPrefabRootDefaultTransform)
	{
		AddUnityPrefabTargetKey(
			VariantRenderer.PrefabRootTransformTargetKeys,
			Variant.Source ? Variant.Source->UnityGuid : FString(),
			VariantRenderer.PrefabRootTransformFileId);
		AddUnityPrefabTargetKey(
			VariantRenderer.PrefabRootTransformTargetKeys,
			Variant.OuterRootCorrespondingSourceObject.Guid,
			Variant.OuterRootCorrespondingSourceObject.FileId);
	}
}

bool FindUnityModelPrefabRootTransformTarget(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	int64& OutTransformFileId)
{
	OutTransformFileId = 0;
	const TMap<int64, FString>* ObjectPaths =
		Context.ModelObjectPathsByGuid.Find(ModelGuid);
	if (!ObjectPaths)
	{
		for (const TPair<FString, TMap<int64, FString>>& Pair :
			 Context.ModelObjectPathsByGuid)
		{
			if (Pair.Key.Equals(ModelGuid, ESearchCase::IgnoreCase))
			{
				ObjectPaths = &Pair.Value;
				break;
			}
		}
	}
	if (!ObjectPaths)
	{
		return false;
	}

	constexpr const TCHAR* ModelPrefabRootTransformPath =
		TEXT("//RootNode/root/Transform");
	for (const TPair<int64, FString>& Pair : *ObjectPaths)
	{
		if (!Pair.Value.Equals(
				ModelPrefabRootTransformPath,
				ESearchCase::CaseSensitive))
		{
			continue;
		}
		if (OutTransformFileId != 0 &&
			OutTransformFileId != Pair.Key)
		{
			OutTransformFileId = 0;
			return false;
		}
		OutTransformFileId = Pair.Key;
	}
	return OutTransformFileId != 0;
}
