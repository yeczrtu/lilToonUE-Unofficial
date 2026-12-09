#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "lilToonUnityStatePreset.h"
#include "lilToonUnityAnimatorTypes.h"
#include "lilToonUnityStateComponent.generated.h"

class USceneComponent;
class UMeshComponent;
class UlilToonDynamicMaterial;
class UlilToonMaterialInstance;
class UMaterialInstanceDynamic;

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityStateHierarchyNode
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	FString Path;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	bool bInitiallyActive = true;
};

/** Exact import-time association between a Unity object and a component on this actor. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityStateTarget
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	FString Path;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	int32 ClassId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	FName ComponentName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	FString SourceGuid;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	int64 SourceFileId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	TArray<FlilToonUnityStateHierarchyNode> Hierarchy;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	bool bInitiallyRendererEnabled = true;
	/** Unity material array index to UE component slot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	TArray<int32> MaterialSlots;
	/** Empty for a whole component; otherwise only these imported renderer slots are affected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity State")
	TArray<int32> VisibilityMaterialSlots;

	/** Material before an importer-created initial visibility overlay. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Unity State")
	TMap<int32, TObjectPtr<UMaterialInterface>> VisibleMaterials;
	/** Importer-owned visibility overlay; never replace a material changed by the receiving actor. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> InitialVisibilityMaterial;

	UPROPERTY()
	bool bHasTransformMapping = false;
	UPROPERTY()
	FTransform UnityReferenceTransform;
	UPROPERTY()
	FTransform ComponentReferenceTransform;
	UPROPERTY()
	FVector PositionFromUnityX = FVector::ZeroVector;
	UPROPERTY()
	FVector PositionFromUnityY = FVector::ZeroVector;
	UPROPERTY()
	FVector PositionFromUnityZ = FVector::ZeroVector;
	UPROPERTY()
	FQuat RotationBasis = FQuat::Identity;
	UPROPERTY()
	FIntVector ScaleComponentFromUnity = FIntVector(0, 1, 2);
	/** Explicit scale multiplier for generated Transform components, including zero reference scales. Zero keeps legacy reference-ratio conversion. */
	UPROPERTY()
	FVector ScaleFromUnity = FVector::ZeroVector;
};

/** Parameter ownership follows the object, even while a reference write detaches it. */
USTRUCT()
struct FlilToonUnityDynamicMaterialRestore
{
	GENERATED_BODY()
	UPROPERTY(Transient)
	TObjectPtr<UlilToonDynamicMaterial> Material;
	UPROPERTY(Transient)
	FlilToonMaterialDefinition Definition;
	TArray<FString> Fields;
};

USTRUCT()
struct FlilToonUnityStateRestore
{
	GENERATED_BODY()
	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> Component;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material;
	UPROPERTY(Transient)
	TObjectPtr<UlilToonMaterialInstance> InstanceMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> RuntimeMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UlilToonDynamicMaterial> ReferenceDynamicMaterial;
	UPROPERTY(Transient)
	TArray<FlilToonUnityDynamicMaterialRestore> DynamicMaterials;
	FTransform Transform = FTransform::Identity;
	uint8 PositionMask = 0;
	uint8 RotationMask = 0;
	uint8 ScaleMask = 0;
	bool bVisibilityTouched = false;
	bool bVisible = true;
	bool bHiddenInGame = false;
	int32 MaterialSlot = INDEX_NONE;
	bool bMaterialReferenceTouched = false;
	TMap<int32, bool> MaterialVisibilityByLod;
	/** State visibility of the slot's additional materials before the first write (unset: none). */
	bool bAdditionalMaterialVisibilityTouched = false;
	TOptional<bool> AdditionalMaterialVisibility;
};

USTRUCT()
struct FlilToonUnityControllerStateChannel
{
	GENERATED_BODY()
	UPROPERTY(Transient) TWeakObjectPtr<UObject> Owner;
	UPROPERTY(Transient) TArray<FlilToonUnityStateWrite> Writes;
};

UCLASS(ClassGroup = (lilToon), meta = (BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonUnityStateComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity State")
	FString SourcePrefabGuid;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "lilToon|Unity State")
	TArray<FlilToonUnityStateTarget> Targets;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity State")
	TArray<TSoftObjectPtr<UlilToonUnityStatePreset>> AvailablePresets;

	/** Applies authored fields; later overlapping writes win. Returns whether all stored writes applied.
	 * Import-time omissions remain in Preset.UnconvertedBindings even when this returns true. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|Unity State")
	bool ApplyStatePreset(const UlilToonUnityStatePreset* Preset);

	/** Restores touched fields. Dedicated parameter overrides retain their object identity;
	 * material reference writes and UE Standard overrides restore the original slot material. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|Unity State")
	void ResetAppliedState();

	/** Controller writes have their own restoration baseline. Called on the game thread. */
	bool ApplyControllerState(const TArray<FlilToonUnityStateWrite>& Writes, UObject* Owner = nullptr);
	void ResetControllerState(UObject* Owner = nullptr);
	const TArray<FString>& GetControllerUnresolvedWrites() const { return ControllerUnresolvedWrites; }

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|Unity State")
	TArray<FString> UnresolvedWrites;

private:
	bool ApplyCombinedControllerState(const TArray<FlilToonUnityStateWrite>& Writes);
	void RestoreControllerStateOnly();
	UPROPERTY(Transient) TArray<FlilToonUnityControllerStateChannel> ControllerChannels;
	bool ApplyWrites(TConstArrayView<FlilToonUnityStateWrite> Writes, TArray<FlilToonUnityStateWrite>* OutFailedWrites = nullptr);
	void SwapControllerSession();
	USceneComponent* ResolveComponent(FName Name) const;
	FlilToonUnityStateRestore& Capture(USceneComponent* Component, int32 MaterialSlot = INDEX_NONE);
	void CaptureMaterialReference(FlilToonUnityStateRestore& Record, UMeshComponent* Mesh);
	void UpdateVisibility(const FlilToonUnityStateTarget& Target, USceneComponent* Component);
	UPROPERTY(Transient)
	TArray<FlilToonUnityStateRestore> Restore;
	TLilToonAnimatorNameMap<bool> ActiveOverrides;
	TLilToonAnimatorNameMap<bool> RendererOverrides;
	UPROPERTY(Transient)
	TArray<FlilToonUnityStateRestore> ControllerRestore;
	/** Last attempted controller writes, including ones that failed or applied only partially. */
	UPROPERTY(Transient)
	TArray<FlilToonUnityStateWrite> LastControllerWrites;
	/** Writes from LastControllerWrites that left a diagnostic; the next apply retries them. */
	UPROPERTY(Transient)
	TArray<FlilToonUnityStateWrite> FailedControllerWrites;
	TLilToonAnimatorNameMap<bool> ControllerActiveOverrides;
	TLilToonAnimatorNameMap<bool> ControllerRendererOverrides;
	TArray<FString> ControllerUnresolvedWrites;
	bool bControllerSession = false;
};
