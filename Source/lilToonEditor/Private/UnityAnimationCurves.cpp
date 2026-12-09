#include "UnityAnimationCurves.h"

#include "Algo/AllOf.h"

namespace
{
/** Parsed keys are ordered. Strict selects the first key after Time. */
template <typename KeyType>
int32 FindKeyBoundary(const TArray<KeyType>& Keys, float Time, bool bStrict)
{
	int32 First = 0, Last = Keys.Num();
	while (First < Last)
	{
		const int32 Mid = First + (Last - First) / 2;
		if (bStrict ? Time < Keys[Mid].Time : Time <= Keys[Mid].Time) { Last = Mid; }
		else { First = Mid + 1; }
	}
	return First;
}

bool IsStep(const FUnityAnimationCurveKey& A, const FUnityAnimationCurveKey& B)
{
	return !FMath::IsFinite(A.OutSlope) || !FMath::IsFinite(B.InSlope);
}

bool SameReference(const FUnityObjectRefLite& A, const FUnityObjectRefLite& B)
{
	return A.FileId == B.FileId && A.Guid.Equals(B.Guid, ESearchCase::IgnoreCase) && A.Type == B.Type;
}


}

float EvaluateUnityAnimationCurve(const FUnityAnimationMorphCurveData& Curve, float Time, float DefaultValue)
{
	return Curve.bValid ? EvaluateUnityAnimationCurveKeys(Curve.Keys, Time, Curve.PreInfinity, Curve.PostInfinity, DefaultValue) : DefaultValue;
}

bool MakeUnityDenseAnimationCurve(FUnityAnimationMorphCurveData& Curve, int32 Components, float SampleRate)
{
	const auto& Keys = Curve.Keys;
	if (!Curve.bValid || Keys.Num() < 2 || Components <= 0 || !(SampleRate > 0)) { return false; }
	// Equal values with flat tangents are Unity's constant curves.
	if (Algo::AllOf(Keys, [&](const auto& K) { return K.Value == Keys[0].Value && K.InSlope == 0 && K.OutSlope == 0; })) { return false; }
	const double First = Keys[0].Time;
	for (const auto& Key : Keys)
	{
		const double Frame = (Key.Time - First) * SampleRate;
		if (FMath::Abs(Frame - FMath::RoundToDouble(Frame)) > 1e-3) { return false; }
	}
	const int32 Frames = FMath::CeilToInt32((Keys.Last().Time - First) * SampleRate - 1e-3);
	if (Frames < 1 || static_cast<int64>(Keys.Num()) * (3 + 4 * Components) < static_cast<int64>(Components) * Frames) { return false; }
	// The last sample may lie past the last key and holds its value; playback clamps to the clip end.
	TArray<FUnityAnimationCurveKey> Dense;
	Dense.SetNum(Frames + 1);
	for (int32 Index = 0; Index <= Frames; ++Index)
	{
		Dense[Index].Time = static_cast<float>(First + Index / static_cast<double>(SampleRate));
		Dense[Index].Value = EvaluateUnityAnimationCurveKeys(Keys, Dense[Index].Time);
	}
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		const float Slope = static_cast<float>((static_cast<double>(Dense[Index + 1].Value) - Dense[Index].Value) / (static_cast<double>(Dense[Index + 1].Time) - Dense[Index].Time));
		Dense[Index].OutSlope = Dense[Index + 1].InSlope = Slope;
	}
	Dense[0].InSlope = Dense[0].OutSlope; Dense.Last().OutSlope = Dense.Last().InSlope;
	Curve.Keys = MoveTemp(Dense);
	return true;
}

static bool IsConstantUnwrapped(const FUnityAnimationMorphCurveData& Curve, float Start, float End)
{
	if (!Curve.bValid || Curve.Keys.IsEmpty()) { return false; }
	if (End <= Start || Curve.Keys.Num() == 1) { return true; }
	const float Value = EvaluateUnityAnimationCurve(Curve, Start);
	if (EvaluateUnityAnimationCurve(Curve, End) != Value) { return false; }
	const int32 FirstSegment = FMath::Max(1, FindKeyBoundary(Curve.Keys, Start, true));
	for (int32 Index = FirstSegment; Index < Curve.Keys.Num(); ++Index)
	{
		const auto& A = Curve.Keys[Index - 1];
		const auto& B = Curve.Keys[Index];
		if (A.Time >= End) { break; }
		if (IsStep(A, B))
		{
			if (A.Value != Value || (B.Time <= End && B.Value != Value)) { return false; }
		}
		else
		{
			// A nonconstant cubic cannot be constant on any nonempty subinterval.
			// This catches equal endpoints with an excursion between sample frames.
			const bool bFlatOut = A.OutSlope == 0.0f || ((A.WeightedMode & 2) && A.OutWeight == 0.0f);
			const bool bFlatIn = B.InSlope == 0.0f || ((B.WeightedMode & 1) && B.InWeight == 0.0f);
			if (A.Value != Value || B.Value != Value || !bFlatOut || !bFlatIn) { return false; }
		}
	}
	return true;
}

