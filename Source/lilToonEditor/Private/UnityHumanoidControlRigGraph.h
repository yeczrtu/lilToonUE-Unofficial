#pragma once

#include "CoreMinimal.h"
#include "Rigs/RigHierarchyDefines.h"

class UControlRigEditorAsset;

/** Metadata the generated graph reads from the Rig Hierarchy. */
namespace UnityHumanoidRigMetadata
{
/** On every FK control. RigElementKey: the bone the control writes. */
inline const TCHAR* FKBone = TEXT("lilToonFKBone");
/** On every FK control. RigElementKey: the element whose current pose the control's space follows. */
inline const TCHAR* FKDriver = TEXT("lilToonFKDriver");
/** On every FK control. Transform: the space relative to the driver. */
inline const TCHAR* FKSpaceInDriver = TEXT("lilToonFKSpaceInDriver");
/** On every FK control. Transform: the bone relative to the control. */
inline const TCHAR* FKBoneInControl = TEXT("lilToonFKBoneInControl");
/** On each IK goal. Transform: the upper bone's solver frame (X to the middle joint, Y to the bend side) relative to the bone. */
inline const TCHAR* LimbUpperFrame = TEXT("lilToonLimbUpperFrame");
/** On each IK goal. Transform: the middle bone's solver frame relative to the bone. */
inline const TCHAR* LimbLowerFrame = TEXT("lilToonLimbLowerFrame");
/** On each IK goal. Transform: the end bone relative to the goal. */
inline const TCHAR* LimbEndInGoal = TEXT("lilToonLimbEndInGoal");
/** On each IK goal. Float: the pole's distance from the middle joint. */
inline const TCHAR* LimbPoleDistance = TEXT("lilToonLimbPoleDistance");
}

/** FK controls of one body part, parents first. */
struct FUnityHumanoidRigPart
{
	FString Node;
	TArray<FRigElementKey> Controls;
};

struct FUnityHumanoidRigLimb : FUnityHumanoidRigPart
{
	FRigElementKey Upper, Lower, End, Goal, Pole;
	FName Switch;
	TArray<FRigElementKey> ShownWhenIK, ShownWhenFK;
};

struct FUnityHumanoidRigHand : FUnityHumanoidRigPart
{
	FRigElementKey HandProxy;
	TArray<FRigElementKey> FingerProxies;
	FName Switch;
	TArray<FRigElementKey> Shown;
};

struct FUnityHumanoidRigGraphSpec
{
	FUnityHumanoidRigPart Torso, Head, Extras;
	TArray<FUnityHumanoidRigPart> Shoulders, Feet;
	TArray<FUnityHumanoidRigLimb> Arms, Legs;
	TArray<FUnityHumanoidRigHand> Hands;
	FName ExtrasSwitch;
	TArray<FRigElementKey> ExtrasShown;
	/** Every FK control, parents first. */
	TArray<FRigElementKey> AllFK;
	/** Controls returned to their initial value before Backwards Solve reads the pose. */
	TArray<FRigElementKey> ResetControls;
	FRigElementKey Body, Pelvis;
};

/**
 * Builds the rig graph from standard Control Rig and RigVM nodes: one function per body part
 * (left and right share theirs), utility functions they call, and the Backwards and Forwards
 * Solve events that call them in order.
 */
bool BuildUnityHumanoidControlRigGraph(UControlRigEditorAsset& Editor, const FUnityHumanoidRigGraphSpec& Spec, FString& OutReason);
