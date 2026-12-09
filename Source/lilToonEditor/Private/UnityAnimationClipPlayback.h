#pragma once

#include "UnityAnimationTypes.h"

/**
 * Unity AnimationClip playback settings measured in Unity 2022.3. With Loop Time the clip plays
 * start + frac(t / L + Cycle Offset) * L and Loop Pose spreads the start/stop difference over the cycle;
 * without Loop Time both are ignored and the clip holds its end.
 */
struct FUnityClipPlayback
{
	explicit FUnityClipPlayback(const FUnityAnimationClipData& Clip);

	double Start = 0;
	double Length = 0;
	bool bLoop = false;
	/** Cycle Offset reduced to [0, 1). */
	double Phase = 0;
	bool bLoopPose = false;

	bool IsIdentity() const { return Phase == 0 && !bLoopPose; }
	/** Clip time at a playback time measured from the clip start. bEnd takes the end of the previous cycle at a cycle boundary. */
	double ClipTime(double PlaybackTime, int32* OutCycle = nullptr, bool bEnd = false) const;
	/** First playback time in [0, Length) that plays ClipTime. */
	double PlaybackTime(double ClipTime) const;
	/** Playback time at which the shifted cycle wraps from stop to start; negative without one. */
	double WrapTime() const { return bLoop && Phase > 0 ? (1 - Phase) * Length : -1; }
	/** Loop Pose weight u of a clip time; zero without Loop Pose. */
	double LoopPoseWeight(double ClipTime) const { return bLoopPose ? (ClipTime - Start) / Length : 0; }
};

/** Unity's quaternion weighting: the vector part scaled by Weight, w kept, renormalized. */
FQuat WeightUnityQuaternion(FQuat Delta, double Weight);
/** Loop Pose of a scalar curve value at a clip time: value + (start - stop) * u. */
float ApplyUnityLoopPose(const FUnityClipPlayback& Playback, const FUnityAnimationMorphCurveData& Curve, double ClipTime, float Value);
/** Loop Pose of a Transform evaluated at a clip time, given the same Transform at the clip start and stop. */
FTransform ApplyUnityLoopPose(const FUnityClipPlayback& Playback, double ClipTime, const FTransform& Value, const FTransform& StartValue, const FTransform& StopValue);
/**
 * The curve as played: keys in [Start, Start + Length] with the Cycle Offset and Loop Pose applied, so conversions
 * that subtract the clip start keep working. Returns the curve unchanged when the playback is the identity.
 */
FUnityAnimationMorphCurveData MakeUnityPlaybackCurve(const FUnityClipPlayback& Playback, const FUnityAnimationMorphCurveData& Curve);
TArray<FUnityAnimationObjectKey> MakeUnityPlaybackObjectKeys(const FUnityClipPlayback& Playback, TConstArrayView<FUnityAnimationObjectKey> Keys);
/** Unity's clip Mirror of Humanoid curves: muscles, translation DoF, Root and Motion. Other bindings are not mirrored. */
TMap<FString, FUnityAnimationMorphCurveData> MirrorUnityHumanoidCurves(const TMap<FString, FUnityAnimationMorphCurveData>& Curves);