bool IsUnityAnimationCurveConstant(const FUnityAnimationMorphCurveData& Curve, float Start, float End)
{
	if (!Curve.bValid || Curve.Keys.IsEmpty()) { return false; }
	if (End <= Start || Curve.Keys.Num() == 1) { return true; }
	const double First = Curve.Keys[0].Time, Last = Curve.Keys.Last().Time, Duration = Last - First;
	const float Value = EvaluateUnityAnimationCurve(Curve, Start);
	if (EvaluateUnityAnimationCurve(Curve, End) != Value) { return false; }
	auto WrappedConstant = [&](double A, double B, int32 Mode)
	{
		if (B <= A || Mode == 2) { return true; }
		if (B - A >= (Mode == 0 ? 2 : 1) * Duration) { return IsConstantUnwrapped(Curve, First, Last); }
		while (A < B)
		{
			const double Boundary = First + (FMath::FloorToDouble((A - First) / Duration) + 1) * Duration;
			const double Stop = FMath::Min(B, Boundary);
			if (Stop <= A) { return false; }
			const double Mid = (A + Stop) * .5, Half = (Stop - A) * .5;
			const double Mapped = WrapUnityAnimationCurveTime(Mid, First, Last, Mode);
			// Each interval between turn/wrap boundaries maps to the same key range
			// in either direction. Testing its cubic coefficients detects any excursion.
			if (!IsConstantUnwrapped(Curve, FMath::Max(First, Mapped - Half), FMath::Min(Last, Mapped + Half)) ||
				EvaluateUnityAnimationCurve(Curve, Mapped) != Value) { return false; }
			A = Stop;
		}
		return true;
	};
	if (Start < First && !WrappedConstant(Start, FMath::Min<double>(End, First), Curve.PreInfinity)) { return false; }
	if (End > Last && !WrappedConstant(FMath::Max<double>(Start, Last), End, Curve.PostInfinity)) { return false; }
	return IsConstantUnwrapped(Curve, FMath::Clamp<double>(Start, First, Last), FMath::Clamp<double>(End, First, Last));
}

const FUnityObjectRefLite* EvaluateUnityAnimationObjectCurve(const FUnityAnimationObjectCurveData& Curve, float Time)
{
	if (!Curve.bValid || Curve.Keys.IsEmpty()) { return nullptr; }
	const int32 Index = FMath::Max(0, FindKeyBoundary(Curve.Keys, Time, true) - 1);
	return &Curve.Keys[Index].Value;
}

bool IsUnityAnimationObjectCurveConstant(const FUnityAnimationObjectCurveData& Curve, float Start, float End)
{
	const auto* Value = EvaluateUnityAnimationObjectCurve(Curve, Start);
	if (!Value) { return false; }
	for (int32 Index = FindKeyBoundary(Curve.Keys, Start, true); Index < Curve.Keys.Num(); ++Index)
	{
		const auto& Key = Curve.Keys[Index];
		if (Key.Time > End) { break; }
		if (!SameReference(*Value, Key.Value)) { return false; }
	}
	return true;
}

FString MakeUnityAnimationBindingKey(const FUnityAnimationMorphCurveData& Curve)
{
	// Length-prefixed strings keep authored separators from aliasing other paths.
	return FString::Printf(TEXT("%d:%s%d:%s:%d:%s:%lld"), Curve.Path.Len(), *Curve.Path,
		Curve.Attribute.Len(), *Curve.Attribute, Curve.ClassId, *Curve.Script.Guid.ToLower(), Curve.Script.FileId);
}

FString DescribeUnityAnimationBinding(const FUnityAnimationMorphCurveData& Curve)
{
	return FString::Printf(TEXT("%s [%d] %s"), *Curve.Path, Curve.ClassId, *Curve.Attribute);
}
