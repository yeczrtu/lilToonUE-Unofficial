#include "UnityPrefabParser.h"
#include "UnityHierarchyState.h"

#include "UnityModelMetaParser.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityYamlPrimitives.h"
#include "Misc/Paths.h"
#include "lilToonUnityTransform.h"

#include <initializer_list>

#include "UnityPrefabInternal.h"
#include "UnityAnimatorDescriptor.h"
#include "UnitySecondaryMotionSchema.h"

struct FUnityParticleSystemRendererLite
{
	int64 UnityFileId = 0;
	int64 GameObjectFileId = 0;
	FUnityObjectRefLite Material;
	int32 RenderMode = 0;
	int32 RenderAlignment = 0;
	bool bEnabled = true;
};

struct FUnityParentConstraintSourceLite
{
	int64 SourceTransformFileId = 0;
	float Weight = 1.0f;
};

struct FUnityParentConstraintLite
{
	int64 GameObjectFileId = 0;
	bool bEnabled = true;
	bool bActive = false;
	float Weight = 1.0f;
	bool bAffectsAllAxes = true;
	TArray<FUnityParentConstraintSourceLite> Sources;
	TArray<FVector> TranslationOffsets;
	TArray<FVector> RotationOffsets;
};

EUnityPrefabObjectKind GetUnityPrefabObjectKind(const FString& Block)
{
	if (HasUnityYamlClass(Block, TEXT("GameObject")))
	{
		return EUnityPrefabObjectKind::GameObject;
	}
	if (HasUnityYamlClass(Block, TEXT("Transform")) ||
		HasUnityYamlClass(Block, TEXT("RectTransform")))
	{
		return EUnityPrefabObjectKind::Transform;
	}
	if (HasUnityYamlClass(Block, TEXT("MeshRenderer")) ||
		HasUnityYamlClass(Block, TEXT("SkinnedMeshRenderer")))
	{
		return EUnityPrefabObjectKind::Renderer;
	}
	if (HasUnityYamlClass(Block, TEXT("MeshFilter"))) { return EUnityPrefabObjectKind::MeshFilter; }
	if (HasUnityYamlClass(Block, TEXT("Light"))) { return EUnityPrefabObjectKind::Light; }
	if (HasUnityYamlClass(Block, TEXT("Animator")))
	{
		return EUnityPrefabObjectKind::Animator;
	}
	if (HasUnityYamlClass(Block, TEXT("MonoBehaviour"))) { return EUnityPrefabObjectKind::MonoBehaviour; }
	return EUnityPrefabObjectKind::Unknown;
}

void CaptureUnityPrefabSerializedObject(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	const FString& Block)
{
	const int64 LocalFileId = ParseUnityBlockFileId(Block);
	if (LocalFileId == 0 || Entry.UnityGuid.IsEmpty())
	{
		return;
	}
	const EUnityPrefabObjectKind Kind = GetUnityPrefabObjectKind(Block);
	if (Kind == EUnityPrefabObjectKind::Unknown)
	{
		return;
	}

	FUnityPrefabObjectAliasData Object;
	Object.AssetGuid = Entry.UnityGuid.ToLower();
	Object.LocalFileId = LocalFileId;
	Object.CanonicalGuid = Object.AssetGuid;
	Object.CanonicalFileId = LocalFileId;
	Object.Kind = Kind;
	if (Kind == EUnityPrefabObjectKind::MonoBehaviour)
	{
		Object.AnimatorDescriptor = ParseUnityAnimatorDescriptor(Block, Entry.UnityGuid);
		Object.SecondaryMotion = ParseUnitySecondaryMotionComponent(Block, Object.AssetGuid);
	}
	Object.bExplicitSerializedMapping = true;
	if (Object.Kind == EUnityPrefabObjectKind::GameObject)
	{
		Object.CanonicalGameObject.Guid = Object.AssetGuid;
		Object.CanonicalGameObject.FileId = LocalFileId;
	}
	AddUnityPrefabTargetKey(Object.TargetKeys, Object.AssetGuid, LocalFileId);

	TArray<FString> Lines;
	SplitUnityYamlLogicalLines(Block, Lines);
	bool bHasSerializedLocalPosition = false;
	bool bHasSerializedLocalRotation = false;
	bool bHasSerializedLocalScale = false;
	FVector SerializedLocalPosition = FVector::ZeroVector;
	FVector4 SerializedLocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector SerializedLocalScale = FVector::OneVector;
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.StartsWith(TEXT("m_CorrespondingSourceObject:")))
		{
			Object.CorrespondingSourceObject = ParseUnityObjectRef(Trimmed);
		}
		else if (Trimmed.StartsWith(TEXT("m_PrefabInstance:")))
		{
			Object.PrefabInstanceFileId = ParseUnityObjectRef(Trimmed).FileId;
		}
		else if (Trimmed.StartsWith(TEXT("m_GameObject:")))
		{
			Object.CanonicalGameObject = ParseUnityObjectRef(Trimmed);
			if (Object.CanonicalGameObject.FileId != 0 &&
				Object.CanonicalGameObject.Guid.IsEmpty())
			{
				Object.CanonicalGameObject.Guid = Object.AssetGuid;
			}
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Transform &&
			Trimmed.StartsWith(TEXT("m_Father:")))
		{
			Object.SerializedParentTransformFileId =
				ParseUnityObjectRef(Trimmed).FileId;
			Object.bHasSerializedParentTransform = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Transform &&
			(Trimmed.StartsWith(TEXT("m_LocalPosition:")) ||
			 Trimmed.StartsWith(TEXT("m_AnchoredPosition3D:"))))
		{
			SerializedLocalPosition = ParseUnityVector3(
				Trimmed,
				SerializedLocalPosition);
			bHasSerializedLocalPosition = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Transform &&
			Trimmed.StartsWith(TEXT("m_LocalRotation:")))
		{
			SerializedLocalRotation = ParseUnityQuaternion(
				Trimmed,
				SerializedLocalRotation);
			bHasSerializedLocalRotation = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Transform &&
			Trimmed.StartsWith(TEXT("m_LocalScale:")))
		{
			SerializedLocalScale = ParseUnityVector3(
				Trimmed,
				SerializedLocalScale);
			bHasSerializedLocalScale = true;
		}
		else if (Trimmed.StartsWith(TEXT("m_Name:")) && Object.Name.IsEmpty())
		{
			ExtractInlineValue(Trimmed, TEXT("m_Name"), Object.Name);
		}
		else if (Object.Kind == EUnityPrefabObjectKind::GameObject &&
			Trimmed.StartsWith(TEXT("m_IsActive:")))
		{
			Object.bActive = ParseUnityBoolValue(Trimmed, TEXT("m_IsActive"), true);
			Object.bHasActiveOverride = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Renderer &&
			Trimmed.StartsWith(TEXT("m_Enabled:")))
		{
			Object.bRendererEnabled = ParseUnityBoolValue(Trimmed, TEXT("m_Enabled"), true);
			Object.bHasRendererEnabledOverride = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Animator &&
			Trimmed.StartsWith(TEXT("m_Avatar:")))
		{
			Object.AnimatorAvatarGuid = ParseUnityObjectRef(Trimmed).Guid;
			Object.bHasAnimatorAvatarOverride = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Animator && Trimmed.StartsWith(TEXT("m_ApplyRootMotion:")))
		{
			FString Value; ExtractInlineValue(Trimmed, TEXT("m_ApplyRootMotion"), Value);
			Object.bAnimatorApplyRootMotion = FCString::Atoi(*Value) != 0; Object.bHasAnimatorRootMotionOverride = true;
		}
		else if (Object.Kind == EUnityPrefabObjectKind::Animator && Trimmed.StartsWith(TEXT("m_Controller:")))
		{
			Object.AnimatorController = ParseUnityObjectRef(Trimmed);
			if (Object.AnimatorController.FileId != 0 && Object.AnimatorController.Guid.IsEmpty()) { Object.AnimatorController.Guid = Entry.UnityGuid; }
			Object.bHasAnimatorControllerOverride = true;
		}
	}
	if (Object.Kind == EUnityPrefabObjectKind::Transform &&
		Object.CorrespondingSourceObject.FileId == 0 &&
		bHasSerializedLocalPosition && bHasSerializedLocalRotation && bHasSerializedLocalScale)
	{
		// Unpacked model bones have no source-object link. Keep their authored
		// local pose as the baseline inherited by any subsequent Prefab variants.
		Object.bHasSourceLocalTransform = true;
		Object.SourceLocalPosition = SerializedLocalPosition;
		Object.SourceLocalRotation = SerializedLocalRotation;
		Object.SourceLocalScale = SerializedLocalScale;
	}
	if (Object.Kind == EUnityPrefabObjectKind::Transform &&
		Object.CorrespondingSourceObject.FileId != 0)
	{
		// A Transform with a corresponding source may be serialized either as a
		// stripped identity plus PrefabInstance modifications or as a complete
		// component value. Values present in the latter form replace the inherited
		// source before the containing PrefabInstance's ordered modifications.
		Object.TransformOverride.Target = Object.CorrespondingSourceObject;
		if (bHasSerializedLocalPosition)
		{
			Object.TransformOverride.LocalPosition = SerializedLocalPosition;
			Object.TransformOverride.LocalPositionMask = 0x07;
		}
		if (bHasSerializedLocalRotation)
		{
			Object.TransformOverride.LocalRotation = SerializedLocalRotation;
			Object.TransformOverride.LocalRotationMask = 0x0f;
		}
		if (bHasSerializedLocalScale)
		{
			Object.TransformOverride.LocalScale = SerializedLocalScale;
			Object.TransformOverride.LocalScaleMask = 0x07;
		}
	}

	CaptureUnityHierarchyReferences(Object, Block);
	Context.PrefabSerializedObjects.Add(MoveTemp(Object));
}

FTransform MakeUnityLocalTransform(const FUnityPrefabTransformData& Transform)
{
	return FTransform(
		MakeUnityTransformQuat(Transform.LocalRotation),
		Transform.LocalPosition,
		Transform.LocalScale);
}

bool ResolveUnityPrefabTransformToRoot(
	int64 TransformFileId,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	FTransform& OutTransform)
{
	if (TransformFileId == 0)
	{
		return false;
	}

	TArray<const FUnityPrefabTransformData*> TransformChain;
	TSet<int64> VisitedTransforms;
	while (TransformFileId != 0 && !VisitedTransforms.Contains(TransformFileId))
	{
		VisitedTransforms.Add(TransformFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform)
		{
			return false;
		}

		TransformChain.Insert(Transform, 0);
		TransformFileId = Transform->Father.FileId;
	}

	if (TransformFileId != 0 || TransformChain.Num() == 0)
	{
		// A repeated non-zero fileID is a cycle. A partial chain is not a
		// meaningful local-to-root transform and must not be applied.
		return false;
	}

	FTransform Result = FTransform::Identity;
	for (const FUnityPrefabTransformData* Transform : TransformChain)
	{
		Result = MakeUnityLocalTransform(*Transform) * Result;
	}

	OutTransform = Result;
	return true;
}

const FUnityPrefabTransformData* FindUnityPrefabHierarchyRootTransform(
	int64 TransformFileId,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	int64& OutRootTransformFileId)
{
	OutRootTransformFileId = 0;
	const FUnityPrefabTransformData* RootTransform = nullptr;
	TSet<int64> VisitedTransforms;
	while (TransformFileId != 0 && !VisitedTransforms.Contains(TransformFileId))
	{
		VisitedTransforms.Add(TransformFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform)
		{
			OutRootTransformFileId = 0;
			return nullptr;
		}
		RootTransform = Transform;
		OutRootTransformFileId = TransformFileId;
		TransformFileId = Transform->Father.FileId;
	}
	if (TransformFileId != 0)
	{
		OutRootTransformFileId = 0;
		return nullptr;
	}
	return RootTransform;
}

bool TryClassifyUnityTransformPropertyPath(
	const FString& PropertyPath,
	int32& OutTransformGroup,
	int32& OutComponentIndex)
{
	OutTransformGroup = INDEX_NONE;
	OutComponentIndex = INDEX_NONE;
	struct FTransformProperty
	{
		const TCHAR* Path;
		int32 Group;
		int32 Component;
	};
	static const FTransformProperty TransformProperties[] = {
		{TEXT("m_LocalPosition.x"), 0, 0},
		{TEXT("m_LocalPosition.y"), 0, 1},
		{TEXT("m_LocalPosition.z"), 0, 2},
		{TEXT("m_LocalRotation.x"), 1, 0},
		{TEXT("m_LocalRotation.y"), 1, 1},
		{TEXT("m_LocalRotation.z"), 1, 2},
		{TEXT("m_LocalRotation.w"), 1, 3},
		{TEXT("m_LocalScale.x"), 2, 0},
		{TEXT("m_LocalScale.y"), 2, 1},
		{TEXT("m_LocalScale.z"), 2, 2},
	};
	for (const FTransformProperty& Property : TransformProperties)
	{
		if (PropertyPath == Property.Path)
		{
			OutTransformGroup = Property.Group;
			OutComponentIndex = Property.Component;
			return true;
		}
	}
	return false;
}

void RecordUnityTransformOverrideComponent(
	FUnityPrefabVariantData& Variant,
	const FUnityObjectRefLite& Target,
	int32 TransformGroup,
	int32 ComponentIndex,
	float Value)
{
	if (Target.FileId == 0 || TransformGroup < 0 || TransformGroup > 2 ||
		ComponentIndex < 0 || ComponentIndex > (TransformGroup == 1 ? 3 : 2))
	{
		return;
	}
	FUnityPrefabTransformComponentOverrideData& OrderedOverride =
		Variant.OrderedTransformOverrides.AddDefaulted_GetRef();
	OrderedOverride.Target = Target;
	OrderedOverride.TransformGroup = static_cast<uint8>(TransformGroup);
	OrderedOverride.ComponentIndex = static_cast<uint8>(ComponentIndex);
	OrderedOverride.Value = Value;
	if (Target.Guid.IsEmpty())
	{
		FUnityPrefabTransformOverrideData& Override = Variant.TransformOverridesByTarget.FindOrAdd(Target.FileId);
		Override.Target = Target;
		SetUnityTransformOverrideComponent(Override, TransformGroup, ComponentIndex, Value);
	}
	const FString TargetKey = MakeUnityPrefabTargetKey(Target);
	if (!TargetKey.IsEmpty())
	{
		FUnityPrefabTransformOverrideData& Override = Variant.TransformOverridesByTargetKey.FindOrAdd(TargetKey);
		Override.Target = Target;
		SetUnityTransformOverrideComponent(Override, TransformGroup, ComponentIndex, Value);
	}
}

bool IsUnityModelBoneSourceObjectForPrefabAttachment(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& SourceObject)
{
	if (!SourceObject.IsValid() ||
		SourceObject.FileId == 0 ||
		!IsUnityModelSourceGuidForPrefabSynthesis(Context, SourceObject.Guid))
	{
		return false;
	}
	const TSet<int64>* BoneTransformFileIds =
		Context.ModelBoneTransformFileIdsByGuid.Find(SourceObject.Guid);
	return BoneTransformFileIds && BoneTransformFileIds->Contains(SourceObject.FileId);
}

bool IsUnityModelPrefabAxisCorrectionTransform(const FUnityPrefabTransformData& Transform)
{
	constexpr double TransformTolerance = 1.0e-3;
	const FQuat UnityFbxAxisCorrection(-FMath::Sqrt(0.5), 0.0, 0.0, FMath::Sqrt(0.5));

	return Transform.LocalPosition.Equals(FVector::ZeroVector, TransformTolerance) &&
		Transform.LocalScale.Equals(FVector::OneVector, TransformTolerance) &&
		FQuat::ErrorAutoNormalize(MakeUnityTransformQuat(Transform.LocalRotation), UnityFbxAxisCorrection) < TransformTolerance;
}

