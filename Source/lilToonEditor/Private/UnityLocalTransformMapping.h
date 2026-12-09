#pragma once

#include "CoreMinimal.h"

/**
 * Exact axis conversion from a Unity ModelImporter node-local delta to the
 * translated node-local space produced by UE 5.8's uFBX importer. Position
 * units are resolved separately: descendants can still be in FBX file units.
 *
 * Position columns form a signed permutation. RotationBasis is the proper
 * orthogonal representative used for L * Delta * L^-1. Scale components are
 * kept as an unsigned permutation so a handedness reflection cannot change
 * authored scale signs. There is deliberately no default/fallback mapping.
 */
struct FUnityToUnrealLocalTransformMapping
{
	FVector PositionFromUnityX = FVector::ForwardVector;
	FVector PositionFromUnityY = FVector::RightVector;
	FVector PositionFromUnityZ = FVector::UpVector;
	FQuat RotationBasis = FQuat::Identity;
	FIntVector ScaleComponentFromUnity = FIntVector(0, 1, 2);
	bool bValid = false;
};

enum class EUnityLocalTransformMappingResolution : uint8
{
	Missing,
	Unique,
	Ambiguous,
	Invalid
};

/** Validated component basis reconstructed from every top-level FBX node. */
struct FUnityModelComponentLocalTransformMapping
{
	EUnityLocalTransformMappingResolution Resolution =
		EUnityLocalTransformMappingResolution::Missing;
	FUnityToUnrealLocalTransformMapping Mapping;
};
