#include "lilToonUnityPackageImporterInternal.h"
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
#include "AnimationRuntime.h"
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
#include "lilToonUnityTransform.h"

#include "lilToonUnityPackageImporterPrefabInternal.h"

namespace UE::lilToon::UnityPackage::Private
{
FVector ConvertUnityPrefabPositionToUnreal(const FVector& UnityValue)
{
	return FVector(UnityValue.Z, UnityValue.X, UnityValue.Y) * 100.0;
}

FVector ConvertUnityPrefabScaleToUnreal(const FVector& UnityValue)
{
	return FVector(UnityValue.Z, UnityValue.X, UnityValue.Y);
}

FQuat ConvertUnityPrefabRotationToUnreal(const FVector4& UnityValue)
{
	return FQuat(UnityValue.Z, UnityValue.X, UnityValue.Y, UnityValue.W).GetNormalized();
}

FTransform ConvertUnityPrefabTransformToUnreal(
	const FVector& UnityPosition,
	const FVector4& UnityRotation,
	const FVector& UnityScale)
{
	return FTransform(
		ConvertUnityPrefabRotationToUnreal(UnityRotation),
		ConvertUnityPrefabPositionToUnreal(UnityPosition),
		ConvertUnityPrefabScaleToUnreal(UnityScale));
}

void ApplyUnityPrefabTransformToPreviewComponent(
	USceneComponent* Component,
	const FUnityPrefabRendererData* RendererData,
	bool bApplyPrefabTransform,
	const FUnityPrefabRendererData* TransformOriginRenderer)
{
	if (!Component || !RendererData || !bApplyPrefabTransform || !RendererData->bHasPrefabTransform)
	{
		return;
	}

	FTransform RelativeTransform = ConvertUnityPrefabTransformToUnreal(
		RendererData->PrefabPosition,
		RendererData->PrefabRotation,
		RendererData->PrefabScale);
	if (TransformOriginRenderer && TransformOriginRenderer->bHasPrefabTransform)
	{
		const FTransform OriginTransform = ConvertUnityPrefabTransformToUnreal(
			TransformOriginRenderer->PrefabPosition,
			TransformOriginRenderer->PrefabRotation,
			TransformOriginRenderer->PrefabScale);
		RelativeTransform = RelativeTransform.GetRelativeTransform(OriginTransform);
	}
	Component->SetRelativeTransform(RelativeTransform);
}

bool CompensatePreviewComponentForUnityFbxUnitScale(
	USceneComponent* Component,
	double UnitScaleToCentimeters)
{
	if (!Component ||
		!FMath::IsFinite(UnitScaleToCentimeters) ||
		UnitScaleToCentimeters <= UE_SMALL_NUMBER)
	{
		return false;
	}
	if (FMath::IsNearlyEqual(UnitScaleToCentimeters, 1.0, 1.0e-6))
	{
		return true;
	}

	FTransform RelativeTransform = Component->GetRelativeTransform();
	RelativeTransform.SetTranslation(
		RelativeTransform.GetTranslation() / UnitScaleToCentimeters);
	RelativeTransform.SetScale3D(
		RelativeTransform.GetScale3D() / UnitScaleToCentimeters);
	Component->SetRelativeTransform(RelativeTransform);
	return true;
}

FTransform ConvertUnityImportedFbxBoneAttachmentTransformToUnrealLegacy(
	const FVector& UnityPosition,
	const FVector4& UnityRotation,
	const FVector& UnityScale,
	bool bParentBakeAxisConversion,
	bool bAttachedRendererBakeAxisConversion)
{
	// These transforms are expressed in a Unity-imported FBX bone basis, not in
	// Unity world space. Both engines normalize the FBX source axes, but Unity's
	// bakeAxisConversion changes the basis in which the added child's local TRS
	// is evaluated. It belongs to each ModelImporter independently: the parent
	// controls the bone-local coordinate basis, while the attached renderer
	// controls its imported component basis. Convert between those target bases
	// directly; the ordinary prefab/world conversion above is intentionally not
	// used for this path.
	// The fixed bases assume a right-handed Y-up FBX (front +Z, right +X); the
	// unbaked parent basis also holds for Z-up. Other axis systems differ from
	// the per-file mapping that SkeletalMesh attachments use; the Unity-side
	// bone bases were measured in Unity 2022.3 (bakeAxisConversion).
	const double InvSqrtTwo = FMath::Sqrt(0.5);
	const FQuat UnityToUnrealParentBasis = bParentBakeAxisConversion
		? FQuat(1.0, 0.0, 0.0, 0.0)
		: FQuat(0.0, 0.0, 1.0, 0.0);
	const FQuat ImportedFbxComponentBasis = bAttachedRendererBakeAxisConversion
		? FQuat(InvSqrtTwo, 0.0, 0.0, InvSqrtTwo)
		: FQuat(0.0, InvSqrtTwo, InvSqrtTwo, 0.0);
	const FQuat UnityLocalRotation(
		UnityRotation.X,
		UnityRotation.Y,
		UnityRotation.Z,
		UnityRotation.W);
	const FQuat UnrealRotation = (
		UnityToUnrealParentBasis *
		UnityLocalRotation.GetNormalized() *
		ImportedFbxComponentBasis.Inverse()).GetNormalized();
	const FVector UnrealPosition = bParentBakeAxisConversion
		? FVector(UnityPosition.X, -UnityPosition.Y, -UnityPosition.Z) * 100.0
		: FVector(-UnityPosition.X, -UnityPosition.Y, UnityPosition.Z) * 100.0;

	return FTransform(
		UnrealRotation,
		UnrealPosition,
		FVector(UnityScale.X, UnityScale.Z, UnityScale.Y));
}

void ApplyUnityPrefabAttachmentTransformToPreviewComponent(
	const FlilToonUnityPackageImportContext& Context,
	USceneComponent* Component,
	const FUnityPrefabRendererData* RendererData,
	FName AttachBoneName)
{
	if (!Component ||
		!RendererData ||
		!RendererData->bHasPrefabAttachmentTransform ||
		AttachBoneName == NAME_None)
	{
		return;
	}

	bool bParentBakeAxisConversion = false;
	if (const FUnityModelImportSettings* ParentModelImportSettings =
		Context.ModelImportSettingsByGuid.Find(
			RendererData->PrefabAttachmentSourceObject.Guid))
	{
		bParentBakeAxisConversion =
			ParentModelImportSettings->bHasBakeAxisConversion &&
			ParentModelImportSettings->bBakeAxisConversion;
	}

	bool bAttachedRendererBakeAxisConversion = false;
	if (const FUnityModelImportSettings* AttachedRendererModelImportSettings =
		Context.ModelImportSettingsByGuid.Find(RendererData->Mesh.Guid))
	{
		bAttachedRendererBakeAxisConversion =
			AttachedRendererModelImportSettings->bHasBakeAxisConversion &&
			AttachedRendererModelImportSettings->bBakeAxisConversion;
	}

	Component->SetRelativeTransform(ConvertUnityImportedFbxBoneAttachmentTransformToUnrealLegacy(
		RendererData->PrefabAttachmentPosition,
		RendererData->PrefabAttachmentRotation,
		RendererData->PrefabAttachmentScale,
		bParentBakeAxisConversion,
		bAttachedRendererBakeAxisConversion));
	// UE's FBX skeleton retains the source scene's unit conversion in its bone
	// hierarchy, while Unity normalizes it before evaluating an added child's
	// local Transform. Cancel the source scene unit factor only; authored root,
	// non-uniform and animated bone scales remain intact.
	if (const double* UnitScaleToCentimeters =
		Context.ModelUnitScaleToCentimetersByGuid.Find(
			RendererData->PrefabAttachmentSourceObject.Guid))
	{
		CompensatePreviewComponentForUnityFbxUnitScale(
			Component,
			*UnitScaleToCentimeters);
	}
}

bool HasSourceTypedStaticMeshProduct(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid)
{
	const TArray<UStaticMesh*>* StaticMeshes =
		FindUnityGuidMapValue(Context.StaticMeshesByGuid, MeshGuid);
	return StaticMeshes && StaticMeshes->ContainsByPredicate(
		[](const UStaticMesh* StaticMesh)
		{
			return StaticMesh != nullptr;
		});
}

bool IsValidUnityAttachmentLocalMapping(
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
	const FIntVector& Scale = Mapping.ScaleComponentFromUnity;
	return Scale.X >= 0 && Scale.X < 3 &&
		Scale.Y >= 0 && Scale.Y < 3 &&
		Scale.Z >= 0 && Scale.Z < 3 &&
		Scale.X != Scale.Y && Scale.X != Scale.Z && Scale.Y != Scale.Z;
}

bool IsFiniteUnityAttachmentQuaternion(const FVector4& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) &&
		FMath::IsFinite(Value.Z) && FMath::IsFinite(Value.W) &&
		Value.SizeSquared() > UE_SMALL_NUMBER;
}

