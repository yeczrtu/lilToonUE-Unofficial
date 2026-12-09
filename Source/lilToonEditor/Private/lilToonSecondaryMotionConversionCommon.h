#pragma once

#include "CoreMinimal.h"
#include "Logging/TokenizedMessage.h"

struct FReferenceSkeleton;
struct FRuntimeFloatCurve;
struct FlilToonSecondaryMotionChainBone;
struct FlilToonSecondaryMotionCollider;
struct FlilToonSecondaryMotionScalar;
class UlilToonSecondaryMotionAsset;
enum class ElilToonSecondaryMotionConverter : uint8;

/** "ControlRigDynamics" or "KawaiiPhysics", as recorded in import options and reports. */
const TCHAR* GetSecondaryMotionConverterName(ElilToonSecondaryMotionConverter Converter);

struct FlilToonSecondaryMotionConversionMessage
{
	EMessageSeverity::Type Severity = EMessageSeverity::Info;
	FString Code;
	FString Text;
};

/** Helpers shared by the converters (ControlRigDynamics, KawaiiPhysics); they read only the source-independent model. */
namespace lilToon::SecondaryMotion
{
constexpr float StandardGravityCm = 981.f;

/**
 * Chains without an angle limit get a wide one: unconstrained segments, tips in particular, fold
 * back over their parents under brisk motion even with air damping (up to 179 degrees on real
 * avatars). 120 degrees still lets hanging strands swing past horizontal; it only acts beyond that.
 */
constexpr float DefaultAngleLimitDeg = 120.f;

constexpr int32 TaperedCapsuleSegments = 3;

TArray<float> EvaluateAll(const FlilToonSecondaryMotionScalar& Scalar, TConstArrayView<const FlilToonSecondaryMotionChainBone*> Bones);

/**
 * Splits per-element values into a base value and a multiplier curve keyed at the elements'
 * chain positions. Elements that share a position but disagree (branches of different length)
 * get their mean; OutConflicts counts such positions. The curve is left untouched when the
 * values are flat.
 */
float SplitIntoMultiplier(const TArray<float>& Values, TConstArrayView<float> Positions, FRuntimeFloatCurve& OutCurve, int32& OutConflicts);

/**
 * Nesting level of each chain in Included: a chain whose root hangs below another chain's root
 * or simulated bones is one level after it, so that it follows that chain's simulated pose, as
 * nested chains do in the sources. INDEX_NONE for chains not included.
 */
TArray<int32> ComputeChainLevels(const UlilToonSecondaryMotionAsset& Source, const FReferenceSkeleton& RefSkeleton, const TArray<bool>& Included);

/** One straight capsule along the collider's +Z axis, centred at Center in the collider frame. */
struct FCapsuleSegment
{
	FVector Center = FVector::ZeroVector;
	float RadiusCm = 0.f;
	float LengthCm = 0.f;
};

/** The capsule itself, or for a tapered capsule a row of capsules, each as wide as its wider end. */
TArray<FCapsuleSegment> SplitCapsule(const FlilToonSecondaryMotionCollider& Collider);
}
