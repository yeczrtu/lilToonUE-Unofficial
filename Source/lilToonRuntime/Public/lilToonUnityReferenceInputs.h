#pragma once

#include "CoreMinimal.h"
#include "lilToonTypes.h"
#include "lilToonUnityReferenceInputs.generated.h"

class UTextureCube;
class FRHITexture;

/** Shader-facing Unity BRP vertex light. Position is converted to UE world centimetres by the caller. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityVertexLight
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FVector Position = FVector::ZeroVector;

	/** unity_LightColor, already in the source shader's color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FLinearColor ShaderColor = FLinearColor::Black;

	/** unity_4LightAtten0: Unity metre-based attenuation, 25 / range^2 for point and spot lights
	 *  (measured in Unity 2022.3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	float Attenuation = 0.0f;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityLightingInput
{
	GENERATED_BODY()

	/** An enabled empty list deliberately supplies zero vertex lights. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	bool bOverrideVertexLights = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	TArray<FlilToonUnityVertexLight> VertexLights;

	bool Validate(FString& OutError) const;
};

/**
 * Cubes store raw Unity texels (SRGB off) with Unity's faces as they are, including original mip
 * levels and alpha. Position and the box bounds are UE world centimetres converted from Unity world
 * with the scene basis the importer places prefabs with: (x, y, z) -> (z, x, y) x 100.
 */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityReflectionProbe
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	TObjectPtr<UTextureCube> Cube = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FVector4 HDRDecode = FVector4(1, 1, 0, 0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	ElilToonSourceUnityColorSpace ColorSpace = ElilToonSourceUnityColorSpace::Linear;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FVector Position = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FVector BoxMin = FVector(-100);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FVector BoxMax = FVector(100);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	bool bBoxProjection = false;
	/** Match the source probe's sampler: false selects the nearest mip (a Bilinear probe texture), true
	 * interpolates mips (Trilinear). Unity 2022.3 imports baked probes and the baked default reflection
	 * with Trilinear filtering (measured).
	 * Probe 1 is read with probe 0's sampler, as in Unity, so only probe 0's value is used.
	 * Custom Cube uses lilToon's inline trilinear sampler and ignores this field. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	bool bInterpolateMips = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityReflectionInput
{
	GENERATED_BODY()
	/** Enabled with zero probes explicitly removes the environment (custom cubes still apply). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	bool bEnabled = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	TArray<FlilToonUnityReflectionProbe> Probes;
	/** Unity boxMin[0].w: 1 selects probe 0, 0 selects probe 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	float Probe0Weight = 1.0f;
	/** Explicit raw Custom Cube input; box fields are unused. Material Override still controls probe priority. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	bool bOverrideCustomCubeInput = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unity Reference")
	FlilToonUnityReflectionProbe CustomCubeInput;
	bool Validate(FString& OutError) const;
};

/** Render-thread snapshot contains no UObject pointers. */
struct LILTOONRUNTIME_API FlilToonUnityReflectionSnapshot
{
	bool bEnabled = false;
	bool bOverrideCustomCubeInput = false;
	FVector4f CustomHDR = FVector4f(1,1,0,0);
	bool CustomGamma = false;
	int32 Count = 0;
	float Weight = 1.0f;
	FVector Positions[2] = {};
	FVector Min[2] = {};
	FVector Max[2] = {};
	FVector4f HDR[2] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0)};
	bool BoxProjection[2] = {};
	bool Gamma[2] = {};
	bool InterpolateMips[2] = {};
	static FlilToonUnityReflectionSnapshot Create(const FlilToonUnityReflectionInput& Input);
	FRHITexture* GetCubeTexture(int32 Index) const;
	FRHITexture* GetCustomCubeTexture() const;
private:
	struct FTextureReferences;
	TSharedPtr<const FTextureReferences, ESPMode::ThreadSafe> TextureReferences;
};