bool TryConvertUnityImportedFbxBoneAttachmentTransformToUnreal(
	const FVector& UnityPosition,
	const FVector4& UnityRotation,
	const FVector& UnityScale,
	const FUnityToUnrealLocalTransformMapping& ParentBoneMapping,
	const FUnityToUnrealLocalTransformMapping& AttachedModelComponentMapping,
	FTransform& OutTransform)
{
	if (!IsValidUnityAttachmentLocalMapping(ParentBoneMapping) ||
		!IsValidUnityAttachmentLocalMapping(AttachedModelComponentMapping) ||
		UnityPosition.ContainsNaN() || UnityScale.ContainsNaN() ||
		!IsFiniteUnityAttachmentQuaternion(UnityRotation))
	{
		return false;
	}

	const FQuat ParentBasis = ParentBoneMapping.RotationBasis.GetNormalized();
	const FQuat ChildBasis =
		AttachedModelComponentMapping.RotationBasis.GetNormalized();
	const FQuat UnityLocalRotation(
		UnityRotation.X,
		UnityRotation.Y,
		UnityRotation.Z,
		UnityRotation.W);
	const FVector UnrealPosition = (
		ParentBoneMapping.PositionFromUnityX * UnityPosition.X +
		ParentBoneMapping.PositionFromUnityY * UnityPosition.Y +
		ParentBoneMapping.PositionFromUnityZ * UnityPosition.Z) * 100.0;
	FVector UnrealScale(
		UnityScale[AttachedModelComponentMapping.ScaleComponentFromUnity.X],
		UnityScale[AttachedModelComponentMapping.ScaleComponentFromUnity.Y],
		UnityScale[AttachedModelComponentMapping.ScaleComponentFromUnity.Z]);

	// RotationBasis is the proper representative of a possibly reflected signed
	// permutation. Preserve the cross-model parity in child-local scale so the
	// complete linear transform remains exact when the two FBXs have different
	// handedness.
	const double ParentParity = FVector::DotProduct(
		ParentBoneMapping.PositionFromUnityX,
		FVector::CrossProduct(
			ParentBoneMapping.PositionFromUnityY,
			ParentBoneMapping.PositionFromUnityZ));
	const double ChildParity = FVector::DotProduct(
		AttachedModelComponentMapping.PositionFromUnityX,
		FVector::CrossProduct(
			AttachedModelComponentMapping.PositionFromUnityY,
			AttachedModelComponentMapping.PositionFromUnityZ));
	if (ParentParity * ChildParity < 0.0)
	{
		UnrealScale *= -1.0;
	}

	OutTransform = FTransform(
		(ParentBasis * UnityLocalRotation.GetNormalized() *
		 ChildBasis.Inverse()).GetNormalized(),
		UnrealPosition,
		UnrealScale);
	return !OutTransform.ContainsNaN();
}

