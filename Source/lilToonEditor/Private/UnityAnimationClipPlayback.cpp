#include "UnityAnimationClipPlayback.h"

#include "UnityAnimationCurves.h"
#include <limits>

namespace
{
// Unity builds combine .cpp files into one translation unit.
namespace UnityAnimationClipPlaybackPrivate
{
using FCurveKey = FUnityAnimationCurveKey;

struct FPoint
{
	double X = 0, Y = 0;
	FPoint Lerp(const FPoint& Other, double T) const { return {X + (Other.X - X) * T, Y + (Other.Y - Y) * T}; }
};

bool IsStep(const FCurveKey& A, const FCurveKey& B) { return !FMath::IsFinite(A.OutSlope) || !FMath::IsFinite(B.InSlope); }
bool IsWeighted(const FCurveKey& A, const FCurveKey& B) { return (A.WeightedMode & 2) || (B.WeightedMode & 1); }

// Bezier handles of a Unity segment in (time, value); weights are horizontal fractions of the segment.
void Controls(const FCurveKey& A, const FCurveKey& B, FPoint (&P)[4])
{
	const double Duration = B.Time - A.Time;
	const double Out = (A.WeightedMode & 2) ? A.OutWeight : 1.0 / 3.0, In = (B.WeightedMode & 1) ? B.InWeight : 1.0 / 3.0;
	P[0] = {A.Time, A.Value};
	P[1] = {A.Time + Out * Duration, A.Value + A.OutSlope * Duration * Out};
	P[2] = {B.Time - In * Duration, B.Value - B.InSlope * Duration * In};
	P[3] = {B.Time, B.Value};
}

double BezierX(const FPoint (&P)[4], double T)
{
	const double S = 1 - T;
	return S * S * S * P[0].X + 3 * S * S * T * P[1].X + 3 * S * T * T * P[2].X + T * T * T * P[3].X;
}

double Slope(const FPoint& From, const FPoint& To) { return To.X - From.X > UE_DOUBLE_SMALL_NUMBER ? (To.Y - From.Y) / (To.X - From.X) : 0; }

// Splits the segment A-B at Time exactly (de Casteljau). A's out side and B's in side change.
FCurveKey Split(FCurveKey& A, FCurveKey& B, double Time)
{
	FCurveKey Mid; Mid.Time = static_cast<float>(Time);
	if (IsStep(A, B))
	{
		Mid.Value = A.Value;
		Mid.InSlope = Mid.OutSlope = std::numeric_limits<float>::infinity();
		return Mid;
	}
	FPoint P[4]; Controls(A, B, P);
	double T = (Time - A.Time) / (B.Time - A.Time);
	const bool bWeighted = IsWeighted(A, B);
	if (bWeighted)
	{
		double Low = 0, High = 1;
		for (int32 Iteration = 0; Iteration < 60; ++Iteration) { T = (Low + High) * 0.5; if (BezierX(P, T) < Time) { Low = T; } else { High = T; } }
	}
	const FPoint Q0 = P[0].Lerp(P[1], T), Q1 = P[1].Lerp(P[2], T), Q2 = P[2].Lerp(P[3], T);
	const FPoint R0 = Q0.Lerp(Q1, T), R1 = Q1.Lerp(Q2, T), S = R0.Lerp(R1, T);
	Mid.Value = static_cast<float>(S.Y);
	A.OutSlope = static_cast<float>(Slope(P[0], Q0)); Mid.InSlope = static_cast<float>(Slope(R0, S));
	Mid.OutSlope = static_cast<float>(Slope(S, R1)); B.InSlope = static_cast<float>(Slope(Q2, P[3]));
	if (bWeighted)
	{
		const double Left = S.X - P[0].X, Right = P[3].X - S.X;
		A.OutWeight = static_cast<float>((Q0.X - P[0].X) / Left); Mid.InWeight = static_cast<float>((S.X - R0.X) / Left);
		Mid.OutWeight = static_cast<float>((R1.X - S.X) / Right); B.InWeight = static_cast<float>((P[3].X - Q2.X) / Right);
		A.WeightedMode |= 2; Mid.WeightedMode = 3; B.WeightedMode |= 1;
	}
	return Mid;
}

void InsertKey(TArray<FCurveKey>& Keys, double Time)
{
	for (int32 Index = 0; Index + 1 < Keys.Num(); ++Index)
	{
		if (FMath::IsNearlyEqual(Keys[Index].Time, Time, 1e-7) || FMath::IsNearlyEqual(Keys[Index + 1].Time, Time, 1e-7)) { return; }
		if (Keys[Index].Time < Time && Time < Keys[Index + 1].Time) { Keys.Insert(Split(Keys[Index], Keys[Index + 1], Time), Index + 1); return; }
	}
}

FCurveKey Flat(double Time, float Value) { FCurveKey Key; Key.Time = static_cast<float>(Time); Key.Value = Value; return Key; }

// The keys that play [From, To], with keys at both ends. Clip playback holds the end keys outside the key range.
TArray<FCurveKey> Slice(TConstArrayView<FCurveKey> Source, double From, double To)
{
	TArray<FCurveKey> Keys(Source.GetData(), Source.Num());
	if (Keys.Num() == 1 || To <= Keys[0].Time) { return {Flat(From, Keys[0].Value), Flat(To, Keys[0].Value)}; }
	if (From >= Keys.Last().Time) { return {Flat(From, Keys.Last().Value), Flat(To, Keys.Last().Value)}; }
	InsertKey(Keys, From); InsertKey(Keys, To);
	if (From < Keys[0].Time - 1e-7) { Keys[0].InSlope = 0; Keys[0].WeightedMode &= ~1; Keys.Insert(Flat(From, Keys[0].Value), 0); }
	if (To > Keys.Last().Time + 1e-7) { Keys.Last().OutSlope = 0; Keys.Last().WeightedMode &= ~2; Keys.Add(Flat(To, Keys.Last().Value)); }
	Keys.RemoveAll([&](const FCurveKey& Key) { return Key.Time < From - 1e-7 || Key.Time > To + 1e-7; });
	return Keys;
}

FString SwapSide(const FString& Name)
{
	if (Name.StartsWith(TEXT("Left"))) { return TEXT("Right") + Name.Mid(4); }
	if (Name.StartsWith(TEXT("Right"))) { return TEXT("Left") + Name.Mid(5); }
	return Name;
}

// Measured on a full synthetic Avatar and three models: bitwise identical to Unity's mirrored pose.
FString MirroredHumanoidAttribute(const FString& Attribute, double& OutSign)
{
	OutSign = 1;
	auto Component = [&](const FString& Name)
	{
		// Reflection across the YZ plane: x of positions and y, z of rotations change sign.
		if (Name.EndsWith(TEXT("T.x")) || Name.EndsWith(TEXT("Q.y")) || Name.EndsWith(TEXT("Q.z"))) { OutSign = -1; }
	};
	for (const TCHAR* Prefix : {TEXT("RootT."), TEXT("RootQ."), TEXT("MotionT."), TEXT("MotionQ.")})
	{
		if (Attribute.StartsWith(Prefix)) { Component(Attribute); return Attribute; }
	}
	for (const TCHAR* Prefix : {TEXT("LeftHandT."), TEXT("LeftHandQ."), TEXT("RightHandT."), TEXT("RightHandQ."), TEXT("LeftFootT."), TEXT("LeftFootQ."), TEXT("RightFootT."), TEXT("RightFootQ.")})
	{
		if (Attribute.StartsWith(Prefix)) { Component(Attribute); return SwapSide(Attribute); }
	}
	if (Attribute.Contains(TEXT("TDOF.")))
	{
		if (Attribute.EndsWith(TEXT(".x"))) { OutSign = -1; }
		return SwapSide(Attribute);
	}
	for (const TCHAR* Prefix : {TEXT("Spine "), TEXT("Chest "), TEXT("UpperChest "), TEXT("Neck "), TEXT("Head "), TEXT("Jaw ")})
	{
		if (Attribute.StartsWith(Prefix)) { if (Attribute.Contains(TEXT("Left-Right"))) { OutSign = -1; } return Attribute; }
	}
	// Unity keeps each eye on its side and reverses In-Out.
	if (Attribute.StartsWith(TEXT("Left Eye ")) || Attribute.StartsWith(TEXT("Right Eye ")))
	{
		if (Attribute.EndsWith(TEXT("In-Out"))) { OutSign = -1; }
		return Attribute;
	}
	return SwapSide(Attribute);
}
}
}

