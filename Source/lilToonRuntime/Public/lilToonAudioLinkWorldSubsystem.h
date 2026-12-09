#pragma once

#include "CoreMinimal.h"
#include "RHIResources.h"
#include "Subsystems/WorldSubsystem.h"
#include "lilToonAudioLinkWorldSubsystem.generated.h"

class AlilToonAudioLinkSource;
class UTexture2D;
class FSceneInterface;
struct FlilToonAudioLinkRuntime;

/** Owns an RHI reference only: safe for render-thread and parallel mesh pass use. */
struct LILTOONRUNTIME_API FlilToonAudioLinkRenderInput
{
	FTextureRHIRef Texture;
	bool bValid = false;
};

/** One analysis pipeline per game/PIE World. AudioDevice sharing also shares its mix. */
UCLASS()
class LILTOONRUNTIME_API UlilToonAudioLinkWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	UlilToonAudioLinkWorldSubsystem();
	UlilToonAudioLinkWorldSubsystem(FVTableHelper& Helper);
	virtual ~UlilToonAudioLinkWorldSubsystem() override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

	/** Stable transient texture, retained across source changes. Game thread only. */
	UFUNCTION(BlueprintPure, Category="lilToon|AudioLink") UTexture2D* GetAudioTexture() const { return AudioTexture; }
	UFUNCTION(BlueprintPure, Category="lilToon|AudioLink") bool HasLiveInput() const { return bHasLiveInput; }
	void RegisterSource(AlilToonAudioLinkSource* Source);
	void UnregisterSource(AlilToonAudioLinkSource* Source);
	static FlilToonAudioLinkRenderInput GetForScene(const FSceneInterface* Scene);

private:
	void StopCapture();
	void PublishValidity(bool bValid);
	UPROPERTY(Transient) TObjectPtr<UTexture2D> AudioTexture;
	TArray<TWeakObjectPtr<AlilToonAudioLinkSource>> Sources;
	TUniquePtr<FlilToonAudioLinkRuntime> Runtime;
	bool bHasLiveInput = false;
};
