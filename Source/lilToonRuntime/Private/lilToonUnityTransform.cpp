#include "lilToonUnityTransform.h"

namespace UE::lilToon::Unity
{
namespace
{
constexpr int32 Orders[6][3] = {{0,1,2}, {0,2,1}, {1,2,0}, {1,0,2}, {2,0,1}, {2,1,0}};
}

FVector EulerAnglesFromQuaternion(const FQuat& Rotation, int32 Order)
{
	Order = Order >= 0 && Order < 6 ? Order : 4;
	const int32 I = Orders[Order][0], J = Orders[Order][1], K = Orders[Order][2];
	const FQuat Q = Rotation.GetNormalized();
	const FVector Columns[] = {Q.RotateVector(FVector(1,0,0)), Q.RotateVector(FVector(0,1,0)), Q.RotateVector(FVector(0,0,1))};
	const double Cy = FMath::Sqrt(FMath::Square(Columns[I][I]) + FMath::Square(Columns[I][J]));
	FVector Euler;
	Euler[I] = Cy > 1e-8 ? FMath::Atan2(Columns[J][K], Columns[K][K]) : FMath::Atan2(-Columns[K][J], Columns[J][J]);
	Euler[J] = FMath::Atan2(-Columns[I][K], Cy);
	Euler[K] = Cy > 1e-8 ? FMath::Atan2(Columns[I][J], Columns[I][I]) : 0;
	return Euler * ((Order == 1 || Order == 3 || Order == 5 ? -1.0 : 1.0) * (180.0 / UE_PI));
}

FQuat QuaternionFromEulerAngles(const FVector& Angles, int32 Order)
{
	Order = Order >= 0 && Order < 6 ? Order : 4;
	const FQuat Rotations[] = {FQuat(FVector(1,0,0), FMath::DegreesToRadians(Angles.X)),
		FQuat(FVector(0,1,0), FMath::DegreesToRadians(Angles.Y)), FQuat(FVector(0,0,1), FMath::DegreesToRadians(Angles.Z))};
	FQuat Q = FQuat::Identity;
	for (int32 Index = 0; Index < 3; ++Index) { Q = Rotations[Orders[Order][Index]] * Q; }
	return Q.GetNormalized();
}

bool HasUniqueEulerDecomposition(const FQuat& Rotation, int32 Order)
{
	if (Order < 0 || Order > 5) { return false; }
	FVector Axis = FVector::ZeroVector; Axis[Orders[Order][0]] = 1;
	const FVector Column = Rotation.GetNormalized().RotateVector(Axis);
	return FMath::Square(Column[Orders[Order][0]]) + FMath::Square(Column[Orders[Order][1]]) > 1e-8;
}
}