FString BuildUnityRendererPath(
	int64 GameObjectFileId,
	const TMap<int64, FUnityPrefabGameObjectData>& GameObjects,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	const TMap<int64, int64>& GameObjectToTransform)
{
	TArray<FString> Parts;
	TSet<int64> VisitedTransforms;
	int64 TransformFileId = GameObjectToTransform.FindRef(GameObjectFileId);
	while (TransformFileId != 0 && !VisitedTransforms.Contains(TransformFileId))
	{
		VisitedTransforms.Add(TransformFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform)
		{
			break;
		}

		const FUnityPrefabGameObjectData* GameObject = GameObjects.Find(Transform->GameObject.FileId);
		if (GameObject)
		{
			Parts.Insert(GameObject->Name.IsEmpty() ? FString::Printf(TEXT("GameObject_%lld"), Transform->GameObject.FileId) : GameObject->Name, 0);
		}

		TransformFileId = Transform->Father.FileId;
	}

	if (Parts.Num() == 0)
	{
		if (const FUnityPrefabGameObjectData* GameObject = GameObjects.Find(GameObjectFileId))
		{
			return GameObject->Name;
		}
		return FString::Printf(TEXT("GameObject_%lld"), GameObjectFileId);
	}

	return FString::Join(Parts, TEXT("/"));
}

bool IsUnityGameObjectActiveInHierarchy(
	int64 GameObjectFileId,
	const TMap<int64, FUnityPrefabGameObjectData>& GameObjects,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	const TMap<int64, int64>& GameObjectToTransform)
{
	int64 TransformFileId = GameObjectToTransform.FindRef(GameObjectFileId);
	TSet<int64> VisitedTransforms;
	while (TransformFileId != 0 && !VisitedTransforms.Contains(TransformFileId))
	{
		VisitedTransforms.Add(TransformFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform)
		{
			break;
		}

		if (const FUnityPrefabGameObjectData* GameObject = GameObjects.Find(Transform->GameObject.FileId))
		{
			if (!GameObject->bActive)
			{
				return false;
			}
		}

		TransformFileId = Transform->Father.FileId;
	}

	if (TransformFileId == 0)
	{
		if (const FUnityPrefabGameObjectData* GameObject = GameObjects.Find(GameObjectFileId))
		{
			return GameObject->bActive;
		}
	}

	return true;
}

void ResolveUnityPrefabRendererHierarchy(
	const FlilToonUnityPackageImportContext& Context,
	FUnityPrefabRendererData& Renderer,
	const TMap<int64, FUnityPrefabGameObjectData>& GameObjects,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	const TMap<int64, int64>& GameObjectToTransform,
	const TMap<int64, FUnityPrefabMeshFilterData>& MeshFiltersByGameObject)
{
	if (!Renderer.Mesh.IsValid() && Renderer.GameObjectFileId != 0)
	{
		if (const FUnityPrefabMeshFilterData* MeshFilter = MeshFiltersByGameObject.Find(Renderer.GameObjectFileId))
		{
			Renderer.Mesh = MeshFilter->Mesh;
		}
	}

	Renderer.TransformFileId = 0;
	Renderer.bHasLocalTransform = false;
	Renderer.LocalPosition = FVector::ZeroVector;
	Renderer.LocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	Renderer.LocalScale = FVector::OneVector;
	Renderer.bHasPrefabTransform = false;
	Renderer.PrefabPosition = FVector::ZeroVector;
	Renderer.PrefabRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	Renderer.PrefabScale = FVector::OneVector;
	Renderer.PrefabAttachmentSourceObject = FUnityObjectRefLite();
	Renderer.PrefabAttachmentInstanceIdentity.Reset();
	Renderer.bHasPrefabAttachmentTransform = false;
	Renderer.PrefabAttachmentPosition = FVector::ZeroVector;
	Renderer.PrefabAttachmentRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	Renderer.PrefabAttachmentScale = FVector::OneVector;
	Renderer.PrefabRootTransformFileId = 0;
	Renderer.PrefabRootTransformTargetKeys.Reset();
	Renderer.bHasPrefabRootDefaultTransform = false;
	Renderer.PrefabRootDefaultPosition = FVector::ZeroVector;
	Renderer.PrefabRootDefaultRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	Renderer.PrefabRootDefaultScale = FVector::OneVector;

	if (Renderer.GameObjectFileId != 0)
	{
		Renderer.TransformFileId = GameObjectToTransform.FindRef(Renderer.GameObjectFileId);
		Renderer.RendererPath = BuildUnityRendererPath(Renderer.GameObjectFileId, GameObjects, Transforms, GameObjectToTransform);
		Renderer.bActive = IsUnityGameObjectActiveInHierarchy(Renderer.GameObjectFileId, GameObjects, Transforms, GameObjectToTransform);
		if (const FUnityPrefabTransformData* Transform = Transforms.Find(Renderer.TransformFileId))
		{
			Renderer.bHasLocalTransform = true;
			Renderer.LocalPosition = Transform->LocalPosition;
			Renderer.LocalRotation = Transform->LocalRotation;
			Renderer.LocalScale = Transform->LocalScale;
		}

		int64 RootTransformFileId = 0;
		if (const FUnityPrefabTransformData* RootTransform = FindUnityPrefabHierarchyRootTransform(
				Renderer.TransformFileId,
				Transforms,
				RootTransformFileId))
		{
			Renderer.PrefabRootTransformFileId = RootTransformFileId;
			Renderer.bHasPrefabRootDefaultTransform = true;
			Renderer.PrefabRootDefaultPosition = RootTransform->LocalPosition;
			Renderer.PrefabRootDefaultRotation = RootTransform->LocalRotation;
			Renderer.PrefabRootDefaultScale = RootTransform->LocalScale;
			AddUnityPrefabTargetKey(
				Renderer.PrefabRootTransformTargetKeys,
				Renderer.Source ? Renderer.Source->UnityGuid : FString(),
				RootTransformFileId);
			AddUnityPrefabTargetKey(
				Renderer.PrefabRootTransformTargetKeys,
				RootTransform->CorrespondingSourceObject.Guid,
				RootTransform->CorrespondingSourceObject.FileId);
		}

		if (Renderer.PrefabInstanceIdentity.IsEmpty() && Renderer.Source)
		{
			TSet<int64> VisitedTransforms;
			int64 InstanceTransformFileId = Renderer.TransformFileId;
			while (InstanceTransformFileId != 0 &&
				!VisitedTransforms.Contains(InstanceTransformFileId))
			{
				VisitedTransforms.Add(InstanceTransformFileId);
				const FUnityPrefabTransformData* InstanceTransform = Transforms.Find(InstanceTransformFileId);
				if (!InstanceTransform)
				{
					break;
				}
				if (InstanceTransform->PrefabInstanceFileId != 0)
				{
					Renderer.PrefabInstanceIdentity = AppendUnityPrefabInstanceIdentity(
						FString(),
						Renderer.Source->UnityGuid,
						InstanceTransform->PrefabInstanceFileId);
					break;
				}
				InstanceTransformFileId = InstanceTransform->Father.FileId;
			}
		}
		int64 PrefabTransformFileId = Renderer.TransformFileId;
		if (IsUnityModelSourceGuidForPrefabSynthesis(Context, Renderer.Mesh.Guid))
		{
			if (const FUnityPrefabTransformData* Transform = Transforms.Find(Renderer.TransformFileId))
			{
				if (IsUnityModelPrefabAxisCorrectionTransform(*Transform))
				{
					// Unity FBX ModelPrefabs add a renderer-local axis correction transform.
					// Unreal's FBX importer has already converted the mesh axes, so component
					// placement must start at the prefab parent to avoid double-rotating add-on FBXs.
					PrefabTransformFileId = Transform->Father.FileId;
				}
			}
		}

		FTransform PrefabTransform = FTransform::Identity;
		if (ResolveUnityPrefabTransformToRoot(PrefabTransformFileId, Transforms, PrefabTransform))
		{
			Renderer.bHasPrefabTransform = true;
			Renderer.PrefabPosition = PrefabTransform.GetTranslation();
			Renderer.PrefabRotation = MakeUnityTransformQuatVector(PrefabTransform.GetRotation());
			Renderer.PrefabScale = PrefabTransform.GetScale3D();
		}

		if (Renderer.Source)
		{
			const FUnityPrefabTransformData* PlacementTransform =
				Transforms.Find(PrefabTransformFileId);
			FTransform AttachmentTransform = FTransform::Identity;
			FUnityObjectRefLite AttachmentSourceObject;
			FString AttachmentInstanceIdentity;
			if (ResolveUnityPrefabTransformToModelAttachment(
					Context,
					*Renderer.Source,
					Context.PrefabVariants,
					PrefabTransformFileId,
					PlacementTransform ? PlacementTransform->PrefabInstanceFileId : 0,
					Transforms,
					AttachmentTransform,
					AttachmentSourceObject,
					AttachmentInstanceIdentity))
			{
				Renderer.PrefabAttachmentSourceObject = AttachmentSourceObject;
				Renderer.PrefabAttachmentInstanceIdentity = AttachmentInstanceIdentity;
				Renderer.bHasPrefabAttachmentTransform = true;
				StoreUnityTransform(
					AttachmentTransform,
					Renderer.PrefabAttachmentPosition,
					Renderer.PrefabAttachmentRotation,
					Renderer.PrefabAttachmentScale);
			}
		}
		if (const FUnityPrefabGameObjectData* GameObject = GameObjects.Find(Renderer.GameObjectFileId))
		{
			Renderer.Name = GameObject->Name.IsEmpty() ? Renderer.Name : GameObject->Name;
		}
	}

	if (Renderer.RendererPath.IsEmpty())
	{
		Renderer.RendererPath = Renderer.Name;
	}
}

bool ResolveUnityPrefabTransformToModelAttachment(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	const TArray<FUnityPrefabVariantData>& Variants,
	int64 TransformFileId,
	int64 ChildPrefabInstanceFileId,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	FTransform& OutTransform,
	FUnityObjectRefLite& OutSourceObject,
	FString& OutInstanceIdentity)
{
	OutTransform = FTransform::Identity;
	OutSourceObject = FUnityObjectRefLite();
	OutInstanceIdentity.Reset();
	if (TransformFileId == 0)
	{
		return false;
	}

	TArray<const FUnityPrefabTransformData*> TransformChain;
	TSet<int64> VisitedTransforms;
	while (TransformFileId != 0 &&
		!VisitedTransforms.Contains(TransformFileId))
	{
		VisitedTransforms.Add(TransformFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform)
		{
			return false;
		}

		// Modern Unity versions explicitly serialize this relationship in the
		// owning PrefabInstance's m_AddedGameObjects list. The mapped added root
		// itself is local to the source-model Transform, so include it and stop
		// before its Father. This avoids applying the bone's TRS a second time.
		for (const FUnityPrefabVariantData& Candidate : Variants)
		{
			if (Candidate.Source != &Entry)
			{
				continue;
			}
			if (const FUnityObjectRefLite* ExplicitParent =
				Candidate.AddedGameObjectParentSourcesByTransform.Find(TransformFileId))
			{
				if (IsUnityModelBoneSourceObjectForPrefabAttachment(
						Context,
						*ExplicitParent))
				{
					TransformChain.Insert(Transform, 0);
					OutSourceObject = *ExplicitParent;
					OutInstanceIdentity = MakeUnityPrefabInstanceSegment(
						Entry.UnityGuid,
						Candidate.PrefabInstanceFileId);
					TransformFileId = 0;
					break;
				}
			}
		}
		if (OutSourceObject.IsValid())
		{
			break;
		}

		// A stripped Transform at the end of the locally serialized hierarchy has
		// no source-model parent chain in prefab YAML. Older Unity data can omit the
		// explicit added-object list, so retain a model-only fallback. The stripped
		// Transform is the source object itself and is deliberately not accumulated.
		const bool bUnserializedSourceBoundary =
			Transform->CorrespondingSourceObject.IsValid() &&
			Transform->CorrespondingSourceObject.FileId != 0 &&
			IsUnityModelBoneSourceObjectForPrefabAttachment(
				Context,
				Transform->CorrespondingSourceObject) &&
			Transform->PrefabInstanceFileId != 0 &&
			Transform->PrefabInstanceFileId != ChildPrefabInstanceFileId &&
			Transform->GameObject.FileId == 0 &&
			Transform->Father.FileId == 0;
		if (bUnserializedSourceBoundary)
		{
			OutSourceObject = Transform->CorrespondingSourceObject;
			OutInstanceIdentity = MakeUnityPrefabInstanceSegment(
				Entry.UnityGuid,
				Transform->PrefabInstanceFileId);
			break;
		}

		TransformChain.Insert(Transform, 0);
		TransformFileId = Transform->Father.FileId;
	}

	if (!OutSourceObject.IsValid())
	{
		return false;
	}

	FTransform Result = FTransform::Identity;
	for (const FUnityPrefabTransformData* Transform : TransformChain)
	{
		Result = MakeUnityLocalTransform(*Transform) * Result;
	}
	OutTransform = Result;
	return true;
}

const FUnityPrefabTransformData* FindUnityModelPrefabInstanceRootTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabVariantData& Variant,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	int64& OutTransformFileId)
{
	OutTransformFileId = 0;
	if (!IsUnityModelSourceGuidForPrefabSynthesis(Context, Variant.SourcePrefabGuid))
	{
		return nullptr;
	}

	int64 SourceRootTransformFileId = 0;
	if (!FindUnityModelPrefabRootTransformTarget(
			Context,
			Variant.SourcePrefabGuid,
			SourceRootTransformFileId))
	{
		return nullptr;
	}

	const FUnityPrefabTransformData* MatchingTransform = nullptr;
	for (const TPair<int64, FUnityPrefabTransformData>& Pair : Transforms)
	{
		const FUnityPrefabTransformData& Transform = Pair.Value;
		if (Transform.PrefabInstanceFileId != Variant.PrefabInstanceFileId ||
			Transform.CorrespondingSourceObject.FileId != SourceRootTransformFileId ||
			!Transform.CorrespondingSourceObject.Guid.Equals(
				Variant.SourcePrefabGuid,
				ESearchCase::IgnoreCase))
		{
			continue;
		}
		if (MatchingTransform)
		{
			// One source Transform has exactly one object identity inside a
			// PrefabInstance. A second row is stale or conflicting evidence; neither
			// hierarchy position nor numeric fileID can choose the intended object.
			OutTransformFileId = 0;
			return nullptr;
		}
		MatchingTransform = &Transform;
		OutTransformFileId = Pair.Key;
	}
	return MatchingTransform;
}

