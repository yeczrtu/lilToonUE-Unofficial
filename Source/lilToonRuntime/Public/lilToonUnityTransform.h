#pragma once

#include "CoreMinimal.h"

namespace UE::lilToon::Unity
{
/** Unity RotationOrder: XYZ, XZY, YZX, YXZ, ZXY, ZYX. Angles are in degrees. */
LILTOONRUNTIME_API FVector EulerAnglesFromQuaternion(const FQuat& Rotation, int32 Order);
LILTOONRUNTIME_API FQuat QuaternionFromEulerAngles(const FVector& Angles, int32 Order);
/** Partial Euler writes cannot recover missing axes at gimbal lock without an authored Euler hint. */
LILTOONRUNTIME_API bool HasUniqueEulerDecomposition(const FQuat& Rotation, int32 Order);
}
