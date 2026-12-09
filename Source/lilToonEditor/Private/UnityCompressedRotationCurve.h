#pragma once

#include "UnityAnimationTypes.h"

/** Unity 2022.3 text AnimationClip v7. On failure only the parsed path is retained. */
bool DecodeUnityCompressedRotationCurve(TConstArrayView<FString> Lines, int32 ClipVersion, int32 MaxKeys,
	FUnityAnimationTransformCurveData& Out, FString& Error);