FUnityClipPlayback::FUnityClipPlayback(const FUnityAnimationClipData& Clip)
	: Start(Clip.StartTime), Length(Clip.LengthSeconds), bLoop(Clip.bLoopTime && Clip.LengthSeconds > 0)
{
	if (!bLoop) { return; }
	Phase = FMath::IsFinite(Clip.CycleOffset) ? Clip.CycleOffset - FMath::FloorToDouble(Clip.CycleOffset) : 0;
	if (Phase > 1 - 1e-9) { Phase = 0; }
	bLoopPose = Clip.bLoopBlend;
}

double FUnityClipPlayback::ClipTime(double Time, int32* OutCycle, bool bEnd) const
{
	int32 Cycle = 0;
	double Result = Start;
	if (Length > 0 && !bLoop) { Result = Start + FMath::Clamp(Time, 0.0, Length); }
	else if (Length > 0)
	{
		double X = Time / Length + Phase;
		if (FMath::IsNearlyEqual(X, FMath::RoundToDouble(X), 1e-9)) { X = FMath::RoundToDouble(X); }
		double Floor = FMath::FloorToDouble(X);
		if (bEnd && X == Floor && X > 0) { Floor -= 1; }
		Cycle = static_cast<int32>(Floor); Result = Start + (X - Floor) * Length;
	}
	if (OutCycle) { *OutCycle = Cycle; }
	return Result;
}

