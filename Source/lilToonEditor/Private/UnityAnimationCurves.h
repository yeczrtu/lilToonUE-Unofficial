#pragma once

#include "UnityAnimationTypes.h"

/** Unity weights are horizontal Bezier handle fractions, not UE tangent lengths. */
float EvaluateUnityAnimationCurve(const FUnityAnimationMorphCurveData& Curve, float Time, float DefaultValue = 0.0f);
bool IsUnityAnimationCurveConstant(const FUnityAnimationMorphCurveData& Curve, float Start, float End);
bool IsUnityAnimationObjectCurveConstant(const FUnityAnimationObjectCurveData& Curve, float Start, float End);
const FUnityObjectRefLite* EvaluateUnityAnimationObjectCurve(const FUnityAnimationObjectCurveData& Curve, float Time);
FString MakeUnityAnimationBindingKey(const FUnityAnimationMorphCurveData& Curve);
FString DescribeUnityAnimationBinding(const FUnityAnimationMorphCurveData& Curve);

/**
 * Unity 2022.3 stores a runtime curve of a clip whose m_UseHighQualityCurve is off as dense samples when
 * its keys lie on the 1/SampleRate grid from its first key and keys * (3 + 4 * Components) >= Components *
 * frames spanned (Components: 1 float, 3 position/scale/Euler, 4 quaternion). Playback then interpolates
 * the samples linearly. Replaces such a curve by those samples with chord slopes; returns false otherwise.
 */
bool MakeUnityDenseAnimationCurve(FUnityAnimationMorphCurveData& Curve, int32 Components, float SampleRate);

double WrapUnityAnimationCurveTime(double Time, double First, double Last, int32 Mode);
float EvaluateUnityAnimationCurveKeys(TConstArrayView<FlilToonUnityCurveKey> Keys, float Time,
	int32 PreInfinity = 2, int32 PostInfinity = 2, float DefaultValue = 0);