void FinalizeUnityPrefabVariantTransforms(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	TArray<FUnityPrefabVariantData>& Variants,
	const TMap<int64, FUnityPrefabTransformData>& Transforms)
{
	TMap<int64, FUnityPrefabTransformData> ResolvedTransforms = Transforms;
	// A Transform stripped from another PrefabInstance carries no inherited TRS
	// in this YAML file. When Unity serialized all ten root components, the
	// modification is self-contained and can safely restore that local transform
	// before resolving another instance whose m_TransformParent points at it.
	for (const FUnityPrefabVariantData& Variant : Variants)
	{
		if (Variant.Source != &Entry)
		{
			continue;
		}
		for (TPair<int64, FUnityPrefabTransformData>& Pair : ResolvedTransforms)
		{
			FUnityPrefabTransformData& Transform = Pair.Value;
			if (Transform.PrefabInstanceFileId != Variant.PrefabInstanceFileId)
			{
				continue;
			}
			const FString TargetKey = MakeUnityPrefabTargetKey(Transform.CorrespondingSourceObject);
			const FUnityPrefabTransformOverrideData* Override = !TargetKey.IsEmpty()
				? Variant.TransformOverridesByTargetKey.Find(TargetKey)
				: Variant.TransformOverridesByTarget.Find(Transform.CorrespondingSourceObject.FileId);
			if (!Override ||
				Override->LocalPositionMask != 0x7u ||
				Override->LocalRotationMask != 0xFu ||
				Override->LocalScaleMask != 0x7u)
			{
				continue;
			}
			Transform.LocalPosition = Override->LocalPosition;
			Transform.LocalRotation = MakeUnityTransformQuatVector(
				MakeUnityTransformQuat(Override->LocalRotation));
			Transform.LocalScale = Override->LocalScale;
		}
	}

	for (FUnityPrefabVariantData& Variant : Variants)
	{
		if (Variant.Source != &Entry)
		{
			continue;
		}

		Variant.bHasResolvedTransformParent = false;
		Variant.ResolvedTransformParentSourceObject = FUnityObjectRefLite();
		Variant.ResolvedTransformParentInstanceIdentity.Reset();
		if (Variant.TransformParent.FileId != 0 &&
			(Variant.TransformParent.Guid.IsEmpty() ||
			 Variant.TransformParent.Guid.Equals(Entry.UnityGuid, ESearchCase::IgnoreCase)))
		{
			FTransform ParentTransform = FTransform::Identity;
			if (ResolveUnityPrefabTransformToModelAttachment(
					Context,
					Entry,
					Variants,
					Variant.TransformParent.FileId,
					Variant.PrefabInstanceFileId,
					ResolvedTransforms,
					ParentTransform,
					Variant.ResolvedTransformParentSourceObject,
					Variant.ResolvedTransformParentInstanceIdentity) ||
				ResolveUnityPrefabTransformToRoot(
					Variant.TransformParent.FileId,
					ResolvedTransforms,
					ParentTransform))
			{
				Variant.bHasResolvedTransformParent = true;
				StoreUnityTransform(
					ParentTransform,
					Variant.ResolvedTransformParentPosition,
					Variant.ResolvedTransformParentRotation,
					Variant.ResolvedTransformParentScale);
			}
		}
		if (Variant.ResolvedTransformParentSourceObject.IsValid())
		{
			// The hierarchy above this point belongs to an imported model and is
			// absent from this prefab YAML. It is an attachment boundary, not the
			// placed child's root, so do not replace that child's root identity with
			// the stripped model Transform. ApplyUnityPrefabInstanceTransform keeps
			// the accumulated child-side TRS separately for the eventual bone attach.
			continue;
		}

		int64 OuterRootTransformFileId = 0;
		const FUnityPrefabTransformData* OuterRootTransform = nullptr;
		if (Variant.TransformParent.FileId != 0)
		{
			OuterRootTransform = FindUnityPrefabHierarchyRootTransform(
				Variant.TransformParent.FileId,
				ResolvedTransforms,
				OuterRootTransformFileId);
		}
		else
		{
			OuterRootTransform = FindUnityModelPrefabInstanceRootTransform(
				Context,
				Variant,
				ResolvedTransforms,
				OuterRootTransformFileId);
		}

		if (!OuterRootTransform)
		{
			continue;
		}
		Variant.OuterRootTransformFileId = OuterRootTransformFileId;
		Variant.OuterRootCorrespondingSourceObject = OuterRootTransform->CorrespondingSourceObject;
		// Stripped transforms inherit their default from the source prefab. It is
		// replaced later, once the matching source renderer supplies that default.
		Variant.bHasOuterRootDefaultTransform =
			OuterRootTransform->PrefabInstanceFileId == 0 ||
			OuterRootTransform->PrefabInstanceFileId != Variant.PrefabInstanceFileId;
		if (Variant.bHasOuterRootDefaultTransform)
		{
			Variant.OuterRootDefaultPosition = OuterRootTransform->LocalPosition;
			Variant.OuterRootDefaultRotation = OuterRootTransform->LocalRotation;
			Variant.OuterRootDefaultScale = OuterRootTransform->LocalScale;
		}
	}
}

int32 CountUnityYamlLeadingWhitespace(const FString& Line)
{
	int32 Count = 0;
	for (int32 Index = 0; Index < Line.Len(); ++Index)
	{
		if (Line[Index] == TEXT(' '))
		{
			++Count;
		}
		else if (Line[Index] == TEXT('\t'))
		{
			Count += 4;
		}
		else
		{
			break;
		}
	}
	return Count;
}

bool FindUnityYamlNamedBlock(
	const TArray<FString>& Lines,
	const FString& BlockName,
	int32& OutStartIndex,
	int32& OutEndIndex)
{
	OutStartIndex = INDEX_NONE;
	OutEndIndex = Lines.Num();
	const FString Prefix = BlockName + TEXT(":");
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		if (!Lines[Index].TrimStartAndEnd().StartsWith(Prefix))
		{
			continue;
		}

		OutStartIndex = Index;
		const int32 BlockIndent = CountUnityYamlLeadingWhitespace(Lines[Index]);
		for (int32 EndIndex = Index + 1; EndIndex < Lines.Num(); ++EndIndex)
		{
			const FString Trimmed = Lines[EndIndex].TrimStartAndEnd();
			if (Trimmed.IsEmpty())
			{
				continue;
			}
			if (CountUnityYamlLeadingWhitespace(Lines[EndIndex]) <= BlockIndent)
			{
				OutEndIndex = EndIndex;
				break;
			}
		}
		return true;
	}
	return false;
}

int32 FindUnityYamlPropertyInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	const FString& PropertyName)
{
	const FString Prefix = PropertyName + TEXT(":");
	for (int32 Index = FMath::Max(StartIndex, 0); Index < FMath::Min(EndIndex, Lines.Num()); ++Index)
	{
		if (Lines[Index].TrimStartAndEnd().StartsWith(Prefix))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool ParseUnityYamlBoolInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	const FString& PropertyName,
	bool DefaultValue)
{
	const int32 LineIndex = FindUnityYamlPropertyInRange(Lines, StartIndex, EndIndex, PropertyName);
	return LineIndex == INDEX_NONE
		? DefaultValue
		: ParseUnityBoolValue(Lines[LineIndex].TrimStartAndEnd(), PropertyName, DefaultValue);
}

int32 ParseUnityYamlIntInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	const FString& PropertyName,
	int32 DefaultValue)
{
	const int32 LineIndex = FindUnityYamlPropertyInRange(Lines, StartIndex, EndIndex, PropertyName);
	if (LineIndex == INDEX_NONE)
	{
		return DefaultValue;
	}

	FString Value;
	if (!ExtractInlineValue(Lines[LineIndex].TrimStartAndEnd(), PropertyName, Value))
	{
		return DefaultValue;
	}
	return static_cast<int32>(ParseInt64Value(Value, DefaultValue));
}

bool ParseUnityYamlFloatValueAtLine(
	const TArray<FString>& Lines,
	int32 PropertyLineIndex,
	const FString& PropertyName,
	float& OutValue)
{
	if (!Lines.IsValidIndex(PropertyLineIndex))
	{
		return false;
	}

	FString Value;
	float ParsedValue = OutValue;
	if (ExtractInlineValue(Lines[PropertyLineIndex].TrimStartAndEnd(), PropertyName, Value) &&
		TryParseUnityFloat(Value, ParsedValue))
	{
		OutValue = ParsedValue;
		return true;
	}

	const int32 PropertyIndent = CountUnityYamlLeadingWhitespace(Lines[PropertyLineIndex]);
	for (int32 Index = PropertyLineIndex + 1; Index < Lines.Num(); ++Index)
	{
		const FString Trimmed = Lines[Index].TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}

		const int32 Indent = CountUnityYamlLeadingWhitespace(Lines[Index]);
		if (Indent <= PropertyIndent)
		{
			break;
		}

		if (Indent > PropertyIndent + 2)
		{
			continue;
		}

		if (Trimmed.StartsWith(TEXT("value:")) &&
			ExtractInlineValue(Trimmed, TEXT("value"), Value) &&
			TryParseUnityFloat(Value, ParsedValue))
		{
			OutValue = ParsedValue;
			return true;
		}
	}
	return false;
}

bool ParseUnityYamlFloatValueInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	const FString& PropertyName,
	float& OutValue)
{
	const int32 LineIndex = FindUnityYamlPropertyInRange(Lines, StartIndex, EndIndex, PropertyName);
	return LineIndex != INDEX_NONE && ParseUnityYamlFloatValueAtLine(Lines, LineIndex, PropertyName, OutValue);
}

bool ParseUnityParticleFloatCurveAtLine(
	const TArray<FString>& Lines,
	int32 PropertyLineIndex,
	FUnityParticleFloatCurve& OutCurve)
{
	if (!Lines.IsValidIndex(PropertyLineIndex))
	{
		return false;
	}

	const int32 PropertyIndent = CountUnityYamlLeadingWhitespace(Lines[PropertyLineIndex]);
	bool bReadingMaxCurve = true;
	bool bReadingMinCurve = false;
	bool bParsedAny = false;
	for (int32 Index = PropertyLineIndex + 1; Index < Lines.Num(); ++Index)
	{
		const FString Trimmed = Lines[Index].TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}

		const int32 Indent = CountUnityYamlLeadingWhitespace(Lines[Index]);
		if (Indent <= PropertyIndent)
		{
			break;
		}

		if (Trimmed.StartsWith(TEXT("minMaxState:")))
		{
			FString Value;
			if (ExtractInlineValue(Trimmed, TEXT("minMaxState"), Value))
			{
				OutCurve.MinMaxState = static_cast<int32>(ParseInt64Value(Value, OutCurve.MinMaxState));
				bParsedAny = true;
			}
		}
		else if (Trimmed.StartsWith(TEXT("scalar:")))
		{
			FString Value;
			if (ExtractInlineValue(Trimmed, TEXT("scalar"), Value))
			{
				OutCurve.Scalar = ParseFloatValue(Value, OutCurve.Scalar);
				bParsedAny = true;
			}
		}
		else if (Trimmed.StartsWith(TEXT("minScalar:")))
		{
			FString Value;
			if (ExtractInlineValue(Trimmed, TEXT("minScalar"), Value))
			{
				OutCurve.MinScalar = ParseFloatValue(Value, OutCurve.MinScalar);
				bParsedAny = true;
			}
		}
		else if (Trimmed.StartsWith(TEXT("maxCurve:")))
		{
			bReadingMaxCurve = true;
			bReadingMinCurve = false;
		}
		else if (Trimmed.StartsWith(TEXT("minCurve:")))
		{
			bReadingMaxCurve = false;
			bReadingMinCurve = true;
		}
		else if (Trimmed.StartsWith(TEXT("time:")))
		{
			FUnityParticleCurveKey Key;
			FString TimeValue;
			if (ExtractInlineValue(Trimmed, TEXT("time"), TimeValue))
			{
				Key.Time = ParseFloatValue(TimeValue, 0.0f);
			}
			for (int32 ValueIndex = Index + 1; ValueIndex < Lines.Num(); ++ValueIndex)
			{
				const FString ValueTrimmed = Lines[ValueIndex].TrimStartAndEnd();
				if (ValueTrimmed.IsEmpty())
				{
					continue;
				}
				const int32 ValueIndent = CountUnityYamlLeadingWhitespace(Lines[ValueIndex]);
				if (ValueIndent < Indent || ValueTrimmed.StartsWith(TEXT("time:")))
				{
					break;
				}
				if (ValueTrimmed.StartsWith(TEXT("value:")))
				{
					FString CurveValue;
					if (ExtractInlineValue(ValueTrimmed, TEXT("value"), CurveValue))
					{
						Key.Value = ParseFloatValue(CurveValue, 0.0f);
					}
					break;
				}
			}

			if (bReadingMinCurve)
			{
				OutCurve.MinCurveKeys.Add(Key);
			}
			else if (bReadingMaxCurve)
			{
				OutCurve.MaxCurveKeys.Add(Key);
			}
			bParsedAny = true;
		}
	}
	return bParsedAny;
}

bool ParseUnityParticleFloatCurveInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	const FString& PropertyName,
	FUnityParticleFloatCurve& OutCurve)
{
	const int32 LineIndex = FindUnityYamlPropertyInRange(Lines, StartIndex, EndIndex, PropertyName);
	return LineIndex != INDEX_NONE && ParseUnityParticleFloatCurveAtLine(Lines, LineIndex, OutCurve);
}

void ParseUnityParticleGradientAtLine(
	const TArray<FString>& Lines,
	int32 PropertyLineIndex,
	FUnityParticleGradient& OutGradient)
{
	constexpr int32 MaxGradientKeys = 8;
	FLinearColor Keys[MaxGradientKeys];
	float ColorTimes[MaxGradientKeys] = {};
	float AlphaTimes[MaxGradientKeys] = {};
	int32 NumColorKeys = 0;
	int32 NumAlphaKeys = 0;
	const int32 PropertyIndent = CountUnityYamlLeadingWhitespace(Lines[PropertyLineIndex]);
	for (int32 Index = PropertyLineIndex + 1; Index < Lines.Num(); ++Index)
	{
		const FString Trimmed = Lines[Index].TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}
		if (CountUnityYamlLeadingWhitespace(Lines[Index]) <= PropertyIndent)
		{
			break;
		}

		FString Value;
		auto ParseKeyIndex = [&Trimmed](const TCHAR* Prefix) -> int32
		{
			const int32 PrefixLength = FCString::Strlen(Prefix);
			if (!Trimmed.StartsWith(Prefix) ||
				Trimmed.Len() < PrefixLength + 2 ||
				!FChar::IsDigit(Trimmed[PrefixLength]) ||
				Trimmed[PrefixLength + 1] != TEXT(':'))
			{
				return INDEX_NONE;
			}
			return Trimmed[PrefixLength] - TEXT('0');
		};
		const int32 ColorKeyIndex = ParseKeyIndex(TEXT("key"));
		const int32 ColorTimeIndex = ParseKeyIndex(TEXT("ctime"));
		const int32 AlphaTimeIndex = ParseKeyIndex(TEXT("atime"));
		if (ColorKeyIndex >= 0 && ColorKeyIndex < MaxGradientKeys)
		{
			Keys[ColorKeyIndex] = ParseUnityColor(Trimmed);
		}
		else if (ColorTimeIndex >= 0 && ColorTimeIndex < MaxGradientKeys &&
			ExtractInlineValue(Trimmed, Trimmed.Left(6), Value))
		{
			// Gradient key times are serialized as unsigned 16-bit fractions.
			ColorTimes[ColorTimeIndex] = ParseFloatValue(Value, 0.0f) / 65535.0f;
		}
		else if (AlphaTimeIndex >= 0 && AlphaTimeIndex < MaxGradientKeys &&
			ExtractInlineValue(Trimmed, Trimmed.Left(6), Value))
		{
			AlphaTimes[AlphaTimeIndex] = ParseFloatValue(Value, 0.0f) / 65535.0f;
		}
		else if (Trimmed.StartsWith(TEXT("m_Mode:")) && ExtractInlineValue(Trimmed, TEXT("m_Mode"), Value))
		{
			OutGradient.bFixed = ParseInt64Value(Value, 0) == 1;
		}
		else if (Trimmed.StartsWith(TEXT("m_NumColorKeys:")) && ExtractInlineValue(Trimmed, TEXT("m_NumColorKeys"), Value))
		{
			NumColorKeys = FMath::Clamp(static_cast<int32>(ParseInt64Value(Value, 0)), 0, MaxGradientKeys);
		}
		else if (Trimmed.StartsWith(TEXT("m_NumAlphaKeys:")) && ExtractInlineValue(Trimmed, TEXT("m_NumAlphaKeys"), Value))
		{
			NumAlphaKeys = FMath::Clamp(static_cast<int32>(ParseInt64Value(Value, 0)), 0, MaxGradientKeys);
		}
	}

	OutGradient.ColorKeys.Reset();
	OutGradient.AlphaKeys.Reset();
	for (int32 KeyIndex = 0; KeyIndex < NumColorKeys; ++KeyIndex)
	{
		FUnityParticleGradientColorKey& Key = OutGradient.ColorKeys.AddDefaulted_GetRef();
		Key.Time = ColorTimes[KeyIndex];
		Key.Color = FLinearColor(Keys[KeyIndex].R, Keys[KeyIndex].G, Keys[KeyIndex].B, 1.0f);
	}
	for (int32 KeyIndex = 0; KeyIndex < NumAlphaKeys; ++KeyIndex)
	{
		FUnityParticleGradientAlphaKey& Key = OutGradient.AlphaKeys.AddDefaulted_GetRef();
		Key.Time = AlphaTimes[KeyIndex];
		Key.Alpha = Keys[KeyIndex].A;
	}
	OutGradient.ColorKeys.Sort([](const auto& A, const auto& B) { return A.Time < B.Time; });
	OutGradient.AlphaKeys.Sort([](const auto& A, const auto& B) { return A.Time < B.Time; });
}

