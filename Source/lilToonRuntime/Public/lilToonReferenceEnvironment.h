#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "lilToonTypes.h"
#include "lilToonReferenceEnvironment.generated.h"

class FSceneInterface;

UENUM(BlueprintType)
enum class ElilToonUnityFogMode : uint8
{
	Disabled = 0,
	Linear = 1,
	Exp = 2,
	Exp2 = 3,
};

UENUM(BlueprintType)
enum class ElilToonReferenceShadowProjection : uint8
{
	Directional = 0,
	Spot = 1,
	Point = 2,
};

UENUM(BlueprintType)
enum class ElilToonReferenceShadowFilter : uint8
{
	/** Unity BRP hard shadows: one bilinear depth-comparison fetch. */
	Hard = 0,
	/** Unity BRP soft shadows of a directional light: the 7x7 tent PCF of the screen-space shadow pass. */
	Soft = 1,
	/** Square PCF of point-sampled comparisons, FilterRadius texels each side. Not a Unity filter. */
	Box = 2,
};

/**
 * Only the directional projection shadows lilToon receivers: in BRP only the main directional light's
 * shadow reaches lilToon 2.3.4 (its ForwardAdd pass has no shadow variants), and Gem never samples it.
 * Spot and Point render the caster depth only.
 */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonReferenceShadowSettings
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	bool bEnabled = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	ElilToonReferenceShadowProjection Projection = ElilToonReferenceShadowProjection::Directional;
	/** UE world transform; local X is the light's forward direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	FTransform LightTransform;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	float NearCm = 10.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	float FarCm = 10000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	float OrthoWidthCm = 1000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	float FieldOfViewDegrees = 60.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	int32 Resolution = 512;
	/** Bias in normalized reversed depth, applied at comparison. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	float DepthBias = 0.0001f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	ElilToonReferenceShadowFilter Filter = ElilToonReferenceShadowFilter::Hard;
	/** Box filter only: square PCF radius in texels; zero is one point sample. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference Shadow")
	int32 FilterRadius = 0;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonReferenceEnvironmentSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	bool bEnabled = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	bool bUseBackground = false;

	/** Unexposed shader-space RGBA, including destination alpha. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	FLinearColor Background = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	ElilToonSourceUnityColorSpace ColorSpace = ElilToonSourceUnityColorSpace::Linear;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	ElilToonUnityFogMode FogMode = ElilToonUnityFogMode::Disabled;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	float FogDensity = 0.01f;

	/** Unity metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	float FogStart = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	float FogEnd = 300.0f;

	/** Unity camera clipping planes in metres, used by UNITY_Z_0_FAR_FROM_CLIPSPACE. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	float CameraNear = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	float CameraFar = 1000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	FlilToonReferenceShadowSettings Shadow;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	bool bOverrideMainLighting = false;
	/** Unity shader-facing colors, already in Source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	FLinearColor MainLightColor = FLinearColor::White;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	FLinearColor DirectSHColor = FLinearColor::Black;
	/** Direction towards the light, converted to the UE basis by the caller. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Reference")
	FVector MainLightDirection = FVector(0, 0, 1);

	bool Validate(FString& OutError) const;
};

/** Opt-in inputs; never modifies a world's existing lights, fog or material assets. */
UCLASS(BlueprintType)
class LILTOONRUNTIME_API AlilToonReferenceEnvironment : public AActor
{
	GENERATED_BODY()
public:
	AlilToonReferenceEnvironment();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Reference")
	FlilToonReferenceEnvironmentSettings Settings;

	UFUNCTION(BlueprintCallable, Category = "lilToon|Unity Reference")
	bool SetReferenceSettings(const FlilToonReferenceEnvironmentSettings& Input, FString& OutError);

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void PostRegisterAllComponents() override;
	virtual void PostUnregisterAllComponents() override;
	virtual void BeginDestroy() override;
	virtual void Destroyed() override;

	/** Copies plain values under a lock. Safe on the render thread; no UObject access. */
	static FlilToonReferenceEnvironmentSettings GetForScene(const FSceneInterface* Scene);

private:
	void Publish();
	void Unpublish();
	const FSceneInterface* PublishedScene = nullptr;
};
