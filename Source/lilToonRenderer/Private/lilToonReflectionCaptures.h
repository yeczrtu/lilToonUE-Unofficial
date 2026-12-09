#pragma once

#include "CoreMinimal.h"
#include "Math/DoubleFloat.h"
#include "Templates/SharedPointer.h"

class FRHITexture;
class FViewInfo;

/** Upper bound of UE Reflection Captures composited by one lilToon draw. */
inline constexpr int32 GlilToonMaxReflectionCapturesPerDraw = 8;

/** One UE Reflection Capture in the layout of lilToonReflectionCapture.ush. */
struct FlilToonReflectionCapture
{
	/** World influence sphere. It only selects the captures of a draw. */
	FVector3d WorldPosition = FVector3d::ZeroVector;
	double Radius = 0.0;
	/** XYZ: high part of the world position, W: influence radius. */
	FVector4f PositionHighAndRadius = FVector4f(0, 0, 0, 0);
	/** XYZ: low part of the world position, W: 1 for a box, 0 for a sphere. */
	FVector4f PositionLowAndShape = FVector4f(0, 0, 0, 0);
	/** Brightness, cubemap array index, fade alpha, box transition distance. */
	FVector4f Properties = FVector4f(0, 0, 0, 0);
	/** XYZ: capture offset. */
	FVector4f Offset = FVector4f(0, 0, 0, 0);
	/** XYZ: rows of UE's world-to-box rotation and scale, W: box scale. */
	FVector4f BoxRows[3] = { FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0) };
};

struct FlilToonViewReflectionCaptures
{
	/** UE's SortedCaptures order: the smaller influence radius wins where captures overlap. */
	TArray<FlilToonReflectionCapture> Captures;
	FRHITexture* CubemapArray = nullptr;
};

/**
 * Converts one entry of UE's sorted capture list. Plane captures, unallocated
 * cubemaps and invalid radii return false and are not composited.
 */
bool MakelilToonReflectionCapture(
	const FDFVector3& Position,
	float Radius,
	const FVector4f& CaptureProperties,
	const FVector4f& CaptureOffsetAndAverageBrightness,
	const FMatrix44f& BoxTransform,
	const FVector4f& BoxScales,
	FlilToonReflectionCapture& OutCapture);

/**
 * Writes the indices of the captures whose influence sphere touches the draw
 * bounds, keeping the sorted order, and returns their count. Beyond the output
 * capacity the larger, lower-priority captures are dropped.
 */
int32 SelectlilToonReflectionCaptures(
	TConstArrayView<FlilToonReflectionCapture> Captures,
	const FVector3d& BoundsOrigin,
	double BoundsRadius,
	TArrayView<int32> OutIndices);

/**
 * Snapshot of the view's composited Reflection Captures, or null when the
 * view has none (show flag, r.ReflectionEnvironment, or no built captures).
 */
TSharedPtr<const FlilToonViewReflectionCaptures, ESPMode::ThreadSafe> BuildlilToonViewReflectionCaptures(const FViewInfo& View);