bool TryBuildUnityPrefabSkeletalAttachmentTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	FTransform& OutTransform,
	FString& OutFailureReason)
{
	OutFailureReason.Reset();
	const FUnityObjectRefLite& ParentObject =
		Renderer.PrefabAttachmentSourceObject;
	const TMap<int64, FUnityModelSourceTransformData>* ParentTransforms =
		FindUnityGuidMapValue(
			Context.ModelSourceTransformsByGuid,
			ParentObject.Guid);
	const FUnityModelSourceTransformData* ParentTransform = ParentTransforms
		? ParentTransforms->Find(ParentObject.FileId)
		: nullptr;
	if (!ParentTransform)
	{
		OutFailureReason = FString::Printf(
			TEXT("canonical parent Transform %s:%lld has no raw FBX joint state"),
			*ParentObject.Guid,
			ParentObject.FileId);
		return false;
	}

	bool bUseBakedParentMapping = false;
	if (const FUnityModelImportSettings* ParentSettings = FindUnityGuidMapValue(
			Context.ModelImportSettingsByGuid,
			ParentObject.Guid))
	{
		bUseBakedParentMapping = ParentSettings->bHasBakeAxisConversion &&
			ParentSettings->bBakeAxisConversion;
	}
	const FUnityToUnrealLocalTransformMapping& ParentMapping =
		bUseBakedParentMapping
			? ParentTransform->BakedToUnrealLocalMapping
			: ParentTransform->UnbakedToUnrealLocalMapping;
	if (!IsValidUnityAttachmentLocalMapping(ParentMapping))
	{
		OutFailureReason = FString::Printf(
			TEXT("canonical parent Transform %s:%lld has no valid UE 5.8 local mapping"),
			*ParentObject.Guid,
			ParentObject.FileId);
		return false;
	}

	const FUnityModelComponentLocalTransformMapping* ChildMapping =
		FindUnityGuidMapValue(
			Context.ModelComponentLocalTransformMappingsByGuid,
			Renderer.Mesh.Guid);
	if (!ChildMapping ||
		ChildMapping->Resolution != EUnityLocalTransformMappingResolution::Unique ||
		!IsValidUnityAttachmentLocalMapping(ChildMapping->Mapping))
	{
		OutFailureReason = FString::Printf(
			TEXT("attached model %s has no unique top-level UE 5.8 component mapping"),
			*Renderer.Mesh.Guid);
		return false;
	}

	if (!TryConvertUnityImportedFbxBoneAttachmentTransformToUnreal(
			Renderer.PrefabAttachmentPosition,
			Renderer.PrefabAttachmentRotation,
			Renderer.PrefabAttachmentScale,
			ParentMapping,
			ChildMapping->Mapping,
			OutTransform))
	{
		OutFailureReason = TEXT("attachment TRS or local mapping is invalid");
		return false;
	}

	const double* UnitScaleToCentimeters = FindUnityGuidMapValue(
		Context.ModelUnitScaleToCentimetersByGuid,
		ParentObject.Guid);
	if (!UnitScaleToCentimeters ||
		!FMath::IsFinite(*UnitScaleToCentimeters) ||
		*UnitScaleToCentimeters <= UE_SMALL_NUMBER)
	{
		OutFailureReason = TEXT("parent FBX source-unit scale is unavailable or invalid");
		return false;
	}
	OutTransform.SetTranslation(
		OutTransform.GetTranslation() / *UnitScaleToCentimeters);
	OutTransform.SetScale3D(
		OutTransform.GetScale3D() / *UnitScaleToCentimeters);
	if (OutTransform.ContainsNaN())
	{
		OutFailureReason = TEXT("source-unit compensation produced an invalid transform");
		return false;
	}
	return true;
}

