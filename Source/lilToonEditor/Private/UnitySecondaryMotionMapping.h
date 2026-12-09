#pragma once

#include "lilToonSecondaryMotion.h"
#include "UnitySecondaryMotionTypes.h"

/** Resolved shape of one chain that the parameter mapping needs. */
struct FUnitySecondaryMotionChainShape
{
	/** Chain elements, root first; tips included. */
	TArray<FlilToonSecondaryMotionChainBone> Bones;
	/** Distance from each element to its parent in cm (0 for the root). */
	TArray<float> SegmentLengthCm;
	/** Lossy scale applied to source radii and forces (largest absolute axis unless the source says otherwise). */
	float SourceScale = 1.f;
};

/**
 * Maps one component's serialized fields into physical units. The coefficients are
 * initial heuristics; the goal is a
 * reasonable starting point, not reproduction of the source solver.
 */
void MapUnitySecondaryMotionParameters(const FUnitySecondaryMotionComponentData& Component,
	const FUnitySecondaryMotionChainShape& Shape, FlilToonSecondaryMotionParameters& OutParameters,
	TArray<FString>& OutUnsupported);

/** Unity prefab space (left-handed, Y up) to UE (Z up) for directions. */
FVector ConvertUnitySecondaryMotionDirection(const FVector& UnityDirection);
