#pragma once

#include "Math/Color.h"

namespace lilToon::Color
{
/**
 * Converts a serialized Unity Color the way a Linear Unity project uploads a Color
 * property without [HDR]: sRGB to linear below one, pow 2.2 above one. Alpha is kept.
 */
LILTOONRUNTIME_API FLinearColor UnitySerializedToLinear(const FLinearColor& Color);

/** The inverse of UnitySerializedToLinear: the serialized value that uploads as Color. Alpha is kept. */
LILTOONRUNTIME_API FLinearColor LinearToUnitySerialized(const FLinearColor& Color);
}
