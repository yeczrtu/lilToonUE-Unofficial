#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "lilToonUnityMeshImportData.generated.h"

/**
 * How the importer laid out a Unity mesh's object space in this UE mesh asset.
 * lilToon's object-space inputs (position dissolve, light direction override with
 * w = 1, FakeShadow vector, flat and SDF face vectors, tessellation and AudioLink
 * vertex offsets) are authored in Unity object space, so the shaders need the
 * same axes. A mesh without this data uses the UE FBX importer's layout, where
 * Unity object (x, y, z) is UE local (-x, z, y).
 */
UCLASS()
class LILTOONRUNTIME_API UlilToonUnityMeshImportData : public UAssetUserData
{
	GENERATED_BODY()

public:
	/** UE local axis of Unity object X: +-1, +-2 or +-3 for UE +-X, +-Y or +-Z. */
	UPROPERTY(VisibleAnywhere, Category = "lilToon|Unity")
	int32 UnrealAxisOfUnityX = -1;

	/** UE local axis of Unity object Y, encoded as UnrealAxisOfUnityX. */
	UPROPERTY(VisibleAnywhere, Category = "lilToon|Unity")
	int32 UnrealAxisOfUnityY = 3;

	/** UE local axis of Unity object Z, encoded as UnrealAxisOfUnityX. */
	UPROPERTY(VisibleAnywhere, Category = "lilToon|Unity")
	int32 UnrealAxisOfUnityZ = 2;
};

namespace lilToon::UnityMesh
{
	/** The UE FBX importer's layout of Unity object space. */
	inline FVector4f GetDefaultUnityObjectAxes() { return FVector4f(-1.0f, 3.0f, 2.0f, 0.0f); }

	/**
	 * Signed UE axis (1-based) of Unity object X, Y and Z for a mesh asset, read from its
	 * UlilToonUnityMeshImportData; the default FBX layout when it has none.
	 */
	LILTOONRUNTIME_API FVector4f GetUnityObjectAxes(const UObject* MeshAsset);
}
