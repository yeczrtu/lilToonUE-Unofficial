#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

class UAnimSequence;
class UAnimationAsset;
class USkeletalMesh;
class USkeleton;
struct FlilToonUnityControllerMotion;

struct FUnityAnimationTargetCompatibility
{
	int32 ResolvedMorphCurveCount = 0;
	int32 ResolvedTransformCurveCount = 0;

	bool HasResolvedCurves() const
	{
		return ResolvedMorphCurveCount > 0 || ResolvedTransformCurveCount > 0;
	}
};

TMap<FString, FName> BuildMorphTargetLookup(const TSet<FName>& MorphTargetNames);
FName ResolveImportedMorphTargetName(
	const TSet<FName>& MorphTargetNames,
	const TMap<FString, FName>& MorphTargetLookup,
	const FUnityAnimationMorphCurveData& MorphCurve);
FUnityAnimationTargetCompatibility EvaluateUnityAnimationTargetCompatibility(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip,
	const USkeletalMesh* PreviewMesh);
bool IsUnityAnimationTransformBoundToBone(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip, const FString& Path,
	const TArray<USkeletalMesh*>& Targets);
/** Proves that this clip's pose channels address other imported meshes, not this Skeleton. */
bool IsUnityAnimationPoseForOtherSkeletons(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	const USkeletalMesh* Target, const TArray<USkeletalMesh*>& Targets);
/** True when the Animators that play this clip on the model have no Humanoid Avatar, so Unity ignores its Humanoid curves. */
bool IsUnityAnimationHumanoidIgnored(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip, const USkeletalMesh* Target);
/** The caller registers the returned asset (FAssetRegistryModule::AssetCreated) once its compression may run in the background. */
UAnimationAsset* CreateUnityAnimationAsset(
	FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip,
	USkeletalMesh* PreviewMesh,
	int32& OutUnresolvedMorphCount,
	TArray<FString>& OutUnresolvedBindings);
/**
 * A standard sequence for a Unity additive layer: the Skeleton reference pose composed with the clip's Unity
 * additive delta (the clip as played minus its Additive Reference Pose, or minus its start). Null when the reference
 * clip is missing; nothing is substituted for it. With bStateMirror, the variant of a mirrored state: the clip with the
 * opposite Mirror minus the reference pose as the clip plays without the state Mirror (measured). The caller registers the returned asset.
 */
UAnimSequence* CreateUnityAdditiveLayerAnimation(
	FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip,
	USkeletalMesh* PreviewMesh,
	TArray<FString>& OutUnresolvedBindings,
	bool bStateMirror = false);
/**
 * A standard sequence for a clip in a mirrored Unity AnimatorState: the clip with the opposite Mirror. Unity mirrors
 * the Humanoid pose and root motion as the clip Mirror does and plays the state half a cycle later; the Controller adds
 * that offset. The caller registers the returned asset.
 */
UAnimSequence* CreateUnityStateMirrorAnimation(
	FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip,
	USkeletalMesh* PreviewMesh,
	TArray<FString>& OutUnresolvedBindings);