bool ParseUnityParticleColorCurveAtLine(
	const TArray<FString>& Lines,
	int32 PropertyLineIndex,
	FUnityParticleColorCurve& OutCurve)
{
	if (!Lines.IsValidIndex(PropertyLineIndex))
	{
		return false;
	}

	const int32 PropertyIndent = CountUnityYamlLeadingWhitespace(Lines[PropertyLineIndex]);
	bool bParsedAny = false;
	for (int32 Index = PropertyLineIndex + 1; Index < Lines.Num(); ++Index)
	{
		const FString Trimmed = Lines[Index].TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}

		const int32 Indent = CountUnityYamlLeadingWhitespace(Lines[Index]);
		if (Indent <= PropertyIndent)
		{
			break;
		}

		if (Trimmed.StartsWith(TEXT("maxGradient:")))
		{
			ParseUnityParticleGradientAtLine(Lines, Index, OutCurve.MaxGradient);
			bParsedAny = true;
		}
		else if (Trimmed.StartsWith(TEXT("minGradient:")))
		{
			ParseUnityParticleGradientAtLine(Lines, Index, OutCurve.MinGradient);
			bParsedAny = true;
		}
		else if (Trimmed.StartsWith(TEXT("minMaxState:")))
		{
			FString Value;
			if (ExtractInlineValue(Trimmed, TEXT("minMaxState"), Value))
			{
				OutCurve.MinMaxState = static_cast<int32>(ParseInt64Value(Value, OutCurve.MinMaxState));
				bParsedAny = true;
			}
		}
		else if (Trimmed.StartsWith(TEXT("maxColor:")))
		{
			OutCurve.MaxColor = ParseUnityColor(Trimmed);
			bParsedAny = true;
		}
		else if (Trimmed.StartsWith(TEXT("minColor:")))
		{
			OutCurve.MinColor = ParseUnityColor(Trimmed);
			bParsedAny = true;
		}
	}
	return bParsedAny;
}

bool ParseUnityParticleColorCurveInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	const FString& PropertyName,
	FUnityParticleColorCurve& OutCurve)
{
	const int32 LineIndex = FindUnityYamlPropertyInRange(Lines, StartIndex, EndIndex, PropertyName);
	return LineIndex != INDEX_NONE && ParseUnityParticleColorCurveAtLine(Lines, LineIndex, OutCurve);
}

/**
 * VelocityModule and ForceModule serialize x/y/z. RotationModule serializes
 * its Z axis as "curve", which is also the only axis without separateAxes.
 */
void ParseUnityParticleVectorCurveInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	FUnityParticleVectorCurve& OutCurve,
	const TCHAR* ZAxisKey = TEXT("z"))
{
	const bool bSeparateAxes = ParseUnityYamlBoolInRange(Lines, StartIndex, EndIndex, TEXT("separateAxes"), true);
	if (!bSeparateAxes)
	{
		ParseUnityParticleFloatCurveInRange(Lines, StartIndex, EndIndex, TEXT("curve"), OutCurve.Z);
		return;
	}

	ParseUnityParticleFloatCurveInRange(Lines, StartIndex, EndIndex, TEXT("x"), OutCurve.X);
	ParseUnityParticleFloatCurveInRange(Lines, StartIndex, EndIndex, TEXT("y"), OutCurve.Y);
	ParseUnityParticleFloatCurveInRange(Lines, StartIndex, EndIndex, ZAxisKey, OutCurve.Z);
}

void ParseUnityParticleBurstsInRange(
	const TArray<FString>& Lines,
	int32 StartIndex,
	int32 EndIndex,
	TArray<FUnityParticleBurst>& OutBursts)
{
	const int32 ListIndex = FindUnityYamlPropertyInRange(Lines, StartIndex, EndIndex, TEXT("m_Bursts"));
	if (ListIndex == INDEX_NONE || Lines[ListIndex].Contains(TEXT("[]")))
	{
		return;
	}

	// Unity writes sequence items at the same indent as their key.
	const int32 ListIndent = CountUnityYamlLeadingWhitespace(Lines[ListIndex]);
	const int32 ItemIndent = ListIndent + 2;
	FUnityParticleBurst* Burst = nullptr;
	for (int32 Index = ListIndex + 1; Index < FMath::Min(EndIndex, Lines.Num()); ++Index)
	{
		const FString Trimmed = Lines[Index].TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}
		const int32 Indent = CountUnityYamlLeadingWhitespace(Lines[Index]);
		const bool bItemStart = Indent == ListIndent && Trimmed.StartsWith(TEXT("- "));
		if (Indent < ListIndent || (Indent == ListIndent && !bItemStart))
		{
			break;
		}
		if (bItemStart)
		{
			Burst = &OutBursts.AddDefaulted_GetRef();
		}
		else if (Indent != ItemIndent)
		{
			continue;
		}
		if (!Burst)
		{
			continue;
		}

		const FString Content = bItemStart ? Trimmed.RightChop(2).TrimStart() : Trimmed;
		FString Value;
		if (Content.StartsWith(TEXT("time:")) && ExtractInlineValue(Content, TEXT("time"), Value))
		{
			Burst->Time = FMath::Max(ParseFloatValue(Value, 0.0f), 0.0f);
		}
		else if (Content.StartsWith(TEXT("countCurve:")))
		{
			ParseUnityParticleFloatCurveAtLine(Lines, Index, Burst->Count);
		}
		else if (Content.StartsWith(TEXT("cycleCount:")) && ExtractInlineValue(Content, TEXT("cycleCount"), Value))
		{
			Burst->CycleCount = static_cast<int32>(ParseInt64Value(Value, 1));
		}
		else if (Content.StartsWith(TEXT("repeatInterval:")) && ExtractInlineValue(Content, TEXT("repeatInterval"), Value))
		{
			Burst->RepeatInterval = FMath::Max(ParseFloatValue(Value, 0.01f), 0.0001f);
		}
		else if (Content.StartsWith(TEXT("probability:")) && ExtractInlineValue(Content, TEXT("probability"), Value))
		{
			Burst->Probability = FMath::Clamp(ParseFloatValue(Value, 1.0f), 0.0f, 1.0f);
		}
	}
}

struct FUnityParticleEffectiveHierarchy
{
	const TMap<int64, FUnityPrefabTransformData>& Transforms;
	const TMap<int64, FUnityPrefabGameObjectData>& GameObjects;
	const TMap<int64, int64>& GameObjectToTransform;
	const TMap<int64, FUnityParentConstraintLite>& ParentConstraintsByGameObject;
	bool bUsedConstraint = false;
	bool bApproximatedConstraint = false;

	static constexpr int32 MaxDepth = 64;

	/**
	 * Source Transform of an active ParentConstraint on the GameObject that owns
	 * TransformFileId. Several weighted sources and partial axis masks are reduced
	 * to the strongest source, which keeps the attachment a single rigid parent.
	 */
	const FUnityParentConstraintLite* FindActiveConstraint(
		const FUnityPrefabTransformData& Transform,
		int32& OutSourceIndex) const
	{
		OutSourceIndex = INDEX_NONE;
		const FUnityParentConstraintLite* Constraint = Transform.GameObject.FileId != 0
			? ParentConstraintsByGameObject.Find(Transform.GameObject.FileId)
			: nullptr;
		if (!Constraint || !Constraint->bEnabled || !Constraint->bActive || Constraint->Weight <= UE_KINDA_SMALL_NUMBER)
		{
			return nullptr;
		}

		float BestWeight = 0.0f;
		for (int32 Index = 0; Index < Constraint->Sources.Num(); ++Index)
		{
			const FUnityParentConstraintSourceLite& Source = Constraint->Sources[Index];
			if (Source.SourceTransformFileId != 0 &&
				Source.Weight > BestWeight &&
				Transforms.Contains(Source.SourceTransformFileId))
			{
				BestWeight = Source.Weight;
				OutSourceIndex = Index;
			}
		}
		return OutSourceIndex == INDEX_NONE ? nullptr : Constraint;
	}

	bool IsApproximated(const FUnityParentConstraintLite& Constraint) const
	{
		int32 WeightedSourceCount = 0;
		for (const FUnityParentConstraintSourceLite& Source : Constraint.Sources)
		{
			WeightedSourceCount += Source.Weight > UE_KINDA_SMALL_NUMBER ? 1 : 0;
		}
		return WeightedSourceCount > 1 ||
			!Constraint.bAffectsAllAxes ||
			Constraint.Weight < 1.0f - UE_KINDA_SMALL_NUMBER;
	}

	/** Next Transform whose world pose drives TransformFileId: its constraint source or its parent. */
	int64 GetDrivingParent(int64 TransformFileId, bool& bOutViaConstraint)
	{
		bOutViaConstraint = false;
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform)
		{
			return 0;
		}
		int32 SourceIndex = INDEX_NONE;
		if (const FUnityParentConstraintLite* Constraint = FindActiveConstraint(*Transform, SourceIndex))
		{
			bOutViaConstraint = true;
			bUsedConstraint = true;
			bApproximatedConstraint |= IsApproximated(*Constraint);
			return Constraint->Sources[SourceIndex].SourceTransformFileId;
		}
		return Transform->Father.FileId;
	}

	/** Prefab-root transform with active ParentConstraints applied. */
	bool ResolveEffectiveTransform(int64 TransformFileId, FTransform& OutTransform, int32 Depth = 0)
	{
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		if (!Transform || Depth > MaxDepth)
		{
			return false;
		}

		int32 SourceIndex = INDEX_NONE;
		if (const FUnityParentConstraintLite* Constraint = FindActiveConstraint(*Transform, SourceIndex))
		{
			FTransform SourceTransform;
			FTransform HierarchyTransform;
			if (!ResolveEffectiveTransform(Constraint->Sources[SourceIndex].SourceTransformFileId, SourceTransform, Depth + 1) ||
				!ResolveUnityPrefabTransformToRoot(TransformFileId, Transforms, HierarchyTransform))
			{
				return false;
			}
			bUsedConstraint = true;
			bApproximatedConstraint |= IsApproximated(*Constraint);

			// The constrained object moves like a child of the source with the
			// serialized rest offsets. ParentConstraint never drives scale.
			const FVector TranslationOffset = Constraint->TranslationOffsets.IsValidIndex(SourceIndex)
				? Constraint->TranslationOffsets[SourceIndex]
				: FVector::ZeroVector;
			const FVector RotationOffset = Constraint->RotationOffsets.IsValidIndex(SourceIndex)
				? Constraint->RotationOffsets[SourceIndex]
				: FVector::ZeroVector;
			const FQuat OffsetRotation = UE::lilToon::Unity::QuaternionFromEulerAngles(RotationOffset, 4);
			OutTransform = FTransform(
				(SourceTransform.GetRotation() * OffsetRotation).GetNormalized(),
				SourceTransform.TransformPosition(TranslationOffset),
				HierarchyTransform.GetScale3D());
			return true;
		}

		const FTransform LocalTransform = MakeUnityLocalTransform(*Transform);
		if (Transform->Father.FileId == 0)
		{
			OutTransform = LocalTransform;
			return true;
		}
		FTransform ParentTransform;
		if (!ResolveEffectiveTransform(Transform->Father.FileId, ParentTransform, Depth + 1))
		{
			return false;
		}
		OutTransform = LocalTransform * ParentTransform;
		return true;
	}
};