double FUnityClipPlayback::PlaybackTime(double Time) const
{
	if (Length <= 0) { return 0; }
	if (!bLoop) { return FMath::Clamp(Time - Start, 0.0, Length); }
	double U = (Time - Start) / Length - Phase;
	U -= FMath::FloorToDouble(U);
	if (U > 1 - 1e-9) { U = 0; }
	return U * Length;
}

FQuat WeightUnityQuaternion(FQuat Delta, double Weight)
{
	if (Delta.W < 0) { Delta = Delta * -1.0; }
	return FQuat(Delta.X * Weight, Delta.Y * Weight, Delta.Z * Weight, Delta.W).GetNormalized();
}

float ApplyUnityLoopPose(const FUnityClipPlayback& Playback, const FUnityAnimationMorphCurveData& Curve, double ClipTime, float Value)
{
	if (!Playback.bLoopPose || Curve.Keys.IsEmpty()) { return Value; }
	const double Delta = EvaluateUnityAnimationCurve(Curve, static_cast<float>(Playback.Start)) - EvaluateUnityAnimationCurve(Curve, static_cast<float>(Playback.Start + Playback.Length));
	return static_cast<float>(Value + Delta * Playback.LoopPoseWeight(ClipTime));
}

FTransform ApplyUnityLoopPose(const FUnityClipPlayback& Playback, double ClipTime, const FTransform& Value, const FTransform& StartValue, const FTransform& StopValue)
{
	if (!Playback.bLoopPose) { return Value; }
	const double U = Playback.LoopPoseWeight(ClipTime);
	FTransform Result = Value;
	Result.SetTranslation(Value.GetTranslation() + (StartValue.GetTranslation() - StopValue.GetTranslation()) * U);
	Result.SetScale3D(Value.GetScale3D() + (StartValue.GetScale3D() - StopValue.GetScale3D()) * U);
	Result.SetRotation((Value.GetRotation() * WeightUnityQuaternion(StopValue.GetRotation().Inverse() * StartValue.GetRotation(), U)).GetNormalized());
	return Result;
}

