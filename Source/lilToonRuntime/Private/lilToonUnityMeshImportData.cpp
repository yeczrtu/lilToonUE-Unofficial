#include "lilToonUnityMeshImportData.h"

#include "Interfaces/Interface_AssetUserData.h"
#include "Templates/SubclassOf.h"

FVector4f lilToon::UnityMesh::GetUnityObjectAxes(const UObject* MeshAsset)
{
	const IInterface_AssetUserData* UserDataOwner = Cast<const IInterface_AssetUserData>(MeshAsset);
	const UlilToonUnityMeshImportData* ImportData = UserDataOwner
		? const_cast<IInterface_AssetUserData*>(UserDataOwner)->GetAssetUserData<UlilToonUnityMeshImportData>()
		: nullptr;
	if (!ImportData)
	{
		return GetDefaultUnityObjectAxes();
	}
	const auto IsAxis = [](const int32 Axis) { return Axis != 0 && FMath::Abs(Axis) <= 3; };
	const int32 X = ImportData->UnrealAxisOfUnityX;
	const int32 Y = ImportData->UnrealAxisOfUnityY;
	const int32 Z = ImportData->UnrealAxisOfUnityZ;
	const bool bPermutation = IsAxis(X) && IsAxis(Y) && IsAxis(Z) &&
		FMath::Abs(X) != FMath::Abs(Y) && FMath::Abs(Y) != FMath::Abs(Z) && FMath::Abs(X) != FMath::Abs(Z);
	return bPermutation
		? FVector4f(static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z), 0.0f)
		: GetDefaultUnityObjectAxes();
}
