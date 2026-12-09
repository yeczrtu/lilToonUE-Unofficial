#include "lilToonSecondaryMotionConversionCommon.h"

#include "Curves/CurveFloat.h"
#include "lilToonSecondaryMotion.h"
#include "ReferenceSkeleton.h"

const TCHAR* GetSecondaryMotionConverterName(ElilToonSecondaryMotionConverter Converter)
{
	return Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics ? TEXT("KawaiiPhysics") : TEXT("ControlRigDynamics");
}

namespace lilToon::SecondaryMotion
{
TArray<float> EvaluateAll(const FlilToonSecondaryMotionScalar& Scalar, TConstArrayView<const FlilToonSecondaryMotionChainBone*> Bones)
{
	TArray<float> Values;
	Values.Reserve(Bones.Num());
	for (const FlilToonSecondaryMotionChainBone* Bone : Bones)
	{
		Values.Add(Scalar.Evaluate(Bone->Bone, Bone->NormalizedDepth, Bone->NormalizedLength));
	}
	return Values;
}

float SplitIntoMultiplier(const TArray<float>& Values, TConstArrayView<float> Positions, FRuntimeFloatCurve& OutCurve, int32& OutConflicts)
{
	float Base = 0.f;
	for (const float Value : Values) { if (FMath::Abs(Value) > FMath::Abs(Base)) { Base = Value; } }
	if (FMath::IsNearlyZero(Base)) { return 0.f; }
	TMap<int32, TArray<float>> ByPosition;
	for (int32 Index = 0; Index < Values.Num(); ++Index)
	{
		ByPosition.FindOrAdd(FMath::RoundToInt(Positions[Index] * 100000.f)).Add(Values[Index] / Base);
	}
	bool bFlat = true;
	TArray<TPair<float, float>> Keys;
	for (const TPair<int32, TArray<float>>& Pair : ByPosition)
	{
		float Min = TNumericLimits<float>::Max(), Max = TNumericLimits<float>::Lowest(), Sum = 0.f;
		for (const float Value : Pair.Value) { Min = FMath::Min(Min, Value); Max = FMath::Max(Max, Value); Sum += Value; }
		OutConflicts += Max - Min > 1.e-3f ? 1 : 0;
		const float Mean = Sum / Pair.Value.Num();
		bFlat &= FMath::IsNearlyEqual(Mean, 1.f, 1.e-4f);
		Keys.Emplace(Pair.Key / 100000.f, Mean);
	}
	if (bFlat) { return Base; }
	Keys.Sort([](const TPair<float, float>& A, const TPair<float, float>& B) { return A.Key < B.Key; });
	FRichCurve* Curve = OutCurve.GetRichCurve();
	Curve->Reset();
	for (const TPair<float, float>& Key : Keys)
	{
		const FKeyHandle Handle = Curve->AddKey(Key.Key, Key.Value);
		Curve->SetKeyInterpMode(Handle, RCIM_Linear);
	}
	return Base;
}

TArray<int32> ComputeChainLevels(const UlilToonSecondaryMotionAsset& Source, const FReferenceSkeleton& RefSkeleton, const TArray<bool>& Included)
{
	TArray<int32> Levels;
	Levels.Init(INDEX_NONE, Source.Chains.Num());
	TMap<FName, TArray<int32>> ChainsOwningBone;
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex)
	{
		if (!Included[ChainIndex]) { continue; }
		for (const FlilToonSecondaryMotionChainBone& Bone : Source.Chains[ChainIndex].Bones) { if (!Bone.bVirtualTip) { ChainsOwningBone.FindOrAdd(Bone.Bone).AddUnique(ChainIndex); } }
	}
	TFunction<int32(int32)> LevelOf = [&](int32 ChainIndex) -> int32
	{
		if (Levels[ChainIndex] != INDEX_NONE) { return Levels[ChainIndex]; }
		int32 Level = 0;
		for (int32 Bone = RefSkeleton.GetParentIndex(RefSkeleton.FindBoneIndex(Source.Chains[ChainIndex].RootBone)); Bone != INDEX_NONE; Bone = RefSkeleton.GetParentIndex(Bone))
		{
			if (const TArray<int32>* Owners = ChainsOwningBone.Find(RefSkeleton.GetBoneName(Bone)))
			{
				for (const int32 Owner : *Owners) { if (Owner != ChainIndex) { Level = FMath::Max(Level, LevelOf(Owner) + 1); } }
			}
		}
		return Levels[ChainIndex] = Level;
	};
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex) { if (Included[ChainIndex]) { LevelOf(ChainIndex); } }
	return Levels;
}

TArray<FCapsuleSegment> SplitCapsule(const FlilToonSecondaryMotionCollider& Collider)
{
	TArray<FCapsuleSegment> Segments;
	if (Collider.Radius2Cm > 0.f && !FMath::IsNearlyEqual(Collider.Radius2Cm, Collider.RadiusCm, 0.01f) && Collider.LengthCm > UE_KINDA_SMALL_NUMBER)
	{
		const float Segment = Collider.LengthCm / TaperedCapsuleSegments;
		for (int32 Index = 0; Index < TaperedCapsuleSegments; ++Index)
		{
			const float Radius = FMath::Max(FMath::Lerp(Collider.RadiusCm, Collider.Radius2Cm, static_cast<float>(Index) / TaperedCapsuleSegments),
				FMath::Lerp(Collider.RadiusCm, Collider.Radius2Cm, static_cast<float>(Index + 1) / TaperedCapsuleSegments));
			Segments.Add({FVector(0.0, 0.0, -0.5 * Collider.LengthCm + (Index + 0.5) * Segment), Radius, Segment});
		}
	}
	else
	{
		Segments.Add({FVector::ZeroVector, Collider.RadiusCm, Collider.LengthCm});
	}
	return Segments;
}
}