FUnityAnimationMorphCurveData MakeUnityPlaybackCurve(const FUnityClipPlayback& Playback, const FUnityAnimationMorphCurveData& Curve)
{
	using namespace UnityAnimationClipPlaybackPrivate;
	if (Playback.IsIdentity() || Curve.Keys.IsEmpty() || Playback.Length <= 0) { return Curve; }
	const double Start = Playback.Start, Stop = Playback.Start + Playback.Length;
	FUnityAnimationMorphCurveData Result = Curve;
	Result.PreInfinity = Result.PostInfinity = 2;
	TArray<FCurveKey> Keys = Slice(Curve.Keys, Start, Stop);
	if (Playback.bLoopPose)
	{
		// Adding a linear function of time keeps both Hermite and weighted Bezier segments exact.
		const double Ramp = (EvaluateUnityAnimationCurve(Curve, static_cast<float>(Start)) - EvaluateUnityAnimationCurve(Curve, static_cast<float>(Stop))) / Playback.Length;
		for (FCurveKey& Key : Keys)
		{
			Key.Value = static_cast<float>(Key.Value + Ramp * (Key.Time - Start));
			if (FMath::IsFinite(Key.InSlope)) { Key.InSlope = static_cast<float>(Key.InSlope + Ramp); }
			if (FMath::IsFinite(Key.OutSlope)) { Key.OutSlope = static_cast<float>(Key.OutSlope + Ramp); }
		}
	}
	if (Playback.Phase > 0)
	{
		const double Cut = Start + Playback.Phase * Playback.Length, Join = Start + (Stop - Cut);
		InsertKey(Keys, Cut);
		TArray<FCurveKey> Played, Wrapped;
		for (const FCurveKey& Key : Keys)
		{
			if (Key.Time >= Cut - 1e-7) { FCurveKey Shifted = Key; Shifted.Time = static_cast<float>(Key.Time - (Cut - Start)); Played.Add(Shifted); }
			if (Key.Time <= Cut + 1e-7) { FCurveKey Shifted = Key; Shifted.Time = static_cast<float>(Key.Time + (Stop - Cut)); Wrapped.Add(Shifted); }
		}
		FCurveKey& End = Played.Last();
		const FCurveKey& Begin = Wrapped[0];
		if (FMath::Abs(End.Value - Begin.Value) <= 1e-6f * FMath::Max(1.0f, FMath::Abs(End.Value)))
		{
			End.OutSlope = Begin.OutSlope; End.OutWeight = Begin.OutWeight; End.WeightedMode = (End.WeightedMode & 1) | (Begin.WeightedMode & 2);
			Wrapped.RemoveAt(0);
		}
		else
		{
			// A cycle that is not seamless jumps from stop to start at the wrap, as Unity does.
			End.Time = static_cast<float>(Join - FMath::Min(1e-5, 0.01 * (Join - Played[FMath::Max(0, Played.Num() - 2)].Time)));
		}
		Played.Append(Wrapped);
		Keys = MoveTemp(Played);
	}
	Result.Keys = MoveTemp(Keys);
	return Result;
}

TArray<FUnityAnimationObjectKey> MakeUnityPlaybackObjectKeys(const FUnityClipPlayback& Playback, TConstArrayView<FUnityAnimationObjectKey> Keys)
{
	TArray<FUnityAnimationObjectKey> Result(Keys.GetData(), Keys.Num());
	if (Playback.Phase <= 0 || Keys.IsEmpty() || Playback.Length <= 0) { return Result; }
	const double Start = Playback.Start, Stop = Playback.Start + Playback.Length;
	const double Cut = Start + Playback.Phase * Playback.Length, Join = Start + (Stop - Cut);
	auto ValueAt = [&](double Time)
	{
		const FUnityAnimationObjectKey* Found = &Keys[0];
		for (const auto& Key : Keys) { if (Key.Time <= Time + 1e-7) { Found = &Key; } }
		return Found->Value;
	};
	Result.Reset();
	Result.Add({static_cast<float>(Start), ValueAt(Cut)});
	for (const auto& Key : Keys) { if (Key.Time > Cut + 1e-7 && Key.Time < Stop - 1e-7) { Result.Add({static_cast<float>(Key.Time - (Cut - Start)), Key.Value}); } }
	// At the wrap the cycle restarts with the value it has at its start.
	Result.Add({static_cast<float>(Join), ValueAt(Start)});
	for (const auto& Key : Keys) { if (Key.Time > Start + 1e-7 && Key.Time < Cut - 1e-7) { Result.Add({static_cast<float>(Key.Time + (Stop - Cut)), Key.Value}); } }
	return Result;
}

TMap<FString, FUnityAnimationMorphCurveData> MirrorUnityHumanoidCurves(const TMap<FString, FUnityAnimationMorphCurveData>& Curves)
{
	using namespace UnityAnimationClipPlaybackPrivate;
	TMap<FString, FUnityAnimationMorphCurveData> Result;
	for (const auto& Pair : Curves)
	{
		double Sign = 1;
		const FString Attribute = MirroredHumanoidAttribute(Pair.Key, Sign);
		FUnityAnimationMorphCurveData Curve = Pair.Value;
		Curve.Attribute = Attribute;
		if (Sign < 0) { for (auto& Key : Curve.Keys) { Key.Value = -Key.Value; Key.InSlope = -Key.InSlope; Key.OutSlope = -Key.OutSlope; } }
		Result.Add(Attribute, MoveTemp(Curve));
	}
	return Result;
}
