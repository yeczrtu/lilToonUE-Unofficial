#include "UnitySecondaryMotionMapping.h"

#include "UnityAnimationCurves.h"

namespace
{
constexpr float StandardGravityCm = 981.f;

/** Builds a scalar from per-element values; a constant stays a plain value. */
FlilToonSecondaryMotionScalar MakeScalar(const FUnitySecondaryMotionChainShape& Shape, TFunctionRef<float(int32)> ValueAt)
{
	FlilToonSecondaryMotionScalar Result;
	TArray<float> Values;
	for (int32 Index = 0; Index < Shape.Bones.Num(); ++Index) { Values.Add(ValueAt(Index)); }
	if (Values.IsEmpty()) { return Result; }
	// The root is the animated anchor; only simulated elements decide whether the value varies.
	const int32 First = Values.Num() > 1 ? 1 : 0;
	Result.Value = Values[First];
	bool bConstant = true;
	for (int32 Index = First; Index < Values.Num(); ++Index) { bConstant &= FMath::IsNearlyEqual(Values[Index], Result.Value, 1.e-5f); }
	if (!bConstant)
	{
		for (int32 Index = 0; Index < Values.Num(); ++Index) { Result.PerBone.Add(Shape.Bones[Index].Bone, Values[Index]); }
	}
	return Result;
}

float CurveMultiplier(const FUnitySerializedFieldMap& Fields, const FString& Path, float Position)
{
	FlilToonUnityCurve Curve;
	if (!Fields.GetCurve(Path, Curve) || Curve.Keys.IsEmpty()) { return 1.f; }
	return EvaluateUnityAnimationCurveKeys(Curve.Keys, Position, Curve.PreInfinity, Curve.PostInfinity, 1.f);
}

float Lerp(float A, float B, float Alpha) { return A + (B - A) * Alpha; }

/** Equilibrium sag of a bone under gravity, expressed as a multiple of standard gravity. */
float GravityScaleForSag(float FrequencyHz, float SegmentLengthCm, float SagRadians)
{
	const float Omega = 2.f * PI * FrequencyHz;
	return Omega * Omega * SegmentLengthCm * FMath::Tan(FMath::Clamp(SagRadians, 0.f, FMath::DegreesToRadians(85.f))) / StandardGravityCm;
}

void AddIf(TArray<FString>& Out, bool bCondition, const TCHAR* Message)
{
	if (bCondition) { Out.AddUnique(Message); }
}

void MapPhysBone(const FUnitySerializedFieldMap& F, const FUnitySecondaryMotionChainShape& Shape, FlilToonSecondaryMotionParameters& Out, TArray<FString>& Unsupported)
{
	// VRChat evaluates the per-bone curves along the chain from the root (0) to the farthest bone (1).
	auto Sample = [&F, &Shape](const TCHAR* Name, int32 Index)
	{
		return F.GetFloat(Name) * CurveMultiplier(F, FString(Name) + TEXT("Curve"), Shape.Bones[Index].NormalizedDepth);
	};
	const bool bAdvanced = F.GetInt(TEXT("integrationType")) == 1;
	auto Frequency = [&](int32 I)
	{
		const float Stiffness = bAdvanced ? FMath::Clamp(Sample(TEXT("stiffness"), I), 0.f, 1.f) : 0.f;
		return Lerp(0.4f, 6.f, FMath::Clamp(Sample(TEXT("pull"), I), 0.f, 1.f)) * (1.f + 2.f * Stiffness);
	};
	Out.RestoreFrequencyHz = MakeScalar(Shape, Frequency);
	Out.RestoreDampingRatio = MakeScalar(Shape, [&](int32 I) { return Lerp(1.f, 0.1f, FMath::Clamp(Sample(TEXT("spring"), I), 0.f, 1.f)); });
	Out.AirDampingHz = FlilToonSecondaryMotionScalar(0.5f);
	Out.GravityScale = MakeScalar(Shape, [&](int32 I)
	{
		const float Pull = FMath::Max(FMath::Clamp(Sample(TEXT("pull"), I), 0.f, 1.f), 0.05f);
		const float Gravity = FMath::Clamp(Sample(TEXT("gravity"), I), 0.f, 1.f);
		const float Falloff = FMath::Clamp(Sample(TEXT("gravityFalloff"), I), 0.f, 1.f);
		return GravityScaleForSag(Frequency(I), Shape.SegmentLengthCm[I], FMath::Atan2(Gravity, Pull) * (1.f - Falloff));
	});
	Out.InertiaAmount = MakeScalar(Shape, [&](int32 I) { return 1.f - FMath::Clamp(Sample(TEXT("immobile"), I), 0.f, 1.f); });
	Out.CollisionRadiusCm = MakeScalar(Shape, [&](int32 I) { return FMath::Max(Sample(TEXT("radius"), I), 0.f) * 100.f * Shape.SourceScale; });
	const int32 LimitType = static_cast<int32>(F.GetInt(TEXT("limitType")));
	Out.AngleLimitType = LimitType == 1 ? ElilToonSecondaryMotionAngleLimitType::Cone
		: LimitType == 2 ? ElilToonSecondaryMotionAngleLimitType::Hinge
		: LimitType == 3 ? ElilToonSecondaryMotionAngleLimitType::Polar
		: ElilToonSecondaryMotionAngleLimitType::None;
	if (LimitType != 0)
	{
		Out.AngleLimitDeg = MakeScalar(Shape, [&](int32 I) { return FMath::Clamp(Sample(TEXT("maxAngleX"), I), 0.f, 180.f); });
		Out.AngleLimitDeg2 = MakeScalar(Shape, [&](int32 I) { return FMath::Clamp(Sample(TEXT("maxAngleZ"), I), 0.f, 180.f); });
		const FVector Rotation = F.GetVector(TEXT("limitRotation"));
		Out.AngleLimitFrame = FRotator(Rotation.Y, Rotation.Z, Rotation.X);
		Out.AngleLimitStiffnessHz = FlilToonSecondaryMotionScalar(30.f);
	}
	Out.MaxStretchRatio = MakeScalar(Shape, [&](int32 I) { return FMath::Max(Sample(TEXT("maxStretch"), I), 0.f); });

	AddIf(Unsupported, F.GetBool(TEXT("allowGrabbing")) || F.GetBool(TEXT("allowPosing")), TEXT("Grabbing and posing are not converted."));
	AddIf(Unsupported, F.GetFloat(TEXT("maxStretch")) > 0.f || F.GetFloat(TEXT("maxSquish")) > 0.f, TEXT("Stretch and squish are not converted."));
	AddIf(Unsupported, F.GetInt(TEXT("multiChildType")) != 0, TEXT("multiChildType First/Average is approximated by simulating every branch."));
	AddIf(Unsupported, F.GetInt(TEXT("immobileType")) == 1, TEXT("immobileType World is approximated by the inertia amount."));
	AddIf(Unsupported, LimitType == 2 || LimitType == 3, TEXT("Hinge and Polar limits are approximated by a cone."));
	AddIf(Unsupported, F.FindValue(TEXT("parameter")) && !F.FindValue(TEXT("parameter"))->IsEmpty(), TEXT("Animator parameters are not converted."));
	AddIf(Unsupported, F.GetBool(TEXT("isAnimated")), TEXT("isAnimated is not converted."));
}

void MapDynamicBone(const FUnitySerializedFieldMap& F, const FUnitySecondaryMotionChainShape& Shape, FlilToonSecondaryMotionParameters& Out, TArray<FString>& Unsupported)
{
	// Each *Distrib curve is sampled at the bone's normalized position along the chain.
	auto Sample = [&F, &Shape](const TCHAR* Name, int32 Index)
	{
		return F.GetFloat(Name) * CurveMultiplier(F, FString(Name) + TEXT("Distrib"), Shape.Bones[Index].NormalizedLength);
	};
	const float Rate = FMath::Max(F.GetFloat(TEXT("m_UpdateRate"), 60.f), 1.f);
	// Approximation: elasticity is taken as the fraction of the offset recovered per update,
	// which behaves like a spring of sqrt(elasticity) * update rate.
	auto Frequency = [&](int32 I) { return FMath::Sqrt(FMath::Clamp(Sample(TEXT("m_Elasticity"), I), 0.f, 1.f)) * Rate / (2.f * PI); };
	Out.RestoreFrequencyHz = MakeScalar(Shape, Frequency);
	Out.RestoreDampingRatio = FlilToonSecondaryMotionScalar(0.05f);
	Out.AirDampingHz = MakeScalar(Shape, [&](int32 I) { return -FMath::Loge(1.f - FMath::Clamp(Sample(TEXT("m_Damping"), I), 0.f, 0.99f)) * Rate; });
	Out.InertiaAmount = MakeScalar(Shape, [&](int32 I) { return 1.f - FMath::Clamp(Sample(TEXT("m_Inert"), I), 0.f, 1.f); });
	Out.Friction = MakeScalar(Shape, [&](int32 I) { return FMath::Clamp(Sample(TEXT("m_Friction"), I), 0.f, 1.f); });
	Out.CollisionRadiusCm = MakeScalar(Shape, [&](int32 I) { return FMath::Max(Sample(TEXT("m_Radius"), I), 0.f) * 100.f * Shape.SourceScale; });
	// Approximation: stiffness becomes a cone limit whose chord is (1 - stiffness) * 2 * bone length.
	bool bAnyLimit = false;
	Out.AngleLimitDeg = MakeScalar(Shape, [&](int32 I)
	{
		const float Stiffness = FMath::Clamp(Sample(TEXT("m_Stiffness"), I), 0.f, 1.f);
		const float Degrees = FMath::RadiansToDegrees(2.f * FMath::Asin(1.f - Stiffness));
		bAnyLimit |= I > 0 && Degrees < 179.f;
		return Degrees;
	});
	if (bAnyLimit)
	{
		Out.AngleLimitType = ElilToonSecondaryMotionAngleLimitType::Cone;
		Out.AngleLimitStiffnessHz = FlilToonSecondaryMotionScalar(60.f);
	}
	// Approximation: gravity and force are taken as world-space displacements per update,
	// scaled by the object scale.
	const FVector Force = F.GetVector(TEXT("m_Gravity")) + F.GetVector(TEXT("m_Force"));
	if (!Force.IsNearlyZero())
	{
		Out.GravityScale = FlilToonSecondaryMotionScalar(Force.Size() * 100.f * Rate * Rate * Shape.SourceScale / StandardGravityCm);
		Out.GravityDirection = ConvertUnitySecondaryMotionDirection(Force.GetSafeNormal());
	}

	AddIf(Unsupported, F.GetInt(TEXT("m_FreezeAxis")) != 0, TEXT("m_FreezeAxis is not converted."));
	AddIf(Unsupported, !FMath::IsNearlyEqual(F.GetFloat(TEXT("m_BlendWeight"), 1.f), 1.f), TEXT("m_BlendWeight is not converted."));
	AddIf(Unsupported, F.GetBool(TEXT("m_DistantDisable")), TEXT("m_DistantDisable is not converted."));
	AddIf(Unsupported, F.GetFloat(TEXT("m_Friction")) > 0.f, TEXT("Friction is kept but not simulated by ControlRigDynamics."));
}
}

FVector ConvertUnitySecondaryMotionDirection(const FVector& UnityDirection)
{
	return FVector(UnityDirection.Z, UnityDirection.X, UnityDirection.Y);
}

void MapUnitySecondaryMotionParameters(const FUnitySecondaryMotionComponentData& Component,
	const FUnitySecondaryMotionChainShape& Shape, FlilToonSecondaryMotionParameters& OutParameters,
	TArray<FString>& OutUnsupported)
{
	OutParameters = FlilToonSecondaryMotionParameters();
	switch (Component.Type)
	{
	case EUnitySecondaryMotionComponent::PhysBone: MapPhysBone(Component.Fields, Shape, OutParameters, OutUnsupported); break;
	case EUnitySecondaryMotionComponent::DynamicBone: MapDynamicBone(Component.Fields, Shape, OutParameters, OutUnsupported); break;
	default: break;
	}
	if (OutParameters.GravityDirection.IsNearlyZero()) { OutParameters.GravityDirection = FVector(0.0, 0.0, -1.0); }
}
