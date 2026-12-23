#pragma once

#include "CoreMinimal.h"

namespace lilToon::Color
{
/**
 * Converts a serialized Unity Color the way a Linear Unity project uploads a Color property without [HDR]:
 * the sRGB curve below one (negative values take the linear segment) and pow 2.2 above one. Alpha is kept.
 * From Unity's built-in shaders (UnityCG.cginc GammaToLinearSpaceExact, MIT;
 * ThirdParty/UnityBuiltinShaders/LICENSE).
 */
inline FLinearColor UnitySerializedToLinear(const FLinearColor& Color)
{
	const auto Convert = [](const float Value)
	{
		return Value <= 0.04045f ? Value / 12.92f
			: Value < 1.0f ? FMath::Pow((Value + 0.055f) / 1.055f, 2.4f)
			: FMath::Pow(Value, 2.2f);
	};
	return FLinearColor(Convert(Color.R), Convert(Color.G), Convert(Color.B), Color.A);
}
}
