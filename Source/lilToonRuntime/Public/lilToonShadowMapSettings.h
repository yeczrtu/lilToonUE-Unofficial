#pragma once

#include "CoreMinimal.h"
#include "lilToonShadowMapSettings.generated.h"

UENUM(BlueprintType)
enum class ElilToonShadowMapFilter : uint8 { Hard, Soft };

/** Where the main directional light's scene casters come from. */
UENUM(BlueprintType)
enum class ElilToonShadowMapDirectionalSource : uint8
{
	/** lilToon renders its own cascades. */
	Own UMETA(DisplayName="lilToon Cascades"),
	/** Sample the cascades the engine rendered for the light; lilToon's own where the view has none. */
	Engine UMETA(DisplayName="Engine Shadow Map"),
};

/** Where the Spot, Point and Rect lights' shadows come from. */
UENUM(BlueprintType)
enum class ElilToonShadowMapLocalSource : uint8
{
	/** lilToon renders its own faces, within the local light budget below. */
	Own UMETA(DisplayName="lilToon Faces"),
	/** Look up the virtual shadow map the engine rendered for the light; a light without one gets lilToon's own faces. */
	Engine UMETA(DisplayName="Engine Shadow Map"),
};

/** Bounded conventional shadow maps. Distances are Unreal centimetres. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonShadowMapSettings
{
	GENERATED_BODY()
	/** Engine cascades hold every caster the light shadows (Nanite, foliage, landscape) and follow the light's own cascade settings; the cascade settings below then apply only where lilToon renders its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CSM")
	ElilToonShadowMapDirectionalSource DirectionalSource = ElilToonShadowMapDirectionalSource::Engine;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CSM", meta=(ClampMin="1", ClampMax="4"))
	int32 CascadeCount = 4;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CSM", meta=(ClampMin="128", ClampMax="2048"))
	int32 CascadeResolution = 1024;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CSM", meta=(Units="cm", ClampMin="10"))
	float Distance = 2000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CSM")
	FVector CascadeSplits = FVector(0.1, 0.25, 0.5);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CSM", meta=(Units="cm", ClampMin="1"))
	float CasterDistance = 10000.0f;
	/** Engine shadow maps hold every caster the light shadows and have no lilToon budget; the budget below then applies only to lights the engine renders no virtual shadow map for. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Local Lights")
	ElilToonShadowMapLocalSource LocalSource = ElilToonShadowMapLocalSource::Engine;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Local Lights", meta=(ClampMin="128", ClampMax="2048"))
	int32 LocalResolution = 512;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Local Lights", meta=(ClampMin="0", ClampMax="4"))
	int32 MaxLocalLights = 4;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Local Lights", meta=(ClampMin="0", ClampMax="8"))
	int32 MaxLocalFaces = 8;
	/** Characters (actors with lilToonCharacterShadowComponent) given their own fitted tile for the main directional light. 0 disables. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Characters", meta=(ClampMin="0", ClampMax="8"))
	int32 MaxCharacters = 4;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Characters", meta=(ClampMin="256", ClampMax="2048"))
	int32 CharacterResolution = 1024;
	/** Characters farther than this from the camera keep the cascades; capped at Distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Characters", meta=(Units="cm", ClampMin="10"))
	float CharacterDistance = 2000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Characters", meta=(ClampMin="0", ClampMax="4", ToolTip="Caster normal inset in character-tile texels."))
	float CharacterNormalBias = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Characters", meta=(Units="cm", ClampMin="0", ClampMax="10", ToolTip="Depth comparison bias in centimetres. Character tiles cover only the character's depth, so D16 units would be too fine."))
	float CharacterDepthBias = 0.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Filtering")
	ElilToonShadowMapFilter Filter = ElilToonShadowMapFilter::Soft;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bias", meta=(ClampMin="0", ClampMax="4", ToolTip="Caster normal inset in shadow texels; independent of ray tracing bias."))
	float NormalBias = 0.4f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bias", meta=(ClampMin="0", ClampMax="16", ToolTip="Additional depth comparison bias in D16 depth units."))
	float DepthBias = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bias", meta=(ClampMin="0", ClampMax="16", ToolTip="Receiver depth bias in shadow texels of the sampled cascade when the engine's shadow map is the directional source."))
	float EngineDepthBias = 1.0f;
	/** With the engine's shadow map as the directional source, a character that owns a tile takes the engine's shadow from where the light leaves its bounding sphere, so the tile alone draws its self shadow. 0 keeps the engine's shadow inside the sphere as well. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Characters", meta=(ClampMin="0", ClampMax="1"))
	float EngineCharacterSkip = 1.0f;
	void Sanitize();
};
