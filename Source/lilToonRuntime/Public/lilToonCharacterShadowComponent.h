#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PrimitiveComponentId.h"
#include "lilToonCharacterShadowComponent.generated.h"

class FSceneInterface;

/** Render-thread copy of one character; holds component ids only, never UObjects. */
struct LILTOONRUNTIME_API FlilToonCharacterShadowEntry
{
	uint32 Key = 0;
	TArray<FPrimitiveComponentId> Members;
	float Priority = 1.0f;
	float BoundsScale = 1.0f;
	/** Negative values inherit the renderer's Character* settings. */
	float NormalBias = -1.0f;
	float DepthBias = -1.0f;
};

/**
 * Groups every primitive component of the owning actor into one character. With the
 * Shadow Map scene-shadow backend, the main directional light renders such a character
 * into its own fitted tile, and the cascades then carry only the other casters.
 */
UCLASS(ClassGroup=(lilToon), meta=(BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonCharacterShadowComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UlilToonCharacterShadowComponent();
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Character Shadow")
	bool bEnabled = true;
	/** Selection weight when more characters than Max Characters compete for tiles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Character Shadow", meta=(ClampMin="0", ClampMax="100"))
	float Priority = 1.0f;
	/** Enlarges the fitted sphere, for casters that leave their component bounds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Character Shadow", meta=(ClampMin="1", ClampMax="4"))
	float BoundsScale = 1.0f;
	/** Caster normal inset in tile texels. Negative values inherit the project setting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Character Shadow", meta=(ClampMin="-1", ClampMax="4"))
	float NormalBias = -1.0f;
	/** Depth comparison bias in centimetres. Negative values inherit the project setting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Character Shadow", meta=(ClampMin="-1", ClampMax="10"))
	float DepthBias = -1.0f;
	/** Also include actors attached to the owner that have no character shadow component of their own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category="Character Shadow")
	bool bIncludeAttachedActors = false;

	UFUNCTION(BlueprintCallable, Category="lilToon|Shadow")
	void RefreshCharacter();
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
	/** One entry per character key; a component id claimed by several characters stays with the lowest key. */
	static TArray<FlilToonCharacterShadowEntry> GetSceneCharacters(const FSceneInterface* Scene);
private:
	void Unpublish();
	const FSceneInterface* PublishedScene = nullptr;
};
