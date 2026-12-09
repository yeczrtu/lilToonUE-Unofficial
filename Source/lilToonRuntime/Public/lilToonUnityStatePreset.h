#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonUnityStatePreset.generated.h"

class UMaterialInterface;

UENUM(BlueprintType)
enum class ElilToonUnityStateWriteKind : uint8
{
	GameObjectActive = 0,
	RendererEnabled = 1,
	LocalTransform = 2,
	MaterialReference = 3,
	MaterialParameters = 4
};

/** One authored write. Unspecified fields retain the receiving component's current values. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityStateWrite
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString Path;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	int32 ClassId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString Property;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString ScriptGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	int64 ScriptFileId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	ElilToonUnityStateWriteKind Kind = ElilToonUnityStateWriteKind::GameObjectActive;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	bool bEnabled = true;

	/** Unity Renderer material-array index; translated to component slots by the target binding. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	int32 MaterialIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	TObjectPtr<UMaterialInterface> Material;
	/** Unity null suppresses drawing; UE null would fall back to the mesh material. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	bool bUnityNullMaterial = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString MaterialSourceGuid;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	int64 MaterialSourceFileId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	FTransform LocalTransform = FTransform::Identity;

	/** Import bindings retain Unity components; the receiving target supplies its proven FBX basis. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	bool bUnityLocalTransform = false;

	/** Masks use Unity components when bUnityLocalTransform is set, otherwise UE local components. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	uint8 PositionMask = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	uint8 RotationMask = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	uint8 ScaleMask = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	FVector LocalEulerAngles = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	uint8 EulerMask = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	int32 RotationOrder = 4;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	FlilToonMaterialDefinition MaterialValues;

	/** Reflected definition field paths, including individual color channels when authored separately. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	TArray<FString> MaterialFields;
};

/** Fixed Unity AnimationClip state, explicitly applied by a receiving actor. */
UCLASS(BlueprintType)
class LILTOONRUNTIME_API UlilToonUnityStatePreset : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString UnityClipName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString UnityGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	int64 UnityFileId = 0;
	/** Animator owners proven by the package reference graph; empty for a reusable loose clip. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	TArray<FString> TargetPrefabGuids;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	TArray<FSoftObjectPath> RelatedAssets;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Unity State")
	TArray<FlilToonUnityStateWrite> Writes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	TArray<FString> UnconvertedBindings;
};
