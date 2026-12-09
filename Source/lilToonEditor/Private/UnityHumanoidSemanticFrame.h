#pragma once

#include "CoreMinimal.h"
#include "Math/RotationMatrix.h"

/** Geometry-only authoring basis. No imported bone names or local bone axes. */
struct FUnityHumanoidSemanticFrame
{
	FTransform Frame;
	double Length;
};

inline FUnityHumanoidSemanticFrame UnityHumanoidSemanticFrame(
	const TMap<FString, FVector>& Positions, const FString& Role, const FVector& Up, const FVector& Forward)
{
	const FVector Origin = Positions.FindChecked(Role);
	const double Height = FVector::Distance(Positions.FindChecked(TEXT("Head")), Positions.FindChecked(TEXT("Hips"))) * 2.5;
	const FString Side = Role.StartsWith(TEXT("Left")) ? TEXT("Left") : Role.StartsWith(TEXT("Right")) ? TEXT("Right") : TEXT("");
	const FString Part = Role.RightChop(Side.Len());
	auto Point = [&](const FString& Name, const FVector& Fallback) { const FVector* P = Positions.Find(Name); return P ? *P : Fallback; };
	FVector Direction = Forward, Normal = Up;
	double Length = Height;
	if (!Side.IsEmpty())
	{
		const bool bLeg = Part.Contains(TEXT("Leg")) || Part == TEXT("Foot") || Part == TEXT("Toes");
		const FVector A = Positions.FindChecked(Side + (bLeg ? TEXT("UpperLeg") : TEXT("UpperArm")));
		const FVector B = Positions.FindChecked(Side + (bLeg ? TEXT("LowerLeg") : TEXT("LowerArm")));
		const FVector C = Positions.FindChecked(Side + (bLeg ? TEXT("Foot") : TEXT("Hand")));
		const FVector Line = (C - A).GetSafeNormal();
		FVector Fallback = FVector::CrossProduct(Line, bLeg ? Forward : -Forward).GetSafeNormal();
		if (Fallback.IsNearlyZero()) { Fallback = FVector::CrossProduct(Line, Up).GetSafeNormal(); }
		Normal = FVector::CrossProduct(B - A, C - B).GetSafeNormal();
		if (FVector::CrossProduct((B-A).GetSafeNormal(), (C-B).GetSafeNormal()).Length() < 0.01) { Normal = Fallback; }
		if ((Normal | Fallback) < 0) { Normal = -Normal; }
		if (Part == TEXT("UpperArm") || Part == TEXT("UpperLeg")) { Direction = B - A; }
		else if (Part == TEXT("LowerArm") || Part == TEXT("LowerLeg")) { Direction = C - B; }
		else if (Part == TEXT("Shoulder")) { Direction = A - Origin; Normal = Up; }
		else if (Part == TEXT("Hand")) { Direction = Point(Side + TEXT("MiddleProximal"), C + (C-B)*0.3) - C; }
		else if (Part == TEXT("Foot") || Part == TEXT("Toes")) { Direction = Point(Side + TEXT("Toes"), C + Forward*Height*0.08) - C; Normal = Up; }
		else if (Part.EndsWith(TEXT("Proximal")))
		{ Direction = Point(Role.LeftChop(8) + TEXT("Intermediate"), Point(Role.LeftChop(8) + TEXT("Distal"), Origin + (Origin-C)*0.3)) - Origin; }
		else if (Part.EndsWith(TEXT("Intermediate")))
		{ Direction = Point(Role.LeftChop(12) + TEXT("Distal"), Origin + (Origin-Point(Role.LeftChop(12) + TEXT("Proximal"), C))*0.65) - Origin; }
		else if (Part.EndsWith(TEXT("Distal")))
		{ Direction = (Origin - Point(Role.LeftChop(6) + TEXT("Intermediate"), Point(Role.LeftChop(6) + TEXT("Proximal"), C)))*0.65; }
		else { Direction = Forward*Height*0.04; Normal = Up; }
		if (Part == TEXT("Hand") || Part.Contains(TEXT("Thumb")) || Part.Contains(TEXT("Index")) || Part.Contains(TEXT("Middle")) || Part.Contains(TEXT("Ring")) || Part.Contains(TEXT("Little")))
		{
			const FVector Along = Point(Side + TEXT("MiddleProximal"), C + (C-B)*0.3) - C;
			const FVector Across = Point(Side + TEXT("IndexProximal"), C + FVector::CrossProduct(Up, Forward)) - Point(Side + TEXT("LittleProximal"), C - FVector::CrossProduct(Up, Forward));
			Normal = FVector::CrossProduct(Along, Across).GetSafeNormal();
			if (Normal.IsNearlyZero()) { Normal = Up; }
			if ((Normal | Up) < 0) { Normal = -Normal; }
		}
		Length = Direction.Length();
	}
	if (!Direction.Normalize()) { Direction = Forward; }
	if (FMath::Abs(Direction | Normal) > 0.999) { Normal = FMath::Abs(Direction | Up) < 0.95 ? Up : Forward; }
	return {FTransform(FRotationMatrix::MakeFromXZ(Direction, Normal).ToQuat(), Origin), FMath::Max(Length, UE_SMALL_NUMBER)};
}