FQuat GetUnityParticleComponentBasis()
{
	// Maps Unity X/Y/Z onto Unreal Y/Z/X, the same permutation as
	// ConvertUnityPrefabPositionToUnreal. Appending it to a converted rotation
	// keeps the component's local axes equal to the Unity Transform's axes.
	return FQuat(0.5, 0.5, 0.5, 0.5);
}

FTransform MakeUnityParticleShapeTransform(const FUnityParticleSystemData& ParticleSystem)
{
	if (!ParticleSystem.bShapeEnabled)
	{
		return FTransform::Identity;
	}
	return FTransform(
		UE::lilToon::Unity::QuaternionFromEulerAngles(ParticleSystem.ShapeRotationEuler, 4),
		ParticleSystem.ShapePosition);
}

namespace
{
FTransform MakeUnityParticleTransform(const FVector& Position, const FVector4& Rotation, const FVector& Scale)
{
	return FTransform(FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W).GetNormalized(), Position, Scale);
}

FVector4 MakeUnityParticleRotationVector(const FQuat& Rotation)
{
	const FQuat Normalized = Rotation.GetNormalized();
	return FVector4(Normalized.X, Normalized.Y, Normalized.Z, Normalized.W);
}

/** Unity prefab-space pose of the particle's emitter frame (shape frame), with the particle's own scale. */
FTransform MakeUnityParticleEmitterPrefabTransform(const FUnityParticleSystemData& ParticleSystem)
{
	return MakeUnityParticleShapeTransform(ParticleSystem) * MakeUnityParticleTransform(
		ParticleSystem.PrefabPosition,
		ParticleSystem.PrefabRotation,
		ParticleSystem.PrefabScale);
}

FTransform MakeUnityParticleOriginTransform(const FUnityPrefabRendererData* OriginRenderer)
{
	return OriginRenderer && OriginRenderer->bHasPrefabTransform
		? MakeUnityParticleTransform(OriginRenderer->PrefabPosition, OriginRenderer->PrefabRotation, FVector::OneVector)
		: FTransform::Identity;
}

FVector ConvertUnityParticlePositionWithMapping(const FUnityToUnrealLocalTransformMapping& Mapping, const FVector& UnityPosition)
{
	return (Mapping.PositionFromUnityX * UnityPosition.X +
		Mapping.PositionFromUnityY * UnityPosition.Y +
		Mapping.PositionFromUnityZ * UnityPosition.Z) * 100.0;
}

