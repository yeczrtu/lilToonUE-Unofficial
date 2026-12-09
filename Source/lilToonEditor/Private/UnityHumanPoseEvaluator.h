#pragma once

#include "UnityAnimationTypes.h"
#include "UnityFbxTypes.h"
#include "UnityHumanMuscleSchema.h"

/** Native Avatar evaluation in Unity metres and local axes. Does not change the UE reference pose. */
struct FUnityHumanPoseRig
{
	struct FJoint
	{
		int32 Node = INDEX_NONE;
		FQuat Pre = FQuat::Identity;
		FQuat Post = FQuat::Identity;
		FVector Sign = FVector::OneVector;
		FVector Min = FVector::ZeroVector;
		FVector Max = FVector::ZeroVector;
	};
	TArray<FUnityHumanSkeletonBone> Nodes;
	TArray<int32> Parents;
	TArray<FTransform> ReferenceWorld;
	FJoint Joints[UE::lilToon::UnityHuman::BoneCount];
	FUnityModelImportSettings Settings;
	FQuat ReferenceBodyFrame = FQuat::Identity;
	FVector ReferenceCenter = FVector::ZeroVector;
	double HumanScale = 1.0;
};

bool BuildUnityHumanPoseRig(const FUnityModelImportSettings& Settings, FUnityHumanPoseRig& OutRig, FString& OutReason);
/** Time is a clip time; the caller maps playback time (Loop Time, Cycle Offset). Loop Pose is applied here unless disabled. */
bool EvaluateUnityHumanPose(const FUnityHumanPoseRig& Rig, const FUnityAnimationClipData& Clip,
	float Time, TArray<FTransform>& OutLocalTransforms, TArray<FString>& OutUnresolved, bool bApplyLoopPose = true);
/**
 * Unity's Root Transform at a clip time, relative to the clip start, in the clip frame and Body units.
 * Baked components stay in the pose. Based Upon Feet takes the height from the feet. Saved Motion curves ignore
 * the clip's Root Transform settings.
 */
FTransform EvaluateUnityRootTransform(const FUnityAnimationClipData& Clip, float Time);

/** Saved limb IK goals (Left/Right Foot/Hand T/Q): Foot IK and OnAnimatorIK input, never part of the FK pose. */
bool IsUnitySavedIKGoalAttribute(const FString& Attribute);
bool HasUnitySavedIKGoals(const FUnityAnimationClipData& Clip);
/** Root Transform Position (Y) from the feet: the root height follows them, and the body is placed by them unless
 *  Based Upon Original also keeps its original height. Saved Motion curves ignore the setting. */
bool UsesUnityFeetHeight(const FUnityAnimationClipData& Clip);
/** Feet height in normalized units: the lower saved foot goal in the body's orientation (a missing goal is the body centre). */
double EvaluateUnityFeetHeight(const FUnityAnimationClipData& Clip, float Time);
