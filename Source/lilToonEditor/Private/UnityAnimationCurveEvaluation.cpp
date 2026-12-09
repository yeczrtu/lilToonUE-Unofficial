#include "UnityAnimationCurves.h"

namespace
{
// Unity builds combine .cpp files into one translation unit. Keep these helpers
// separate from the curve classification helpers in UnityAnimationCurves.cpp.
namespace UnityAnimationCurveEvaluationPrivate
{
double Bezier(double A, double B, double C, double D, double T)
{
	const double S = 1.0 - T;
	return S * S * S * A + 3.0 * S * S * T * B + 3.0 * S * T * T * C + T * T * T * D;
}

bool IsStep(const FlilToonUnityCurveKey& A, const FlilToonUnityCurveKey& B)
{
	return !FMath::IsFinite(A.OutSlope) || !FMath::IsFinite(B.InSlope);
}

double EvaluateSegment(const FlilToonUnityCurveKey& A, const FlilToonUnityCurveKey& B, double Time)
{
	if (Time >= B.Time) { return B.Value; }
	if (IsStep(A, B) || B.Time <= A.Time) { return A.Value; }
	const double Duration = B.Time - A.Time;
	const double X = FMath::Clamp((Time - A.Time) / Duration, 0.0, 1.0);
	const double Out = (A.WeightedMode & 2) ? A.OutWeight : 1.0 / 3.0;
	const double In = (B.WeightedMode & 1) ? B.InWeight : 1.0 / 3.0;
	double T = X;
	if ((A.WeightedMode & 2) || (B.WeightedMode & 1))
	{
		double Low = 0.0, High = 1.0;
		for (int32 Iteration = 0; Iteration < 40; ++Iteration)
		{
			T = (Low + High) * 0.5;
			if (Bezier(0.0, Out, 1.0 - In, 1.0, T) < X) { Low = T; }
			else { High = T; }
		}
	}
	return Bezier(A.Value, A.Value + A.OutSlope * Duration * Out,
		B.Value - B.InSlope * Duration * In, B.Value, T);
}

}
}

double WrapUnityAnimationCurveTime(double Time, double First, double Last, int32 Mode)
{
	const double Duration = Last - First;
	if (Duration <= 0 || Mode == 2) { return FMath::Clamp(Time, First, Last); }
	const double Period = Mode == 0 ? Duration * 2 : Duration;
	double Offset = FMath::Fmod(Time - First, Period);
	if (Offset < 0) { Offset += Period; }
	return First + (Mode == 0 && Offset > Duration ? Period - Offset : Offset);
}

float EvaluateUnityAnimationCurveKeys(TConstArrayView<FlilToonUnityCurveKey> Keys, float Time, int32 PreInfinity, int32 PostInfinity, float DefaultValue)
{
	if (Keys.IsEmpty() || !FMath::IsFinite(Time)) { return DefaultValue; }
	if (Time < Keys[0].Time || Time > Keys.Last().Time)
	{
		Time = static_cast<float>(WrapUnityAnimationCurveTime(Time, Keys[0].Time, Keys.Last().Time,
			Time < Keys[0].Time ? PreInfinity : PostInfinity));
	}
	if (Time <= Keys[0].Time) { return Keys[0].Value; }
	int32 First = 0, Last = Keys.Num();
	while (First < Last)
	{
		const int32 Mid = First + (Last - First) / 2;
		if (Time <= Keys[Mid].Time) { Last = Mid; } else { First = Mid + 1; }
	}
	if (First > 0 && First < Keys.Num()) { return static_cast<float>(UnityAnimationCurveEvaluationPrivate::EvaluateSegment(Keys[First - 1], Keys[First], Time)); }
	return Keys.Last().Value;
}