/**
 * Unity prefab-space pose relative to the origin renderer, converted into the
 * root component's space. The emitter keeps Unity's local axes, so its child
 * basis is the identity and only the mapping's basis is applied.
 */
FTransform ConvertUnityParticlePrefabPoseToComponent(
	const FTransform& UnityPrefabTransform,
	const FUnityPrefabRendererData* OriginRenderer,
	const FUnityToUnrealLocalTransformMapping& Mapping)
{
	const FTransform Relative = UnityPrefabTransform.GetRelativeTransform(MakeUnityParticleOriginTransform(OriginRenderer));
	return FTransform(
		(Mapping.RotationBasis.GetNormalized() * Relative.GetRotation().GetNormalized()).GetNormalized(),
		ConvertUnityParticlePositionWithMapping(Mapping, Relative.GetTranslation()));
}

/**
 * Converts a Unity TRS expressed in an imported-model bone's local space and
 * cancels the FBX unit factor UE keeps in the bone hierarchy, so the component
 * ends up with a world scale of one.
 */
bool TryConvertUnityParticleBoneLocalTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& ParentObject,
	const FTransform& UnityBoneLocalTransform,
	FTransform& OutTransform,
	FString& OutFailureReason)
{
	OutFailureReason.Reset();
	const TMap<int64, FUnityModelSourceTransformData>* ParentTransforms =
		FindUnityGuidMapValue(Context.ModelSourceTransformsByGuid, ParentObject.Guid);
	const FUnityModelSourceTransformData* ParentTransform = ParentTransforms
		? ParentTransforms->Find(ParentObject.FileId)
		: nullptr;
	if (!ParentTransform)
	{
		OutFailureReason = FString::Printf(
			TEXT("canonical parent Transform %s:%lld has no raw FBX joint state"),
			*ParentObject.Guid,
			ParentObject.FileId);
		return false;
	}

	bool bUseBakedParentMapping = false;
	if (const FUnityModelImportSettings* ParentSettings =
		FindUnityGuidMapValue(Context.ModelImportSettingsByGuid, ParentObject.Guid))
	{
		bUseBakedParentMapping = ParentSettings->bHasBakeAxisConversion && ParentSettings->bBakeAxisConversion;
	}
	const FUnityToUnrealLocalTransformMapping& ParentMapping = bUseBakedParentMapping
		? ParentTransform->BakedToUnrealLocalMapping
		: ParentTransform->UnbakedToUnrealLocalMapping;

	// A Niagara component keeps Unity's local axes (GetUnityParticleComponentBasis),
	// so its child basis is the identity.
	FUnityToUnrealLocalTransformMapping ParticleMapping;
	ParticleMapping.bValid = true;
	if (!TryConvertUnityImportedFbxBoneAttachmentTransformToUnreal(
			UnityBoneLocalTransform.GetTranslation(),
			MakeUnityParticleRotationVector(UnityBoneLocalTransform.GetRotation()),
			FVector::OneVector,
			ParentMapping,
			ParticleMapping,
			OutTransform))
	{
		OutFailureReason = TEXT("attachment TRS or parent bone mapping is invalid");
		return false;
	}

	const double* UnitScaleToCentimeters =
		FindUnityGuidMapValue(Context.ModelUnitScaleToCentimetersByGuid, ParentObject.Guid);
	if (!UnitScaleToCentimeters ||
		!FMath::IsFinite(*UnitScaleToCentimeters) ||
		*UnitScaleToCentimeters <= UE_SMALL_NUMBER)
	{
		OutFailureReason = TEXT("parent FBX source-unit scale is unavailable or invalid");
		return false;
	}
	OutTransform.SetTranslation(OutTransform.GetTranslation() / *UnitScaleToCentimeters);
	OutTransform.SetScale3D(FVector(1.0 / *UnitScaleToCentimeters));
	if (OutTransform.ContainsNaN())
	{
		OutFailureReason = TEXT("source-unit compensation produced an invalid transform");
		return false;
	}
	return true;
}
}

