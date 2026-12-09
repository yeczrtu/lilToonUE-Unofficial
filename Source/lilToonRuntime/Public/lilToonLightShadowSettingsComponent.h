#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LightComponentId.h"
#include "lilToonLightShadowSettingsComponent.generated.h"

class ULightComponent;
class FSceneInterface;

UENUM(BlueprintType)
enum class ElilToonLightShadowMode : uint8 { Inherit, Disabled, Hard, Soft };

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonLightShadowSettings
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow")
	ElilToonLightShadowMode Mode = ElilToonLightShadowMode::Inherit;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow", meta=(ClampMin="0", ClampMax="1"))
	float Strength = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow", meta=(ClampMin="0", ClampMax="100"))
	float Priority = 1.0f;
	/** Negative values inherit renderer settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow", meta=(ClampMin="-1", ClampMax="4"))
	float NormalBias = -1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow", meta=(ClampMin="-1", ClampMax="16"))
	float DepthBias = -1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow", meta=(Units="cm", ClampMin="0.1"))
	float NearPlane = 10.0f;
	/** Preserved import request; effective size remains capped by the renderer's atlas tile. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow", meta=(ClampMin="0", ClampMax="16384"))
	int32 RequestedResolution = 0;
};

/** Explicitly targets one light; no UObject is dereferenced on the render thread. */
UCLASS(ClassGroup=(lilToon), meta=(BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonLightShadowSettingsComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UlilToonLightShadowSettingsComponent();
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow")
	TObjectPtr<ULightComponent> TargetLight;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Shadow")
	FlilToonLightShadowSettings Settings;
	UFUNCTION(BlueprintCallable, Category="lilToon|Shadow")
	void RefreshSettings();
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
	static TMap<FLightComponentId, FlilToonLightShadowSettings> GetSceneSettings(const FSceneInterface* Scene);
private:
	void Unpublish();
	const FSceneInterface* PublishedScene = nullptr;
};