void ResolveUnityParticleSystemHierarchy(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	FUnityParticleSystemData& ParticleSystem,
	const TMap<int64, FUnityPrefabGameObjectData>& GameObjects,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	const TMap<int64, int64>& GameObjectToTransform,
	const TMap<int64, FUnityParentConstraintLite>& ParentConstraintsByGameObject)
{
	const bool bComponentActive = ParticleSystem.bActive;
	ParticleSystem.TransformFileId = 0;
	ParticleSystem.bHasLocalTransform = false;
	ParticleSystem.LocalPosition = FVector::ZeroVector;
	ParticleSystem.LocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	ParticleSystem.LocalScale = FVector::OneVector;
	ParticleSystem.bHasPrefabTransform = false;
	ParticleSystem.PrefabPosition = FVector::ZeroVector;
	ParticleSystem.PrefabRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	ParticleSystem.PrefabScale = FVector::OneVector;
	ParticleSystem.PlacementAnchors.Reset();
	ParticleSystem.bPlacementUsesParentConstraint = false;
	ParticleSystem.bPlacementConstraintApproximated = false;
	ParticleSystem.bHasPrefabAttachmentTransform = false;
	ParticleSystem.PrefabAttachmentSourceObject = FUnityObjectRefLite();
	ParticleSystem.PrefabAttachmentInstanceIdentity.Reset();

	if (ParticleSystem.GameObjectFileId != 0)
	{
		ParticleSystem.TransformFileId = GameObjectToTransform.FindRef(ParticleSystem.GameObjectFileId);
		ParticleSystem.ParticlePath = BuildUnityRendererPath(ParticleSystem.GameObjectFileId, GameObjects, Transforms, GameObjectToTransform);
		ParticleSystem.bActive = bComponentActive &&
			IsUnityGameObjectActiveInHierarchy(ParticleSystem.GameObjectFileId, GameObjects, Transforms, GameObjectToTransform);
		if (const FUnityPrefabTransformData* Transform = Transforms.Find(ParticleSystem.TransformFileId))
		{
			ParticleSystem.bHasLocalTransform = true;
			ParticleSystem.LocalPosition = Transform->LocalPosition;
			ParticleSystem.LocalRotation = Transform->LocalRotation;
			ParticleSystem.LocalScale = Transform->LocalScale;
		}

		FUnityParticleEffectiveHierarchy Hierarchy{Transforms, GameObjects, GameObjectToTransform, ParentConstraintsByGameObject};
		FTransform PrefabTransform = FTransform::Identity;
		if (Hierarchy.ResolveEffectiveTransform(ParticleSystem.TransformFileId, PrefabTransform))
		{
			ParticleSystem.bHasPrefabTransform = true;
			StoreUnityTransform(
				PrefabTransform,
				ParticleSystem.PrefabPosition,
				ParticleSystem.PrefabRotation,
				ParticleSystem.PrefabScale);
		}

		// Walk the Transforms that drive the particle, nearest first. The last
		// constraint source is where an imported-model bone search must restart,
		// because the particle's own parents no longer move it.
		int64 AttachmentSearchStart = ParticleSystem.TransformFileId;
		TSet<int64> VisitedAnchors;
		VisitedAnchors.Add(ParticleSystem.TransformFileId);
		bool bViaConstraint = false;
		int64 AnchorTransformFileId = Hierarchy.GetDrivingParent(ParticleSystem.TransformFileId, bViaConstraint);
		while (AnchorTransformFileId != 0 &&
			!VisitedAnchors.Contains(AnchorTransformFileId) &&
			VisitedAnchors.Num() <= FUnityParticleEffectiveHierarchy::MaxDepth)
		{
			VisitedAnchors.Add(AnchorTransformFileId);
			if (bViaConstraint)
			{
				AttachmentSearchStart = AnchorTransformFileId;
			}
			const FUnityPrefabTransformData* AnchorTransform = Transforms.Find(AnchorTransformFileId);
			const FUnityPrefabGameObjectData* AnchorGameObject = AnchorTransform
				? GameObjects.Find(AnchorTransform->GameObject.FileId)
				: nullptr;
			FTransform AnchorPrefabTransform;
			if (!AnchorGameObject ||
				!Hierarchy.ResolveEffectiveTransform(AnchorTransformFileId, AnchorPrefabTransform))
			{
				// Stripped source Transforms end the serialized hierarchy.
				break;
			}
			FUnityParticlePlacementAnchor& Anchor = ParticleSystem.PlacementAnchors.AddDefaulted_GetRef();
			Anchor.Name = AnchorGameObject->Name;
			Anchor.Path = BuildUnityRendererPath(AnchorTransform->GameObject.FileId, GameObjects, Transforms, GameObjectToTransform);
			StoreUnityTransform(AnchorPrefabTransform, Anchor.PrefabPosition, Anchor.PrefabRotation, Anchor.PrefabScale);
			AnchorTransformFileId = Hierarchy.GetDrivingParent(AnchorTransformFileId, bViaConstraint);
		}

		const FUnityPrefabTransformData* SearchStartTransform = Transforms.Find(AttachmentSearchStart);
		FTransform AttachmentTransform = FTransform::Identity;
		FUnityObjectRefLite AttachmentSourceObject;
		FString AttachmentInstanceIdentity;
		if (SearchStartTransform &&
			ResolveUnityPrefabTransformToModelAttachment(
				Context,
				Entry,
				Context.PrefabVariants,
				AttachmentSearchStart,
				SearchStartTransform->PrefabInstanceFileId,
				Transforms,
				AttachmentTransform,
				AttachmentSourceObject,
				AttachmentInstanceIdentity))
		{
			if (AttachmentSearchStart != ParticleSystem.TransformFileId)
			{
				FTransform SearchStartPrefabTransform;
				if (!ParticleSystem.bHasPrefabTransform ||
					!Hierarchy.ResolveEffectiveTransform(AttachmentSearchStart, SearchStartPrefabTransform))
				{
					AttachmentSourceObject = FUnityObjectRefLite();
				}
				else
				{
					AttachmentTransform = PrefabTransform.GetRelativeTransform(SearchStartPrefabTransform) * AttachmentTransform;
				}
			}
			if (AttachmentSourceObject.IsValid())
			{
				ParticleSystem.bHasPrefabAttachmentTransform = true;
				ParticleSystem.PrefabAttachmentSourceObject = AttachmentSourceObject;
				ParticleSystem.PrefabAttachmentInstanceIdentity = AttachmentInstanceIdentity;
				StoreUnityTransform(
					AttachmentTransform,
					ParticleSystem.PrefabAttachmentPosition,
					ParticleSystem.PrefabAttachmentRotation,
					ParticleSystem.PrefabAttachmentScale);
			}
		}

		ParticleSystem.bPlacementUsesParentConstraint = Hierarchy.bUsedConstraint;
		ParticleSystem.bPlacementConstraintApproximated = Hierarchy.bApproximatedConstraint;
		if (const FUnityPrefabGameObjectData* GameObject = GameObjects.Find(ParticleSystem.GameObjectFileId))
		{
			ParticleSystem.Name = GameObject->Name.IsEmpty() ? ParticleSystem.Name : GameObject->Name;
		}
	}

	if (ParticleSystem.ParticlePath.IsEmpty())
	{
		ParticleSystem.ParticlePath = ParticleSystem.Name;
	}
}