FUnityToUnrealLocalTransformMapping GetUnityParticlePrefabToComponentMapping(
	const FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* SkeletalMesh)
{
	// Each imported model knows how Unity's model space maps onto the UE
	// component space; characters are often turned relative to the plain axis
	// permutation. Without that data fall back to the permutation itself.
	const FString SourceGuid = FindUniqueSkeletalMeshSourceGuid(Context, SkeletalMesh);
	const FUnityModelComponentLocalTransformMapping* ComponentMapping =
		FindUnityGuidMapValue(Context.ModelComponentLocalTransformMappingsByGuid, SourceGuid);
	if (ComponentMapping &&
		ComponentMapping->Resolution == EUnityLocalTransformMappingResolution::Unique &&
		IsValidUnityAttachmentLocalMapping(ComponentMapping->Mapping))
	{
		return ComponentMapping->Mapping;
	}

	FUnityToUnrealLocalTransformMapping Mapping;
	Mapping.PositionFromUnityX = FVector(0.0, 1.0, 0.0);
	Mapping.PositionFromUnityY = FVector(0.0, 0.0, 1.0);
	Mapping.PositionFromUnityZ = FVector(1.0, 0.0, 0.0);
	Mapping.RotationBasis = GetUnityParticleComponentBasis();
	Mapping.ScaleComponentFromUnity = FIntVector(2, 0, 1);
	Mapping.bValid = true;
	return Mapping;
}

FTransform BuildUnityParticleRootRelativeTransform(
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityPrefabRendererData* OriginRenderer,
	const FUnityToUnrealLocalTransformMapping& Mapping)
{
	if (!ParticleSystem.bHasPrefabTransform)
	{
		return FTransform(Mapping.RotationBasis.GetNormalized());
	}

	// The emitter frame is the shape frame. Its translation keeps the particle's
	// hierarchy scale, like Unity's shape position; its own scale is applied to
	// emitter values instead so the component can keep a world scale of one.
	return ConvertUnityParticlePrefabPoseToComponent(
		MakeUnityParticleEmitterPrefabTransform(ParticleSystem),
		OriginRenderer,
		Mapping);
}

FTransform BuildUnityParticleBoneRelativeTransform(
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityParticlePlacementAnchor& Anchor,
	const FUnityPrefabRendererData* OriginRenderer,
	const FUnityToUnrealLocalTransformMapping& Mapping,
	const FTransform& TargetComponentTransform,
	const FTransform& BoneComponentTransform)
{
	// Unity's prefab pose and the imported reference pose can disagree about
	// where the bone is. Keep the Unity offset from the anchor and apply it at
	// the Unreal bone so the particle stays next to the bone it follows.
	const FTransform ParticleRootTransform = BuildUnityParticleRootRelativeTransform(ParticleSystem, OriginRenderer, Mapping);
	const FVector AnchorRootPosition = ConvertUnityParticlePrefabPoseToComponent(
		MakeUnityParticleTransform(Anchor.PrefabPosition, Anchor.PrefabRotation, Anchor.PrefabScale),
		OriginRenderer,
		Mapping).GetTranslation();
	const FTransform ParticleTargetTransform = ParticleRootTransform.GetRelativeTransform(TargetComponentTransform);
	const FVector AnchorTargetPosition = TargetComponentTransform.InverseTransformPosition(AnchorRootPosition);
	const FTransform DesiredTargetTransform(
		ParticleTargetTransform.GetRotation(),
		BoneComponentTransform.GetTranslation() + (ParticleTargetTransform.GetTranslation() - AnchorTargetPosition));
	return DesiredTargetTransform.GetRelativeTransform(BoneComponentTransform);
}

bool TryBuildUnityParticleSkeletalAttachmentTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem,
	FTransform& OutTransform,
	FString& OutFailureReason)
{
	return TryConvertUnityParticleBoneLocalTransform(
		Context,
		ParticleSystem.PrefabAttachmentSourceObject,
		MakeUnityParticleShapeTransform(ParticleSystem) * MakeUnityParticleTransform(
			ParticleSystem.PrefabAttachmentPosition,
			ParticleSystem.PrefabAttachmentRotation,
			ParticleSystem.PrefabAttachmentScale),
		OutTransform,
		OutFailureReason);
}

