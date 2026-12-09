#include "lilToonColor.h"

namespace
{
// Unity's GammaToLinearSpace, which a Linear project applies to every Color
// property without [HDR] when it uploads a material: the sRGB curve below one
// (negative values take the linear segment) and pow 2.2 above one.
// From Unity's built-in shaders (UnityCG.cginc GammaToLinearSpaceExact, MIT;
// ThirdParty/UnityBuiltinShaders/LICENSE).
float ConvertChannel(const float Value)
{
	if (Value <= 0.04045f)
	{
		return Value / 12.92f;
	}
	if (Value < 1.0f)
	{
		return FMath::Pow((Value + 0.055f) / 1.055f, 2.4f);
	}
	return FMath::Pow(Value, 2.2f);
}

// ConvertChannel's inverse, segment by segment: both joins (0.04045 and 1) are continuous.
float InvertChannel(const float Value)
{
	if (Value <= 0.04045f / 12.92f)
	{
		return Value * 12.92f;
	}
	if (Value < 1.0f)
	{
		return 1.055f * FMath::Pow(Value, 1.0f / 2.4f) - 0.055f;
	}
	return FMath::Pow(Value, 1.0f / 2.2f);
}
}

FLinearColor lilToon::Color::UnitySerializedToLinear(const FLinearColor& Color)
{
	return FLinearColor(ConvertChannel(Color.R), ConvertChannel(Color.G), ConvertChannel(Color.B), Color.A);
}

FLinearColor lilToon::Color::LinearToUnitySerialized(const FLinearColor& Color)
{
	return FLinearColor(InvertChannel(Color.R), InvertChannel(Color.G), InvertChannel(Color.B), Color.A);
}
