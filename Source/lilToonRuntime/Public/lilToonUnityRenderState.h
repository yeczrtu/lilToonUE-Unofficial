#pragma once

#include "lilToonTypes.h"

namespace lilToon::UnityRenderState
{
// Unity ColorWriteMask is A=1, B=2, G=4, R=8; UE is R=1, G=2, B=4, A=8.
// Reversing the four bits is also the inverse conversion for Unity aliases.
inline int32 ReverseColorMaskBits(int32 Mask)
{
	return ((Mask & 8) >> 3) | ((Mask & 4) >> 1) |
		((Mask & 2) << 1) | ((Mask & 1) << 3);
}

inline int32 ConvertColorMask(float UnityValue)
{
	return ReverseColorMaskBits(FMath::Clamp(FMath::RoundToInt(UnityValue), 0, 15));
}

// lilToon picks UV1..UV<MaxMode> by equality (MaxMode 4 is the property's MatCap or rim
// UV); any other value samples UV0.
inline ElilToonUVMode ConvertUVMode(float Value, int32 MaxMode)
{
	const int32 Mode = FMath::RoundToInt(Value);
	return Mode >= 1 && Mode <= MaxMode ? static_cast<ElilToonUVMode>(Mode) : ElilToonUVMode::UV0;
}

// lilToon's _DistanceFade family stores the start and end distances in metres; UE keeps them in cm.
inline FLinearColor ConvertDistanceFadeToCm(const FLinearColor& ValueM)
{
	return FLinearColor(ValueM.R * 100.0f, ValueM.G * 100.0f, ValueM.B, ValueM.A);
}

// Unity CompareFunction values are not the serialized ElilToonZTest values.
// Keep Unity's near/far semantics here; the renderer handles reversed Z.
inline bool TryConvertZTest(float Value, ElilToonZTest& OutZTest)
{
	if (!FMath::IsFinite(Value) || Value < 0.0f || Value > 8.0f ||
		Value != FMath::TruncToFloat(Value))
	{
		return false;
	}

	switch (static_cast<int32>(Value))
	{
	case 0: // Disabled: no depth rejection, like Always.
	case 8: OutZTest = ElilToonZTest::Always; break;
	case 1: OutZTest = ElilToonZTest::Never; break;
	case 2: OutZTest = ElilToonZTest::Less; break;
	case 3: OutZTest = ElilToonZTest::Equal; break;
	case 4: OutZTest = ElilToonZTest::LessEqual; break;
	case 5: OutZTest = ElilToonZTest::Greater; break;
	case 6: OutZTest = ElilToonZTest::NotEqual; break;
	case 7: OutZTest = ElilToonZTest::GreaterEqual; break;
	default: return false;
	}
	return true;
}

// lilToon's Built-in ForwardAdd pass blend: Blend [Src] [Dst], BlendOp [Op],
// with Unity BlendMode / BlendOp values. UE folds the lights into one pass, so
// only One One Add and Max (whose factors the hardware ignores) are kept. Any
// other state returns false with Add for an Add op, otherwise lilToon's Max.
inline bool TryConvertForwardAddBlend(
	float SrcBlend, float DstBlend, float BlendOp, ElilToonAdditionalLightBlendMode& OutMode)
{
	if (BlendOp == 4.0f)
	{
		OutMode = ElilToonAdditionalLightBlendMode::Lighten;
		return true;
	}
	if (BlendOp == 0.0f)
	{
		OutMode = ElilToonAdditionalLightBlendMode::Add;
		return SrcBlend == 1.0f && DstBlend == 1.0f;
	}
	OutMode = ElilToonAdditionalLightBlendMode::Lighten;
	return false;
}
}