bool TryBuildUnityParticleNamedBoneAttachmentTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityParticlePlacementAnchor& Anchor,
	const USkeletalMesh* SkeletalMesh,
	FTransform& OutTransform,
	FString& OutFailureReason)
{
	// Unpacked prefabs serialize model bones as ordinary GameObjects with the
	// FBX node names, so the bone's raw FBX state is found by name.
	OutFailureReason.Reset();
	const FString SourceGuid = FindUniqueSkeletalMeshSourceGuid(Context, SkeletalMesh);
	const TMap<int64, FString>* ObjectNames = FindUnityGuidMapValue(Context.ModelObjectNamesByGuid, SourceGuid);
	const TSet<int64>* BoneFileIds = FindUnityGuidMapValue(Context.ModelBoneTransformFileIdsByGuid, SourceGuid);
	if (!ObjectNames || !BoneFileIds)
	{
		OutFailureReason = TEXT("the SkeletalMesh has no unique source model with bone names");
		return false;
	}

	int64 BoneFileId = 0;
	for (const TPair<int64, FString>& Pair : *ObjectNames)
	{
		if (Pair.Value == Anchor.Name && BoneFileIds->Contains(Pair.Key))
		{
			if (BoneFileId != 0)
			{
				OutFailureReason = FString::Printf(TEXT("more than one source bone is named '%s'"), *Anchor.Name);
				return false;
			}
			BoneFileId = Pair.Key;
		}
	}
	if (BoneFileId == 0)
	{
		OutFailureReason = FString::Printf(TEXT("no source bone is named '%s'"), *Anchor.Name);
		return false;
	}

	FUnityObjectRefLite SourceObject;
	SourceObject.Guid = SourceGuid;
	SourceObject.FileId = BoneFileId;
	const FTransform AnchorPrefabTransform = MakeUnityParticleTransform(Anchor.PrefabPosition, Anchor.PrefabRotation, Anchor.PrefabScale);
	return TryConvertUnityParticleBoneLocalTransform(
		Context,
		SourceObject,
		MakeUnityParticleEmitterPrefabTransform(ParticleSystem).GetRelativeTransform(AnchorPrefabTransform),
		OutTransform,
		OutFailureReason);
}

void AddUnityBoneNameCandidates(TArray<FString>& Candidates, FString Candidate)
{
	Candidate.TrimStartAndEndInline();
	if (Candidate.IsEmpty())
	{
		return;
	}

	Candidates.AddUnique(Candidate);
	Candidates.AddUnique(MakeSafeObjectName(Candidate));
	Candidate.ReplaceInline(TEXT("."), TEXT("_"));
	Candidates.AddUnique(Candidate);
	Candidates.AddUnique(MakeSafeObjectName(Candidate));
}

FName ResolveUnityBoneName(const USkeletalMesh* SkeletalMesh, const TArray<FString>& Candidates)
{
	if (!SkeletalMesh)
	{
		return NAME_None;
	}

	const FReferenceSkeleton& ReferenceSkeleton = SkeletalMesh->GetRefSkeleton();
	for (const FString& Candidate : Candidates)
	{
		const FName CandidateName(*Candidate);
		if (ReferenceSkeleton.FindBoneIndex(CandidateName) != INDEX_NONE)
		{
			return CandidateName;
		}
	}

	for (const FString& Candidate : Candidates)
	{
		for (int32 BoneIndex = 0; BoneIndex < ReferenceSkeleton.GetNum(); ++BoneIndex)
		{
			const FName BoneName = ReferenceSkeleton.GetBoneName(BoneIndex);
			if (BoneName.ToString().Equals(Candidate, ESearchCase::IgnoreCase))
			{
				return BoneName;
			}
		}
	}

	return NAME_None;
}

FName ResolveUnityParticleAnchorBoneName(const USkeletalMesh* SkeletalMesh, const FUnityParticlePlacementAnchor& Anchor)
{
	if (!SkeletalMesh || Anchor.Name.IsEmpty())
	{
		return NAME_None;
	}

	TArray<FString> Candidates;
	AddUnityBoneNameCandidates(Candidates, Anchor.Name);
	return ResolveUnityBoneName(SkeletalMesh, Candidates);
}

FTransform GetUnityReferenceBoneComponentTransform(const USkeletalMesh* SkeletalMesh, FName BoneName)
{
	if (!SkeletalMesh)
	{
		return FTransform::Identity;
	}
	const FReferenceSkeleton& ReferenceSkeleton = SkeletalMesh->GetRefSkeleton();
	const int32 BoneIndex = ReferenceSkeleton.FindBoneIndex(BoneName);
	return BoneIndex == INDEX_NONE
		? FTransform::Identity
		: FAnimationRuntime::GetComponentSpaceTransformRefPose(ReferenceSkeleton, BoneIndex);
}