void ParseUnityPrefab(FlilToonUnityPackageImportContext& Context, FUnityPackageFileEntry& Entry)
{
	const FString Text = BytesToString(Entry.AssetBytes);
	if (Text.IsEmpty())
	{
		return;
	}

	TArray<FString> Blocks;
	Text.ParseIntoArray(Blocks, TEXT("--- !u!"), true);

	TMap<int64, FUnityPrefabGameObjectData> GameObjects;
	TMap<int64, FUnityPrefabTransformData> Transforms;
	TMap<int64, int64> GameObjectToTransform;
	TMap<int64, FUnityPrefabMeshFilterData> MeshFiltersByGameObject;
	TArray<FUnityPrefabRendererData> ParsedRenderers;
	TMap<int64, FUnityParticleSystemData> ParticleSystemsByGameObject;
	TMap<int64, FUnityParticleSystemRendererLite> ParticleRenderersByGameObject;
	TMap<int64, FUnityParentConstraintLite> ParentConstraintsByGameObject;
	struct FParsedAnimatorAvatar
	{
		int64 ComponentFileId = 0;
		int64 GameObjectFileId = 0;
		FString AvatarGuid;
	};
	TArray<FParsedAnimatorAvatar> ParsedAnimatorAvatars;
	bool bPrefabHasAvatarDescriptor = false;
	const int32 SerializedObjectStartIndex =
		Context.PrefabSerializedObjects.Num();

	for (const FString& Block : Blocks)
	{
		CaptureUnityPrefabSerializedObject(Context, Entry, Block);

		if (HasUnityYamlClass(Block, TEXT("PrefabInstance")))
		{
			FUnityPrefabVariantData Variant;
			Variant.Source = &Entry;
			Variant.Name = FPaths::GetBaseFilename(Entry.UnityPath);
			Variant.PrefabInstanceFileId = ParseUnityBlockFileId(Block);

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			FUnityObjectRefLite CurrentTarget;
			int32 PendingMaterialIndex = INDEX_NONE;
			int32 PendingBlendShapeIndex = INDEX_NONE;
			bool bPendingMaterialArraySize = false;
			bool bPendingBlendShapeArraySize = false;
			int32 PendingTransformGroup = INDEX_NONE;
			int32 PendingTransformComponent = INDEX_NONE;
			int32 ModificationOverrideOrder = 0;
			bool bPendingActiveOverride = false;
			bool bPendingRendererEnabledOverride = false;
			bool bPendingAnimatorAvatarOverride = false;
			bool bPendingAnimatorControllerOverride = false;
			FString PendingDescriptorProperty;
			bool bPendingNameOverride = false;
			bool bPendingAnimatorRootMotion = false;
			bool bReadingAddedGameObjects = false;
			FUnityObjectRefLite PendingAddedGameObjectParent;
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_AddedGameObjects:")))
				{
					bReadingAddedGameObjects = !Trimmed.Contains(TEXT("[]"));
					PendingAddedGameObjectParent = FUnityObjectRefLite();
				}
				else if (Trimmed.StartsWith(TEXT("m_AddedComponents:")) ||
					Trimmed.StartsWith(TEXT("m_RemovedGameObjects:")) ||
					Trimmed.StartsWith(TEXT("m_RemovedComponents:")))
				{
					bReadingAddedGameObjects = false;
					PendingAddedGameObjectParent = FUnityObjectRefLite();
				}
				else if (bReadingAddedGameObjects &&
					Trimmed.StartsWith(TEXT("- targetCorrespondingSourceObject:")))
				{
					PendingAddedGameObjectParent = ParseUnityObjectRef(Trimmed);
				}
				else if (bReadingAddedGameObjects && Trimmed.StartsWith(TEXT("addedObject:")))
				{
					const FUnityObjectRefLite AddedObject = ParseUnityObjectRef(Trimmed);
					if (AddedObject.FileId != 0 &&
						PendingAddedGameObjectParent.IsValid() &&
						PendingAddedGameObjectParent.FileId != 0)
					{
						Variant.AddedGameObjectParentSourcesByTransform.Add(
							AddedObject.FileId,
							PendingAddedGameObjectParent);
					}
					PendingAddedGameObjectParent = FUnityObjectRefLite();
				}
				else if (Trimmed.StartsWith(TEXT("m_SourcePrefab:")))
				{
					Variant.SourcePrefabGuid = ParseUnityObjectRef(Trimmed).Guid;
				}
				else if (Trimmed.StartsWith(TEXT("m_TransformParent:")))
				{
					Variant.TransformParent = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("- target:")))
				{
					CurrentTarget = ParseUnityObjectRef(Trimmed);
					PendingMaterialIndex = INDEX_NONE;
					PendingBlendShapeIndex = INDEX_NONE;
					bPendingMaterialArraySize = false;
					bPendingBlendShapeArraySize = false;
					PendingTransformGroup = INDEX_NONE;
					PendingTransformComponent = INDEX_NONE;
					bPendingActiveOverride = false;
					bPendingRendererEnabledOverride = false;
					bPendingAnimatorAvatarOverride = false;
					bPendingAnimatorControllerOverride = false;
					PendingDescriptorProperty.Reset();
					bPendingNameOverride = false;
					bPendingAnimatorRootMotion = false;
				}
				else if (Trimmed.StartsWith(TEXT("propertyPath:")))
				{
					FString PropertyPath;
					ExtractInlineValue(Trimmed, TEXT("propertyPath"), PropertyPath);
					PendingMaterialIndex = PropertyPath.Contains(TEXT("m_Materials.Array.data[")) ? ParseUnityArrayDataIndex(PropertyPath) : INDEX_NONE;
					PendingBlendShapeIndex = PropertyPath.Contains(TEXT("m_BlendShapeWeights.Array.data[")) ? ParseUnityArrayDataIndex(PropertyPath) : INDEX_NONE;
					if (PendingMaterialIndex >= MaxUnityPrefabRendererArraySize)
					{
						PendingMaterialIndex = INDEX_NONE;
					}
					if (PendingBlendShapeIndex >= MaxUnityPrefabRendererArraySize)
					{
						PendingBlendShapeIndex = INDEX_NONE;
					}
					bPendingMaterialArraySize =
						PropertyPath == TEXT("m_Materials.Array.size");
					bPendingBlendShapeArraySize =
						PropertyPath == TEXT("m_BlendShapeWeights.Array.size");
					bPendingActiveOverride = PropertyPath == TEXT("m_IsActive");
					bPendingRendererEnabledOverride = PropertyPath == TEXT("m_Enabled");
					bPendingAnimatorAvatarOverride = PropertyPath == TEXT("m_Avatar");
					bPendingAnimatorControllerOverride = PropertyPath == TEXT("m_Controller");
					PendingDescriptorProperty = IsUnityAnimatorDescriptorProperty(PropertyPath) ? PropertyPath : FString();
					bPendingNameOverride = PropertyPath == TEXT("m_Name");
					bPendingAnimatorRootMotion = PropertyPath == TEXT("m_ApplyRootMotion");
					TryClassifyUnityTransformPropertyPath(
						PropertyPath,
						PendingTransformGroup,
						PendingTransformComponent);
				}
				else if (bPendingAnimatorRootMotion && Trimmed.StartsWith(TEXT("value:")))
				{
					FString Value; ExtractInlineValue(Trimmed, TEXT("value"), Value);
					Variant.OrderedAnimatorRootMotionOverrides.Emplace(CurrentTarget, FCString::Atoi(*Value) != 0); bPendingAnimatorRootMotion = false;
				}
				else if (bPendingNameOverride && Trimmed.StartsWith(TEXT("value:")))
				{
					FString Value; ExtractInlineValue(Trimmed, TEXT("value"), Value);
					Variant.OrderedNameOverrides.Emplace(CurrentTarget, StripUnityYamlScalar(Value)); bPendingNameOverride = false;
				}
				else if (PendingTransformGroup != INDEX_NONE && Trimmed.StartsWith(TEXT("value:")))
				{
					FString ValueText;
					if (ExtractInlineValue(Trimmed, TEXT("value"), ValueText))
					{
						RecordUnityTransformOverrideComponent(
							Variant,
							CurrentTarget,
							PendingTransformGroup,
							PendingTransformComponent,
							ParseFloatValue(ValueText, 0.0f));
						++ModificationOverrideOrder;
					}
					PendingTransformGroup = INDEX_NONE;
					PendingTransformComponent = INDEX_NONE;
				}
				else if ((bPendingMaterialArraySize ||
					bPendingBlendShapeArraySize) &&
					Trimmed.StartsWith(TEXT("value:")))
				{
					FString ValueText;
					int64 ParsedArraySize = -1;
					const bool bValidArraySize =
						ExtractInlineValue(Trimmed, TEXT("value"), ValueText) &&
						LexTryParseString(ParsedArraySize, *ValueText) &&
						ParsedArraySize >= 0 &&
						ParsedArraySize <= MaxUnityPrefabRendererArraySize;
					if (CurrentTarget.FileId != 0 && bValidArraySize)
					{
						FUnityPrefabRendererArraySizeOverrideData& OrderedOverride =
							Variant.OrderedRendererArraySizeOverrides.AddDefaulted_GetRef();
						OrderedOverride.Target = CurrentTarget;
						OrderedOverride.ArrayKind = bPendingMaterialArraySize
							? EUnityPrefabRendererArrayKind::Materials
							: EUnityPrefabRendererArrayKind::BlendShapeWeights;
						OrderedOverride.ArraySize = static_cast<int32>(ParsedArraySize);
						OrderedOverride.Order = ModificationOverrideOrder++;
					}
					else
					{
						AddDiagnostic(
							Context,
							ElilToonUnityPackageDiagnosticSeverity::Warning,
							TEXT("UnityPrefabArraySizeInvalid"),
							FString::Printf(
								TEXT("Skipped invalid Prefab Renderer array size '%s' in %s."),
								*ValueText,
								*Entry.UnityPath),
							Entry.UnityGuid,
							Entry.UnityPath);
					}
					bPendingMaterialArraySize = false;
					bPendingBlendShapeArraySize = false;
				}
				else if (bPendingAnimatorAvatarOverride && Trimmed.StartsWith(TEXT("objectReference:")))
				{
					const FString AvatarGuid = ParseUnityObjectRef(Trimmed).Guid;
					FUnityPrefabAnimatorAvatarOverrideData& OrderedOverride =
						Variant.OrderedAnimatorAvatarOverrides.AddDefaulted_GetRef();
					OrderedOverride.Target = CurrentTarget;
					OrderedOverride.AvatarGuid = AvatarGuid;
					OrderedOverride.Order = ModificationOverrideOrder++;
					bPendingAnimatorAvatarOverride = false;
				}
				else if (!PendingDescriptorProperty.IsEmpty() &&
					(PendingDescriptorProperty.EndsWith(TEXT(".animatorController")) ? Trimmed.StartsWith(TEXT("objectReference:")) : Trimmed.StartsWith(TEXT("value:"))))
				{
					auto& Override = Variant.OrderedAnimatorDescriptorOverrides.AddDefaulted_GetRef();
					Override.Target = CurrentTarget; Override.Property = PendingDescriptorProperty;
					if (Trimmed.StartsWith(TEXT("objectReference:")))
					{
						Override.Reference = ParseUnityObjectRef(Trimmed);
						if (Override.Reference.FileId && Override.Reference.Guid.IsEmpty()) { Override.Reference.Guid = Entry.UnityGuid; }
					}
					else { FString Value; ExtractInlineValue(Trimmed, TEXT("value"), Value); Override.Value = FCString::Atoi(*Value); }
					PendingDescriptorProperty.Reset();
				}
				else if (bPendingAnimatorControllerOverride && Trimmed.StartsWith(TEXT("objectReference:")))
				{
					auto& Override = Variant.OrderedAnimatorControllerOverrides.AddDefaulted_GetRef(); Override.Target = CurrentTarget;
					Override.Controller = ParseUnityObjectRef(Trimmed); Override.Order = ModificationOverrideOrder++;
					if (Override.Controller.FileId != 0 && Override.Controller.Guid.IsEmpty()) { Override.Controller.Guid = Entry.UnityGuid; }
					bPendingAnimatorControllerOverride = false;
				}
				else if (PendingMaterialIndex != INDEX_NONE && Trimmed.StartsWith(TEXT("objectReference:")))
				{
					const FUnityObjectRefLite MaterialRef = ParseUnityObjectRef(Trimmed);
					if (CurrentTarget.FileId != 0)
					{
						FUnityPrefabMaterialOverrideData& OrderedOverride = Variant.OrderedMaterialOverrides.AddDefaulted_GetRef();
						OrderedOverride.Target = CurrentTarget;
						OrderedOverride.MaterialIndex = PendingMaterialIndex;
						OrderedOverride.Material = MaterialRef;
						OrderedOverride.Order = ModificationOverrideOrder++;
					}
					PendingMaterialIndex = INDEX_NONE;
				}
				else if (PendingBlendShapeIndex != INDEX_NONE && Trimmed.StartsWith(TEXT("value:")))
				{
					FString ValueText;
					if (CurrentTarget.FileId != 0 && ExtractInlineValue(Trimmed, TEXT("value"), ValueText))
					{
						const float Weight = ParseFloatValue(ValueText, 0.0f);
						FUnityPrefabBlendShapeOverrideData& OrderedOverride = Variant.OrderedBlendShapeOverrides.AddDefaulted_GetRef();
						OrderedOverride.Target = CurrentTarget;
						OrderedOverride.BlendShapeIndex = PendingBlendShapeIndex;
						OrderedOverride.Weight = Weight;
						OrderedOverride.Order = ModificationOverrideOrder++;
					}
					PendingBlendShapeIndex = INDEX_NONE;
				}
				else if (bPendingActiveOverride && Trimmed.StartsWith(TEXT("value:")))
				{
					if (CurrentTarget.FileId != 0)
					{
						const bool bActiveOverride = ParseUnityBoolValue(Trimmed, TEXT("value"), true);
						FUnityPrefabActiveOverrideData& OrderedOverride = Variant.OrderedActiveOverrides.AddDefaulted_GetRef();
						OrderedOverride.Target = CurrentTarget;
						OrderedOverride.bActive = bActiveOverride;
						OrderedOverride.Order = ModificationOverrideOrder++;
					}
					bPendingActiveOverride = false;
				}
				else if (bPendingRendererEnabledOverride && Trimmed.StartsWith(TEXT("value:")))
				{
					if (CurrentTarget.FileId != 0)
					{
						const bool bEnabledOverride = ParseUnityBoolValue(Trimmed, TEXT("value"), true);
						FUnityPrefabRendererEnabledOverrideData& OrderedOverride = Variant.OrderedRendererEnabledOverrides.AddDefaulted_GetRef();
						OrderedOverride.Target = CurrentTarget;
						OrderedOverride.bEnabled = bEnabledOverride;
						OrderedOverride.Order = ModificationOverrideOrder++;
					}
					bPendingRendererEnabledOverride = false;
				}
			}

			if (!Variant.SourcePrefabGuid.IsEmpty())
			{
				CaptureUnityPrefabStructuralOverrides(Variant, Block);
				Context.PrefabVariants.Add(MoveTemp(Variant));
			}
		}

		const int64 FileId = ParseUnityBlockFileId(Block);
		if (FileId == 0)
		{
			continue;
		}

		if (HasUnityYamlClass(Block, TEXT("Animator")))
		{
			FParsedAnimatorAvatar AnimatorAvatar;
			AnimatorAvatar.ComponentFileId = FileId;
			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					AnimatorAvatar.GameObjectFileId = ParseUnityObjectRef(Trimmed).FileId;
				}
				else if (Trimmed.StartsWith(TEXT("m_Avatar:")))
				{
					AnimatorAvatar.AvatarGuid = ParseUnityObjectRef(Trimmed).Guid;
				}
			}
			if (AnimatorAvatar.GameObjectFileId != 0)
			{
				ParsedAnimatorAvatars.Add(MoveTemp(AnimatorAvatar));
			}
			continue;
		}

		if (HasUnityYamlClass(Block, TEXT("GameObject")))
		{
			FUnityPrefabGameObjectData GameObject;
			GameObject.Name = FString::Printf(TEXT("GameObject_%lld"), FileId);

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_Name:")))
				{
					ExtractInlineValue(Trimmed, TEXT("m_Name"), GameObject.Name);
				}
				else if (Trimmed.StartsWith(TEXT("m_IsActive:")))
				{
					GameObject.bActive = ParseUnityBoolValue(Trimmed, TEXT("m_IsActive"), true);
				}
			}

			GameObjects.Add(FileId, MoveTemp(GameObject));
			continue;
		}

		if (HasUnityYamlClass(Block, TEXT("Transform")) || HasUnityYamlClass(Block, TEXT("RectTransform")))
		{
			FUnityPrefabTransformData Transform;
			Transform.UnityFileId = FileId;

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					Transform.GameObject = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("m_CorrespondingSourceObject:")))
				{
					Transform.CorrespondingSourceObject = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("m_PrefabInstance:")))
				{
					Transform.PrefabInstanceFileId = ParseUnityObjectRef(Trimmed).FileId;
				}
				else if (Trimmed.StartsWith(TEXT("m_Father:")))
				{
					Transform.Father = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("m_LocalPosition:")) || Trimmed.StartsWith(TEXT("m_AnchoredPosition3D:")))
				{
					Transform.LocalPosition = ParseUnityVector3(Trimmed, Transform.LocalPosition);
				}
				else if (Trimmed.StartsWith(TEXT("m_LocalRotation:")))
				{
					Transform.LocalRotation = ParseUnityQuaternion(Trimmed, Transform.LocalRotation);
				}
				else if (Trimmed.StartsWith(TEXT("m_LocalScale:")))
				{
					Transform.LocalScale = ParseUnityVector3(Trimmed, Transform.LocalScale);
				}
			}

			Transforms.Add(FileId, Transform);
			if (Transform.GameObject.FileId != 0)
			{
				GameObjectToTransform.Add(Transform.GameObject.FileId, FileId);
			}
			continue;
		}

		if (HasUnityYamlClass(Block, TEXT("MeshFilter")))
		{
			FUnityPrefabMeshFilterData MeshFilter;

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					MeshFilter.GameObject = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("m_Mesh:")))
				{
					MeshFilter.Mesh = ParseUnityObjectRef(Trimmed);
				}
			}

			if (MeshFilter.GameObject.FileId != 0)
			{
				MeshFiltersByGameObject.Add(MeshFilter.GameObject.FileId, MeshFilter);
			}
			continue;
		}

		const bool bSkinned = HasUnityYamlClass(Block, TEXT("SkinnedMeshRenderer"));
		const bool bMeshRenderer = HasUnityYamlClass(Block, TEXT("MeshRenderer"));
		if (bSkinned || bMeshRenderer)
		{
			FUnityPrefabRendererData Renderer;
			Renderer.Source = &Entry;
			Renderer.Name = FPaths::GetBaseFilename(Entry.UnityPath);
			Renderer.UnityFileId = FileId;
			Renderer.bSkinned = bSkinned;
			Renderer.Score = bSkinned ? 100 : 10;

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			bool bReadingMaterials = false;
			bool bReadingBlendShapeWeights = false;
			bool bReadingBones = false;
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (bReadingBones && !Trimmed.StartsWith(TEXT("- ")))
				{
					bReadingBones = false;
				}
				if (Trimmed.StartsWith(TEXT("m_Name:")))
				{
					ExtractInlineValue(Trimmed, TEXT("m_Name"), Renderer.Name);
				}
				else if (Trimmed.StartsWith(TEXT("m_CorrespondingSourceObject:")))
				{
					Renderer.CorrespondingSourceObject = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("m_PrefabInstance:")))
				{
					Renderer.PrefabInstanceIdentity = AppendUnityPrefabInstanceIdentity(
						FString(),
						Entry.UnityGuid,
						ParseUnityObjectRef(Trimmed).FileId);
				}
				else if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					Renderer.GameObjectFileId = ParseUnityObjectRef(Trimmed).FileId;
				}
				else if (Trimmed.StartsWith(TEXT("m_Enabled:")))
				{
					Renderer.bRendererEnabled = ParseUnityBoolValue(Trimmed, TEXT("m_Enabled"), true);
				}
				else if (Trimmed.StartsWith(TEXT("m_Mesh:")))
				{
					Renderer.Mesh = ParseUnityObjectRef(Trimmed);
				}
				else if (bSkinned && Trimmed.StartsWith(TEXT("m_Bones:")))
				{
					bReadingBones = !Trimmed.Contains(TEXT("[]"));
					bReadingMaterials = false;
					bReadingBlendShapeWeights = false;
				}
				else if (bReadingBones && Trimmed.StartsWith(TEXT("- ")))
				{
					FUnityObjectRefLite Bone = ParseUnityObjectRef(Trimmed);
					if (Bone.Guid.IsEmpty())
					{
						Bone.Guid = Entry.UnityGuid;
					}
					Renderer.Bones.Add(MoveTemp(Bone));
				}
				else if (bSkinned && Trimmed.StartsWith(TEXT("m_RootBone:")))
				{
					Renderer.RootBone = ParseUnityObjectRef(Trimmed);
					if (Renderer.RootBone.Guid.IsEmpty())
					{
						Renderer.RootBone.Guid = Entry.UnityGuid;
					}
				}
				else if (Trimmed.StartsWith(TEXT("m_Materials:")))
				{
					Renderer.bHasSerializedMaterials = true;
					bReadingMaterials = !Trimmed.Contains(TEXT("[]"));
					bReadingBlendShapeWeights = false;
				}
				else if (bSkinned && Trimmed.StartsWith(TEXT("m_BlendShapeWeights:")))
				{
					Renderer.bHasSerializedBlendShapeWeights = true;
					bReadingBlendShapeWeights = !Trimmed.Contains(TEXT("[]"));
					bReadingMaterials = false;
				}
				else if (bReadingMaterials && Trimmed.StartsWith(TEXT("- ")))
				{
					ApplyUnityPrefabMaterialOverride(
						Renderer,
						Renderer.Materials.Num(),
						ParseUnityObjectRef(Trimmed));
				}
				else if (bReadingMaterials && !Trimmed.StartsWith(TEXT("- ")) && !Trimmed.StartsWith(TEXT("{")) && Trimmed.Contains(TEXT(":")) && !Trimmed.StartsWith(TEXT("data:")))
				{
					bReadingMaterials = false;
				}
				else if (bReadingBlendShapeWeights && Trimmed.StartsWith(TEXT("- ")))
				{
					Renderer.BlendShapeWeights.Add(ParseFloatValue(Trimmed.RightChop(2), 0.0f));
				}
				else if (bReadingBlendShapeWeights && !Trimmed.StartsWith(TEXT("- ")))
				{
					bReadingBlendShapeWeights = false;
				}
			}

			ParsedRenderers.Add(MoveTemp(Renderer));
		}

		if (HasUnityYamlClass(Block, TEXT("ParticleSystem")))
		{
			FUnityParticleSystemData ParticleSystem;
			ParticleSystem.Source = &Entry;
			ParticleSystem.Name = FPaths::GetBaseFilename(Entry.UnityPath);
			ParticleSystem.UnityFileId = FileId;

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_Name:")))
				{
					ExtractInlineValue(Trimmed, TEXT("m_Name"), ParticleSystem.Name);
				}
				else if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					ParticleSystem.GameObjectFileId = ParseUnityObjectRef(Trimmed).FileId;
				}
				else if (Trimmed.StartsWith(TEXT("m_Enabled:")))
				{
					ParticleSystem.bActive = ParseUnityBoolValue(Trimmed, TEXT("m_Enabled"), true);
				}
				else if (Trimmed.StartsWith(TEXT("lengthInSec:")))
				{
					FString Value;
					if (ExtractInlineValue(Trimmed, TEXT("lengthInSec"), Value))
					{
						ParticleSystem.LengthInSeconds = ParseFloatValue(Value, ParticleSystem.LengthInSeconds);
					}
				}
				else if (Trimmed.StartsWith(TEXT("simulationSpeed:")))
				{
					FString Value;
					if (ExtractInlineValue(Trimmed, TEXT("simulationSpeed"), Value))
					{
						ParticleSystem.SimulationSpeed = ParseFloatValue(Value, ParticleSystem.SimulationSpeed);
					}
				}
				else if (Trimmed.StartsWith(TEXT("looping:")))
				{
					ParticleSystem.bLooping = ParseUnityBoolValue(Trimmed, TEXT("looping"), true);
				}
				else if (Trimmed.StartsWith(TEXT("playOnAwake:")))
				{
					ParticleSystem.bPlayOnAwake = ParseUnityBoolValue(Trimmed, TEXT("playOnAwake"), true);
				}
				else if (Trimmed.StartsWith(TEXT("prewarm:")))
				{
					ParticleSystem.bPrewarm = ParseUnityBoolValue(Trimmed, TEXT("prewarm"), false);
				}
				else if (Trimmed.StartsWith(TEXT("scalingMode:")))
				{
					FString Value;
					if (ExtractInlineValue(Trimmed, TEXT("scalingMode"), Value))
					{
						ParticleSystem.ScalingMode = static_cast<int32>(ParseInt64Value(Value, ParticleSystem.ScalingMode));
					}
				}
				else if (Trimmed.StartsWith(TEXT("moveWithTransform:")))
				{
					FString Value;
					if (ExtractInlineValue(Trimmed, TEXT("moveWithTransform"), Value))
					{
						ParticleSystem.SimulationSpace = static_cast<int32>(ParseInt64Value(Value, ParticleSystem.SimulationSpace));
					}
				}
			}
			ParseUnityParticleFloatCurveInRange(Lines, 0, Lines.Num(), TEXT("startDelay"), ParticleSystem.StartDelay);

			int32 ModuleStart = INDEX_NONE;
			int32 ModuleEnd = INDEX_NONE;
			if (FindUnityYamlNamedBlock(Lines, TEXT("InitialModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.MaxParticles = FMath::Max(0, ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("maxNumParticles"), ParticleSystem.MaxParticles));
				ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startLifetime"), ParticleSystem.StartLifetime);
				ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startSpeed"), ParticleSystem.StartSpeed);
				ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startSize"), ParticleSystem.StartSize);
				ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startSizeY"), ParticleSystem.StartSizeY);
				ParticleSystem.bStartSize3D = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("size3D"), false);
				ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startRotation"), ParticleSystem.StartRotation);
				ParseUnityParticleColorCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startColor"), ParticleSystem.StartColor);
				ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("gravityModifier"), ParticleSystem.GravityModifier);
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("ShapeModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bShapeEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bShapeEnabled)
				{
					ParticleSystem.ShapeType = ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("type"), ParticleSystem.ShapeType);
					ParseUnityYamlFloatValueInRange(Lines, ModuleStart, ModuleEnd, TEXT("angle"), ParticleSystem.ShapeAngleDegrees);
					ParseUnityYamlFloatValueInRange(Lines, ModuleStart, ModuleEnd, TEXT("randomDirectionAmount"), ParticleSystem.ShapeRandomDirectionAmount);
					ParseUnityYamlFloatValueInRange(Lines, ModuleStart, ModuleEnd, TEXT("sphericalDirectionAmount"), ParticleSystem.ShapeSphericalDirectionAmount);
					auto ParseShapeVector = [&](const TCHAR* Key, FVector& OutValue)
					{
						const int32 LineIndex = FindUnityYamlPropertyInRange(Lines, ModuleStart, ModuleEnd, Key);
						if (LineIndex != INDEX_NONE)
						{
							OutValue = ParseUnityVector3(Lines[LineIndex].TrimStartAndEnd(), OutValue);
						}
					};
					ParseShapeVector(TEXT("m_Position"), ParticleSystem.ShapePosition);
					ParseShapeVector(TEXT("m_Rotation"), ParticleSystem.ShapeRotationEuler);
					ParseShapeVector(TEXT("m_Scale"), ParticleSystem.ShapeScale);

					FUnityParticleFloatCurve ShapeRadius;
					float ShapeRadiusValue = 0.0f;
					if (ParseUnityYamlFloatValueInRange(Lines, ModuleStart, ModuleEnd, TEXT("radius"), ShapeRadiusValue))
					{
						ParticleSystem.ShapeRadius = FMath::Max(ShapeRadiusValue, 0.0f);
					}
					else if (ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("radius"), ShapeRadius))
					{
						ParticleSystem.ShapeRadius = FMath::Max(ShapeRadius.GetMaximum(0.0f), 0.0f);
					}
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("EmissionModule"), ModuleStart, ModuleEnd))
			{
				const bool bEmissionEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), true);
				if (bEmissionEnabled)
				{
					ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("rateOverTime"), ParticleSystem.EmissionRateOverTime);
					ParseUnityParticleBurstsInRange(Lines, ModuleStart, ModuleEnd, ParticleSystem.Bursts);
				}
				else
				{
					ParticleSystem.EmissionRateOverTime.MinMaxState = 1;
					ParticleSystem.EmissionRateOverTime.Scalar = 0.0f;
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("SizeModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bSizeOverLifetimeEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bSizeOverLifetimeEnabled)
				{
					// SizeModule keeps X in "curve"; Y and Z exist only with separateAxes.
					ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("curve"), ParticleSystem.SizeOverLifetime);
					ParticleSystem.bSizeOverLifetimeSeparateAxes = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("separateAxes"), false);
					if (ParticleSystem.bSizeOverLifetimeSeparateAxes)
					{
						ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("y"), ParticleSystem.SizeOverLifetimeY);
					}
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("RotationModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bRotationOverLifetimeEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bRotationOverLifetimeEnabled)
				{
					ParseUnityParticleVectorCurveInRange(Lines, ModuleStart, ModuleEnd, ParticleSystem.RotationOverLifetime, TEXT("curve"));
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("ColorModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bColorOverLifetimeEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bColorOverLifetimeEnabled)
				{
					ParseUnityParticleColorCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("gradient"), ParticleSystem.ColorOverLifetime);
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("VelocityModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bVelocityOverLifetimeEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bVelocityOverLifetimeEnabled)
				{
					ParseUnityParticleVectorCurveInRange(Lines, ModuleStart, ModuleEnd, ParticleSystem.VelocityOverLifetime);
					ParticleSystem.bVelocityOverLifetimeInWorldSpace = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("inWorldSpace"), false);
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("ForceModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bForceOverLifetimeEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bForceOverLifetimeEnabled)
				{
					ParseUnityParticleVectorCurveInRange(Lines, ModuleStart, ModuleEnd, ParticleSystem.ForceOverLifetime);
					ParticleSystem.bForceOverLifetimeInWorldSpace = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("inWorldSpace"), false);
				}
			}
			if (FindUnityYamlNamedBlock(Lines, TEXT("UVModule"), ModuleStart, ModuleEnd))
			{
				ParticleSystem.bTextureSheetAnimationEnabled = ParseUnityYamlBoolInRange(Lines, ModuleStart, ModuleEnd, TEXT("enabled"), false);
				if (ParticleSystem.bTextureSheetAnimationEnabled)
				{
					ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("frameOverTime"), ParticleSystem.TextureSheetFrameOverTime);
					ParseUnityParticleFloatCurveInRange(Lines, ModuleStart, ModuleEnd, TEXT("startFrame"), ParticleSystem.TextureSheetStartFrame);
					ParticleSystem.TextureSheetTilesX = FMath::Max(1, ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("tilesX"), 1));
					ParticleSystem.TextureSheetTilesY = FMath::Max(1, ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("tilesY"), 1));
					ParticleSystem.TextureSheetAnimationType = ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("animationType"), 0);
					ParticleSystem.TextureSheetCycles = FMath::Max(1, ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("cycles"), 1));
					ParticleSystem.TextureSheetRowMode = ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("rowMode"), 0);
					ParticleSystem.TextureSheetRowIndex = ParseUnityYamlIntInRange(Lines, ModuleStart, ModuleEnd, TEXT("rowIndex"), 0);
				}
			}

			if (ParticleSystem.GameObjectFileId != 0)
			{
				ParticleSystemsByGameObject.Add(ParticleSystem.GameObjectFileId, MoveTemp(ParticleSystem));
			}
		}

		if (HasUnityYamlClass(Block, TEXT("ParticleSystemRenderer")))
		{
			FUnityParticleSystemRendererLite Renderer;
			Renderer.UnityFileId = FileId;

			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			bool bReadingMaterials = false;
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					Renderer.GameObjectFileId = ParseUnityObjectRef(Trimmed).FileId;
				}
				else if (Trimmed.StartsWith(TEXT("m_Enabled:")))
				{
					Renderer.bEnabled = ParseUnityBoolValue(Trimmed, TEXT("m_Enabled"), true);
				}
				else if (Trimmed.StartsWith(TEXT("m_RenderMode:")))
				{
					FString Value;
					if (ExtractInlineValue(Trimmed, TEXT("m_RenderMode"), Value))
					{
						Renderer.RenderMode = static_cast<int32>(ParseInt64Value(Value, Renderer.RenderMode));
					}
				}
				else if (Trimmed.StartsWith(TEXT("m_RenderAlignment:")))
				{
					FString Value;
					if (ExtractInlineValue(Trimmed, TEXT("m_RenderAlignment"), Value))
					{
						Renderer.RenderAlignment = static_cast<int32>(ParseInt64Value(Value, Renderer.RenderAlignment));
					}
				}
				else if (Trimmed.StartsWith(TEXT("m_Materials:")))
				{
					bReadingMaterials = true;
				}
				else if (bReadingMaterials && Trimmed.StartsWith(TEXT("- ")))
				{
					if (!Renderer.Material.IsValid())
					{
						Renderer.Material = ParseUnityObjectRef(Trimmed);
					}
				}
				else if (bReadingMaterials && !Trimmed.StartsWith(TEXT("- ")) && !Trimmed.StartsWith(TEXT("{")) && Trimmed.Contains(TEXT(":")) && !Trimmed.StartsWith(TEXT("data:")))
				{
					bReadingMaterials = false;
				}
			}

			if (Renderer.GameObjectFileId != 0)
			{
				ParticleRenderersByGameObject.Add(Renderer.GameObjectFileId, Renderer);
			}
		}

		if (HasUnityYamlClass(Block, TEXT("ParentConstraint")))
		{
			FUnityParentConstraintLite Constraint;
			enum class EConstraintList : uint8
			{
				None,
				TranslationOffsets,
				RotationOffsets,
				Sources
			};
			EConstraintList List = EConstraintList::None;
			TArray<FString> Lines;
			SplitUnityYamlLogicalLines(Block, Lines);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				FString Value;
				if (List == EConstraintList::TranslationOffsets && Trimmed.StartsWith(TEXT("- ")))
				{
					Constraint.TranslationOffsets.Add(ParseUnityVector3(Trimmed, FVector::ZeroVector));
				}
				else if (List == EConstraintList::RotationOffsets && Trimmed.StartsWith(TEXT("- ")))
				{
					Constraint.RotationOffsets.Add(ParseUnityVector3(Trimmed, FVector::ZeroVector));
				}
				else if (List == EConstraintList::Sources && Trimmed.StartsWith(TEXT("- sourceTransform:")))
				{
					// A source in another asset cannot drive this prefab's hierarchy.
					const FUnityObjectRefLite Source = ParseUnityObjectRef(Trimmed);
					FUnityParentConstraintSourceLite& SourceData = Constraint.Sources.AddDefaulted_GetRef();
					SourceData.SourceTransformFileId = Source.Guid.IsEmpty() ? Source.FileId : 0;
				}
				else if (List == EConstraintList::Sources && Trimmed.StartsWith(TEXT("weight:")) &&
					Constraint.Sources.Num() > 0 && ExtractInlineValue(Trimmed, TEXT("weight"), Value))
				{
					Constraint.Sources.Last().Weight = ParseFloatValue(Value, 1.0f);
				}
				else if (Trimmed.StartsWith(TEXT("m_GameObject:")))
				{
					Constraint.GameObjectFileId = ParseUnityObjectRef(Trimmed).FileId;
					List = EConstraintList::None;
				}
				else if (Trimmed.StartsWith(TEXT("m_Enabled:")))
				{
					Constraint.bEnabled = ParseUnityBoolValue(Trimmed, TEXT("m_Enabled"), true);
					List = EConstraintList::None;
				}
				else if (Trimmed.StartsWith(TEXT("m_Active:")))
				{
					Constraint.bActive = ParseUnityBoolValue(Trimmed, TEXT("m_Active"), false);
					List = EConstraintList::None;
				}
				else if (Trimmed.StartsWith(TEXT("m_Weight:")) && ExtractInlineValue(Trimmed, TEXT("m_Weight"), Value))
				{
					Constraint.Weight = ParseFloatValue(Value, 1.0f);
					List = EConstraintList::None;
				}
				else if (Trimmed.StartsWith(TEXT("m_AffectTranslation")) || Trimmed.StartsWith(TEXT("m_AffectRotation")))
				{
					const int32 ColonIndex = Trimmed.Find(TEXT(":"));
					if (ColonIndex != INDEX_NONE && ParseInt64Value(Trimmed.Mid(ColonIndex + 1).TrimStartAndEnd(), 1) == 0)
					{
						Constraint.bAffectsAllAxes = false;
					}
					List = EConstraintList::None;
				}
				else if (Trimmed.StartsWith(TEXT("m_TranslationOffsets:")))
				{
					List = Trimmed.Contains(TEXT("[]")) ? EConstraintList::None : EConstraintList::TranslationOffsets;
				}
				else if (Trimmed.StartsWith(TEXT("m_RotationOffsets:")))
				{
					List = Trimmed.Contains(TEXT("[]")) ? EConstraintList::None : EConstraintList::RotationOffsets;
				}
				else if (Trimmed.StartsWith(TEXT("m_Sources:")))
				{
					List = Trimmed.Contains(TEXT("[]")) ? EConstraintList::None : EConstraintList::Sources;
				}
				else if (!Trimmed.StartsWith(TEXT("- ")))
				{
					List = EConstraintList::None;
				}
			}

			if (Constraint.GameObjectFileId != 0)
			{
				ParentConstraintsByGameObject.Add(Constraint.GameObjectFileId, MoveTemp(Constraint));
			}
		}

		if (HasUnityYamlClass(Block, TEXT("MonoBehaviour")) && (Block.Contains(TEXT("VRCAvatarDescriptor")) || Block.Contains(TEXT("m_ViewPosition")) || Block.Contains(TEXT("customEyeLookSettings"))))
		{
			bPrefabHasAvatarDescriptor = true;
		}
	}

	// Unity may omit the GUID on stripped-object references even though the
	// owning PrefabInstance names its source asset. Normalize those references at
	// the asset boundary, where PrefabInstance fileID is still available and
	// therefore identifies exactly one source. Downstream maps must never mix an
	// empty-GUID address with the equivalent GUID-qualified address.
	TMap<int64, FString> SourceGuidByPrefabInstanceFileId;
	TSet<int64> AmbiguousPrefabInstanceFileIds;
	for (const FUnityPrefabVariantData& Variant : Context.PrefabVariants)
	{
		if (Variant.Source != &Entry || Variant.PrefabInstanceFileId == 0 ||
			Variant.SourcePrefabGuid.IsEmpty())
		{
			continue;
		}
		if (const FString* ExistingGuid =
				SourceGuidByPrefabInstanceFileId.Find(
					Variant.PrefabInstanceFileId))
		{
			if (!ExistingGuid->Equals(
					Variant.SourcePrefabGuid,
					ESearchCase::IgnoreCase))
			{
				SourceGuidByPrefabInstanceFileId.Remove(
					Variant.PrefabInstanceFileId);
				AmbiguousPrefabInstanceFileIds.Add(
					Variant.PrefabInstanceFileId);
			}
		}
		else if (!AmbiguousPrefabInstanceFileIds.Contains(
			Variant.PrefabInstanceFileId))
		{
			SourceGuidByPrefabInstanceFileId.Add(
				Variant.PrefabInstanceFileId,
				Variant.SourcePrefabGuid);
		}
	}

	auto NormalizeSourceObjectForPrefabInstance = [
		&SourceGuidByPrefabInstanceFileId](
			FUnityObjectRefLite& SourceObject,
			int64 PrefabInstanceFileId)
	{
		if (SourceObject.FileId == 0 || !SourceObject.Guid.IsEmpty() ||
			PrefabInstanceFileId == 0)
		{
			return;
		}
		if (const FString* SourceGuid =
				SourceGuidByPrefabInstanceFileId.Find(PrefabInstanceFileId))
		{
			SourceObject.Guid = *SourceGuid;
		}
	};

	for (int32 ObjectIndex = SerializedObjectStartIndex;
		 ObjectIndex < Context.PrefabSerializedObjects.Num();
		 ++ObjectIndex)
	{
		FUnityPrefabObjectAliasData& Object =
			Context.PrefabSerializedObjects[ObjectIndex];
		NormalizeSourceObjectForPrefabInstance(
			Object.CorrespondingSourceObject,
			Object.PrefabInstanceFileId);
	}
	for (TPair<int64, FUnityPrefabTransformData>& Pair : Transforms)
	{
		NormalizeSourceObjectForPrefabInstance(
			Pair.Value.CorrespondingSourceObject,
			Pair.Value.PrefabInstanceFileId);
	}
	for (FUnityPrefabRendererData& Renderer : ParsedRenderers)
	{
		if (Renderer.CorrespondingSourceObject.FileId == 0 ||
			!Renderer.CorrespondingSourceObject.Guid.IsEmpty())
		{
			continue;
		}
		const FUnityPrefabVariantData* UniqueVariant = nullptr;
		for (const FUnityPrefabVariantData& Variant : Context.PrefabVariants)
		{
			if (Variant.Source != &Entry || Variant.PrefabInstanceFileId == 0 ||
				Variant.SourcePrefabGuid.IsEmpty())
			{
				continue;
			}
			const FString InstanceIdentity = MakeUnityPrefabInstanceSegment(
				Entry.UnityGuid,
				Variant.PrefabInstanceFileId);
			if (!Renderer.PrefabInstanceIdentity.Equals(
					InstanceIdentity,
					ESearchCase::IgnoreCase))
			{
				continue;
			}
			if (UniqueVariant)
			{
				UniqueVariant = nullptr;
				break;
			}
			UniqueVariant = &Variant;
		}
		if (UniqueVariant)
		{
			Renderer.CorrespondingSourceObject.Guid =
				UniqueVariant->SourcePrefabGuid;
		}
	}

	for (FUnityPrefabVariantData& Variant : Context.PrefabVariants)
	{
		if (Variant.Source != &Entry || Variant.SourcePrefabGuid.IsEmpty())
		{
			continue;
		}
		auto NormalizeModificationTarget = [&Variant](
			FUnityObjectRefLite& Target)
		{
			if (Target.FileId != 0 && Target.Guid.IsEmpty())
			{
				Target.Guid = Variant.SourcePrefabGuid;
			}
		};
		for (FUnityPrefabMaterialOverrideData& Override :
			 Variant.OrderedMaterialOverrides)
		{
			NormalizeModificationTarget(Override.Target);
		}
		for (FUnityPrefabActiveOverrideData& Override :
			 Variant.OrderedActiveOverrides)
		{
			NormalizeModificationTarget(Override.Target);
		}
		for (FUnityPrefabRendererEnabledOverrideData& Override :
			 Variant.OrderedRendererEnabledOverrides)
		{
			NormalizeModificationTarget(Override.Target);
		}
		for (FUnityPrefabBlendShapeOverrideData& Override :
			 Variant.OrderedBlendShapeOverrides)
		{
			NormalizeModificationTarget(Override.Target);
		}
		for (FUnityPrefabRendererArraySizeOverrideData& Override :
			 Variant.OrderedRendererArraySizeOverrides)
		{
			NormalizeModificationTarget(Override.Target);
		}
		for (FUnityPrefabAnimatorAvatarOverrideData& Override :
			 Variant.OrderedAnimatorAvatarOverrides)
		{
			NormalizeModificationTarget(Override.Target);
		}
		for (auto& Override : Variant.OrderedAnimatorControllerOverrides) { NormalizeModificationTarget(Override.Target); }
		for (auto& Override : Variant.OrderedAnimatorDescriptorOverrides) { NormalizeModificationTarget(Override.Target); }
		for (auto& Override : Variant.OrderedNameOverrides) { NormalizeModificationTarget(Override.Key); }
		for (auto& Override : Variant.OrderedAnimatorRootMotionOverrides) { NormalizeModificationTarget(Override.Key); }
		for (FUnityPrefabTransformComponentOverrideData& Override :
			 Variant.OrderedTransformOverrides)
		{
			NormalizeModificationTarget(Override.Target);
			const FString TargetKey = MakeUnityPrefabTargetKey(Override.Target);
			if (!TargetKey.IsEmpty())
			{
				FUnityPrefabTransformOverrideData& TransformOverride =
					Variant.TransformOverridesByTargetKey.FindOrAdd(TargetKey);
				TransformOverride.Target = Override.Target;
				SetUnityTransformOverrideComponent(
					TransformOverride,
					Override.TransformGroup,
					Override.ComponentIndex,
					Override.Value);
			}
		}
		for (TPair<int64, FUnityObjectRefLite>& Pair :
			 Variant.AddedGameObjectParentSourcesByTransform)
		{
			NormalizeModificationTarget(Pair.Value);
		}
	}

	TMap<int64, int32> SerializedObjectIndexByLocalFileId;
	TSet<int64> AmbiguousSerializedObjectFileIds;
	for (int32 ObjectIndex = SerializedObjectStartIndex;
		 ObjectIndex < Context.PrefabSerializedObjects.Num();
		 ++ObjectIndex)
	{
		const int64 LocalFileId =
			Context.PrefabSerializedObjects[ObjectIndex].LocalFileId;
		if (LocalFileId == 0 || AmbiguousSerializedObjectFileIds.Contains(LocalFileId))
		{
			continue;
		}
		if (SerializedObjectIndexByLocalFileId.Contains(LocalFileId))
		{
			SerializedObjectIndexByLocalFileId.Remove(LocalFileId);
			AmbiguousSerializedObjectFileIds.Add(LocalFileId);
		}
		else
		{
			SerializedObjectIndexByLocalFileId.Add(LocalFileId, ObjectIndex);
		}
	}

	for (int32 ObjectIndex = SerializedObjectStartIndex;
		 ObjectIndex < Context.PrefabSerializedObjects.Num();
		 ++ObjectIndex)
	{
		FUnityPrefabObjectAliasData& Object =
			Context.PrefabSerializedObjects[ObjectIndex];

		const int64 GameObjectFileId = Object.Kind == EUnityPrefabObjectKind::GameObject
			? Object.LocalFileId
			: Object.CanonicalGameObject.FileId;
		if (GameObjectFileId != 0)
		{
			Object.Path = BuildUnityRendererPath(
				GameObjectFileId,
				GameObjects,
				Transforms,
				GameObjectToTransform);
		}
		if (Object.Kind != EUnityPrefabObjectKind::GameObject)
		{
			continue;
		}

		const int64 TransformFileId = GameObjectToTransform.FindRef(Object.LocalFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		const int32* SerializedTransformIndex =
			SerializedObjectIndexByLocalFileId.Find(TransformFileId);
		const FUnityPrefabObjectAliasData* SerializedTransform =
			SerializedTransformIndex
				? &Context.PrefabSerializedObjects[*SerializedTransformIndex]
				: nullptr;
		const FUnityPrefabTransformData* ParentTransform = Transform
			? Transforms.Find(Transform->Father.FileId)
			: nullptr;
		if (Transform && SerializedTransform &&
			SerializedTransform->Kind == EUnityPrefabObjectKind::Transform &&
			SerializedTransform->bHasSerializedParentTransform)
		{
			if (Transform->Father.FileId == 0)
			{
				Object.bCanonicalParentResolved = true;
			}
			else if (ParentTransform && ParentTransform->GameObject.FileId != 0)
			{
				Object.CanonicalParentGameObject.Guid = Entry.UnityGuid.ToLower();
				Object.CanonicalParentGameObject.FileId =
					ParentTransform->GameObject.FileId;
				Object.bCanonicalParentResolved = true;
			}
			else
			{
				// A locally added GameObject may be parented below a stripped
				// inherited Transform. Such a Transform legitimately serializes
				// m_GameObject as fileID 0, so the parent GameObject is available
				// only after that Transform has been bound to its source alias.
				// Retain the exact current-asset Transform address for the graph's
				// post-expansion parent-resolution pass.
				Object.PlacementParentTransformFileId =
					Transform->Father.FileId;
			}
		}
	}

	FinalizeUnityPrefabVariantTransforms(Context, Entry, Context.PrefabVariants, Transforms);

	FString RootAnimatorAvatarGuid;
	int64 RootAnimatorComponentFileId = 0;
	bool bRootAnimatorAmbiguous = false;
	for (const FParsedAnimatorAvatar& AnimatorAvatar : ParsedAnimatorAvatars)
	{
		const int64 TransformFileId = GameObjectToTransform.FindRef(AnimatorAvatar.GameObjectFileId);
		const FUnityPrefabTransformData* Transform = Transforms.Find(TransformFileId);
		// Only an Animator attached to an actual hierarchy root is a prefab-wide
		// Avatar signal. A locally added nested Animator in a prefab variant must
		// not replace the inherited root Animator merely because it is the only
		// Animator serialized in that variant file.
		if (!Transform || Transform->Father.FileId != 0)
		{
			continue;
		}
		if (RootAnimatorComponentFileId != 0 &&
			RootAnimatorComponentFileId != AnimatorAvatar.ComponentFileId)
		{
			bRootAnimatorAmbiguous = true;
			continue;
		}
		RootAnimatorComponentFileId = AnimatorAvatar.ComponentFileId;
		RootAnimatorAvatarGuid = AnimatorAvatar.AvatarGuid;
	}
	if (bRootAnimatorAmbiguous)
	{
		// A Prefab-wide Animator state is valid only for one hierarchy-root
		// component. Do not choose an Avatar by fileID when several roots exist.
		RootAnimatorComponentFileId = 0;
		RootAnimatorAvatarGuid.Reset();
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityPrefabRootAnimatorAmbiguous"),
			TEXT("Skipped Prefab-wide Animator Avatar state because more than one hierarchy-root Animator was serialized."),
			Entry.UnityGuid,
			Entry.UnityPath);
	}
	for (FUnityPrefabVariantData& Variant : Context.PrefabVariants)
	{
		if (Variant.Source == &Entry)
		{
			Variant.AnimatorAvatarGuid = RootAnimatorAvatarGuid;
			Variant.bHasLocalRootAnimatorAvatar = RootAnimatorComponentFileId != 0;
			Variant.LocalRootAnimatorComponentFileId = RootAnimatorComponentFileId;
		}
	}

	for (FUnityPrefabRendererData& Renderer : ParsedRenderers)
	{
		ResolveUnityPrefabRendererHierarchy(Context, Renderer, GameObjects, Transforms, GameObjectToTransform, MeshFiltersByGameObject);
		if (const int32* SerializedRendererIndex =
			SerializedObjectIndexByLocalFileId.Find(Renderer.UnityFileId))
		{
			FUnityPrefabObjectAliasData& SerializedRenderer =
				Context.PrefabSerializedObjects[*SerializedRendererIndex];
			if (SerializedRenderer.Kind == EUnityPrefabObjectKind::Renderer)
			{
				if (Renderer.bHasSerializedMaterials)
				{
					SerializedRenderer.bHasKnownMaterialArrayBaselineSize = true;
					SerializedRenderer.KnownMaterialArrayBaselineSize =
						Renderer.Materials.Num();
					for (int32 MaterialIndex = 0;
						 MaterialIndex < Renderer.Materials.Num();
						 ++MaterialIndex)
					{
						SerializedRenderer.MaterialOverrides.Add(
							MaterialIndex,
							Renderer.Materials[MaterialIndex]);
					}
				}
				if (Renderer.bHasSerializedBlendShapeWeights)
				{
					SerializedRenderer.bHasKnownBlendShapeArrayBaselineSize = true;
					SerializedRenderer.KnownBlendShapeArrayBaselineSize =
						Renderer.BlendShapeWeights.Num();
					for (int32 BlendShapeIndex = 0;
						 BlendShapeIndex < Renderer.BlendShapeWeights.Num();
						 ++BlendShapeIndex)
					{
						SerializedRenderer.BlendShapeOverrides.Add(
							BlendShapeIndex,
							Renderer.BlendShapeWeights[BlendShapeIndex]);
					}
				}
			}
		}
		Renderer.AnimatorAvatarGuid = RootAnimatorAvatarGuid;
		Renderer.RootAnimatorComponentFileId = RootAnimatorComponentFileId;
		AddUnityPrefabTargetKey(Renderer.RootAnimatorTargetKeys, Entry.UnityGuid, RootAnimatorComponentFileId);

		TArray<const FUnityPrefabVariantData*> MatchingInstanceVariants;
		for (const FUnityPrefabVariantData& Variant : Context.PrefabVariants)
		{
			if (Variant.Source != &Entry)
			{
				continue;
			}
			const bool bMatchesSource = Renderer.CorrespondingSourceObject.Guid.IsEmpty() ||
				Renderer.CorrespondingSourceObject.Guid.Equals(Variant.SourcePrefabGuid, ESearchCase::IgnoreCase);
			if (!bMatchesSource)
			{
				continue;
			}
			const FString InstanceSegment = MakeUnityPrefabInstanceSegment(
				Entry.UnityGuid,
				Variant.PrefabInstanceFileId);
			if (!Renderer.PrefabInstanceIdentity.IsEmpty() &&
				!InstanceSegment.IsEmpty() &&
				(Renderer.PrefabInstanceIdentity == InstanceSegment ||
				 Renderer.PrefabInstanceIdentity.EndsWith(TEXT(">") + InstanceSegment)))
			{
				MatchingInstanceVariants.Add(&Variant);
			}
			else if (Renderer.PrefabInstanceIdentity.IsEmpty() &&
				!Renderer.CorrespondingSourceObject.Guid.IsEmpty())
			{
				// Older Unity YAML may omit m_PrefabInstance on a stripped component.
				// Source GUID is safe only when it identifies one placement in this outer prefab.
				MatchingInstanceVariants.Add(&Variant);
			}
		}
		if (Renderer.PrefabInstanceIdentity.IsEmpty() &&
			MatchingInstanceVariants.Num() == 1 &&
			MatchingInstanceVariants[0])
		{
			// Some Unity versions omit m_PrefabInstance on stripped renderer
			// components. The source address is placement-safe only after it has
			// selected exactly one PrefabInstance in this asset.
			Renderer.PrefabInstanceIdentity = MakeUnityPrefabInstanceSegment(
				Entry.UnityGuid,
				MatchingInstanceVariants[0]->PrefabInstanceFileId);
		}
		if (!Renderer.PrefabInstanceIdentity.IsEmpty() || MatchingInstanceVariants.Num() == 1)
		{
			for (const FUnityPrefabVariantData* Variant : MatchingInstanceVariants)
			{
				if (!Variant)
				{
					continue;
				}
				const FUnityPrefabRendererData BaseRenderer = Renderer;
				ApplyUnityPrefabInstanceTransform(*Variant, BaseRenderer, Renderer);
			}
		}
		if (MatchingInstanceVariants.Num() == 1 &&
			Renderer.CorrespondingSourceObject.FileId != 0 &&
			IsUnityModelSourceGuidForPrefabSynthesis(
				Context,
				MatchingInstanceVariants[0]->SourcePrefabGuid))
		{
			Renderer.bModelPrefabRendererSection = true;
			// This importer creates the referenced FBX as a combined SkeletalMesh.
			// Normalize inherited MeshRenderer rows to that actual UE product so they
			// never enter the independent StaticMesh component path.
			Renderer.bSkinned = true;
			if (Renderer.CorrespondingSourceObject.Guid.IsEmpty())
			{
				Renderer.CorrespondingSourceObject.Guid =
					MatchingInstanceVariants[0]->SourcePrefabGuid;
			}
		}

		if (!Renderer.Mesh.IsValid() && Renderer.Materials.Num() == 0 &&
			(Renderer.PrefabInstanceIdentity.IsEmpty() || !Renderer.CorrespondingSourceObject.IsValid()))
		{
			continue;
		}

		Renderer.bPrefabHasAvatarDescriptor = bPrefabHasAvatarDescriptor;
		if (bPrefabHasAvatarDescriptor)
		{
			Renderer.Score += 25;
		}
		Renderer.Score += Renderer.Materials.Num();
		if (Renderer.bSkinned && !Renderer.IsVisible())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnitySkinnedRendererInactive"),
				FString::Printf(
					TEXT("%s is inactive in the Unity hierarchy or its renderer is disabled and will be hidden in the preview Blueprint."),
					*(Renderer.RendererPath.IsEmpty() ? Renderer.Name : Renderer.RendererPath)),
				Entry.UnityGuid,
				Entry.UnityPath);
		}
		Context.PrefabRenderers.Add(MoveTemp(Renderer));
	}

	for (TPair<int64, FUnityParticleSystemData>& Pair : ParticleSystemsByGameObject)
	{
		FUnityParticleSystemData& ParticleSystem = Pair.Value;
		if (const FUnityParticleSystemRendererLite* Renderer = ParticleRenderersByGameObject.Find(Pair.Key))
		{
			ParticleSystem.RendererFileId = Renderer->UnityFileId;
			ParticleSystem.RendererMaterial = Renderer->Material;
			ParticleSystem.RenderMode = Renderer->RenderMode;
			ParticleSystem.RenderAlignment = Renderer->RenderAlignment;
			ParticleSystem.bRendererEnabled = Renderer->bEnabled;
		}

		ResolveUnityParticleSystemHierarchy(
			Context,
			Entry,
			ParticleSystem,
			GameObjects,
			Transforms,
			GameObjectToTransform,
			ParentConstraintsByGameObject);
		if (ParticleSystem.bPlacementConstraintApproximated)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityParticleParentConstraintApproximated"),
				FString::Printf(
					TEXT("%s follows a ParentConstraint with several sources, a partial weight or masked axes; the strongest source is used as a rigid parent."),
					*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath)),
				Entry.UnityGuid,
				Entry.UnityPath);
		}
		if (ParticleSystem.RendererFileId == 0 && !ParticleSystem.RendererMaterial.IsValid())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityParticleRendererMissing"),
				FString::Printf(
					TEXT("%s has a Unity ParticleSystem but no ParticleSystemRenderer was resolved; Niagara conversion will use the default sprite material."),
					*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath)),
				Entry.UnityGuid,
				Entry.UnityPath);
		}
		Context.ParticleSystems.Add(MoveTemp(ParticleSystem));
	}

}
