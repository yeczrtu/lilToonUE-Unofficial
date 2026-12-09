#pragma once

#include "CoreMinimal.h"

class USkeletalMesh;
struct FUnityHumanoidSkeletonPlan;

/** Authoring frames and shape geometry are independent of the imported bone axes. */
struct FUnityHumanoidControlLayout
{
	FString Role;
	FString Group;
	FString Label;
	/** Control frame: the Humanoid semantic frame, or the parent's axes for an extra bone. */
	FTransform Frame;
	/** Distance to the next joint, used to place shapes along the bone. */
	double Length = 0;
	FName Shape = TEXT("Circle_Thick");
	/** Shape center and half extents in the control frame; see the builder's shape fitting. */
	FVector ShapeCenter = FVector::ZeroVector;
	FVector ShapeExtent = FVector::OneVector;
	FQuat ShapeRotation = FQuat::Identity;
	/** A planar shape takes ShapeExtent's depth too, so it still reads when seen edge-on. */
	bool bShapeDepth = false;
	FLinearColor Color = FLinearColor::Yellow;
	/** Hand/foot descendant surface bounds in body-oriented axes about this joint. */
	FBox IKBounds = FBox(ForceInit);
	bool bExtra = false;
	bool bFinger = false;
};

struct FUnityHumanoidControlRigLayout
{
	TArray<FUnityHumanoidControlLayout> Bones;
	FQuat BodyRotation;
	FVector Up, Right, Forward;
	FTransform HandFrames[2];
	double HandWidths[2] = {};
	double Height = 0;
	double HalfWidth = 0;
	double Floor = 0;
};

/** Saturated colors shared by the generated controls, so they read against any outfit. */
namespace UnityHumanoidControlColors
{
inline const FLinearColor Left(0.f, 0.3f, 1.f);
inline const FLinearColor Right(1.f, 0.06f, 0.04f);
inline const FLinearColor Center(1.f, 0.85f, 0.f);
/** Finger curl proxies. */
inline const FLinearColor Proxy(0.1f, 1.f, 0.2f);
}

FUnityHumanoidControlRigLayout BuildUnityHumanoidControlRigLayout(
	const USkeletalMesh& Mesh, const FUnityHumanoidSkeletonPlan& Skeleton);