FName ResolveUnityRendererAttachmentBoneNameLegacy(
	const FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* PrimarySkeletalMesh,
	const FUnityPrefabRendererData* PrimaryRenderer,
	const FUnityPrefabRendererData& Renderer)
{
	const FUnityObjectRefLite& SourceObject = Renderer.PrefabAttachmentSourceObject;
	if (!Renderer.bHasPrefabAttachmentTransform ||
		!PrimarySkeletalMesh ||
		!PrimaryRenderer ||
		!SourceObject.IsValid() ||
		SourceObject.FileId == 0)
	{
		return NAME_None;
	}

	bool bTargetsPrimaryMesh = PrimaryRenderer->Mesh.Guid.Equals(
		SourceObject.Guid,
		ESearchCase::IgnoreCase);
	if (!bTargetsPrimaryMesh)
	{
		if (const TArray<USkeletalMesh*>* SourceMeshes =
			Context.SkeletalMeshesByGuid.Find(SourceObject.Guid))
		{
			bTargetsPrimaryMesh = SourceMeshes->ContainsByPredicate(
				[PrimarySkeletalMesh](const USkeletalMesh* Candidate)
				{
					return Candidate == PrimarySkeletalMesh;
				});
		}
	}
	if (!bTargetsPrimaryMesh)
	{
		return NAME_None;
	}

	TArray<FString> Candidates;
	if (const TMap<int64, FString>* ObjectNames =
		Context.ModelObjectNamesByGuid.Find(SourceObject.Guid))
	{
		if (const FString* ObjectName = ObjectNames->Find(SourceObject.FileId))
		{
			AddUnityBoneNameCandidates(Candidates, *ObjectName);
		}
	}
	if (const TMap<int64, FString>* ObjectPaths =
		Context.ModelObjectPathsByGuid.Find(SourceObject.Guid))
	{
		if (const FString* ObjectPath = ObjectPaths->Find(SourceObject.FileId))
		{
			FString Path = *ObjectPath;
			Path.ReplaceInline(TEXT("\\"), TEXT("/"));
			while (Path.RemoveFromEnd(TEXT("/")))
			{
			}
			if (Path.EndsWith(TEXT("/Transform"), ESearchCase::IgnoreCase))
			{
				Path.LeftChopInline(10, EAllowShrinking::No);
			}
			int32 LastSeparatorIndex = INDEX_NONE;
			if (Path.FindLastChar(TEXT('/'), LastSeparatorIndex))
			{
				Path.RightChopInline(LastSeparatorIndex + 1, EAllowShrinking::No);
			}
			AddUnityBoneNameCandidates(Candidates, Path);
		}
	}

	return ResolveUnityBoneName(PrimarySkeletalMesh, Candidates);
}

FName ResolveUnityRendererAttachmentBoneNameExact(
	FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* TargetSkeletalMesh,
	const FUnityPrefabRendererData* TargetRenderer,
	const FUnityPrefabRendererData& AttachedRenderer)
{
	return AttachedRenderer.bHasPrefabAttachmentTransform
		? ResolveUnityModelAttachmentBoneNameExact(
			Context,
			TargetSkeletalMesh,
			TargetRenderer,
			AttachedRenderer.PrefabAttachmentSourceObject)
		: NAME_None;
}

FName ResolveUnityModelAttachmentBoneNameExact(
	FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* TargetSkeletalMesh,
	const FUnityPrefabRendererData* TargetRenderer,
	const FUnityObjectRefLite& SourceObject)
{
	if (!TargetSkeletalMesh || !TargetRenderer ||
		!SourceObject.IsValid() || SourceObject.FileId == 0)
	{
		return NAME_None;
	}

	const TArray<USkeletalMesh*>* SourceMeshes = FindUnityGuidMapValue(
		Context.SkeletalMeshesByGuid,
		SourceObject.Guid);
	if (!SourceMeshes || !SourceMeshes->Contains(TargetSkeletalMesh))
	{
		return NAME_None;
	}
	const TSet<int64>* BoneTransformFileIds = FindUnityGuidMapValue(
		Context.ModelBoneTransformFileIdsByGuid,
		SourceObject.Guid);
	if (!BoneTransformFileIds ||
		!BoneTransformFileIds->Contains(SourceObject.FileId))
	{
		return NAME_None;
	}
	const TMap<int64, FUnityModelSourceTransformData>* SourceTransforms =
		FindUnityGuidMapValue(
			Context.ModelSourceTransformsByGuid,
			SourceObject.Guid);
	const FUnityModelSourceTransformData* SourceTransform = SourceTransforms
		? SourceTransforms->Find(SourceObject.FileId)
		: nullptr;
	if (!SourceTransform)
	{
		return NAME_None;
	}

	return ResolveUnityImportedBoneNameBySourceIdentity(
		Context,
		TargetSkeletalMesh,
		SourceObject.Guid,
		*SourceTransform);
}

}
