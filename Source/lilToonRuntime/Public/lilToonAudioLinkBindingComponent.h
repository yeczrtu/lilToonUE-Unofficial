#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "lilToonAudioLinkBindingComponent.generated.h"

class UMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

USTRUCT()
struct FlilToonAudioLinkMaterialBinding
{
	GENERATED_BODY()
	UPROPERTY(Transient) TWeakObjectPtr<UMeshComponent> Mesh;
	UPROPERTY(Transient) int32 MaterialIndex = INDEX_NONE;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Original;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Instance;
	UPROPERTY(Transient) bool bOwnsInstance = false;
};

USTRUCT()
struct FlilToonAudioLinkBoundsBinding
{
	GENERATED_BODY()
	UPROPERTY(Transient) TWeakObjectPtr<UMeshComponent> Mesh;
	UPROPERTY(Transient) float OriginalScale = 1.0f;
	UPROPERTY(Transient) float AppliedScale = 1.0f;
	UPROPERTY(Transient) bool bWarnedDegenerate = false;
};

/** Supplies the world's AudioLink input to ordinary UE mesh components on this actor. */
UCLASS(ClassGroup = (Rendering), meta = (BlueprintSpawnableComponent, DisplayName = "lilToon AudioLink Binding"))
class LILTOONRUNTIME_API UlilToonAudioLinkBindingComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UlilToonAudioLinkBindingComponent();

	/** Rebind after replacing a material or adding a mesh. Also checked periodically during play. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|AudioLink")
	void RefreshBindings();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;
	virtual void OnRegister() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnUnregister() override;

private:
	void RestoreBindings();
	void UpdateBounds(UMeshComponent* Mesh);
	float RefreshElapsed = 0.0f;
	UPROPERTY(Transient) TArray<FlilToonAudioLinkMaterialBinding> Bindings;
	UPROPERTY(Transient) TArray<FlilToonAudioLinkBoundsBinding> BoundsBindings;
};
