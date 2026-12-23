#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettingsBackedByCVars.h"
#include "lilToonSettings.generated.h"

/** Project Settings > Plugins > lilToon. Every value is the console variable it names. */
UCLASS(config = Engine, defaultconfig, meta = (DisplayName = "lilToon"))
class UlilToonSettings : public UDeveloperSettingsBackedByCVars
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Scene intensity that authored white is written with. Higher shows a whiter white and feeds more bloom. */
	UPROPERTY(config, EditAnywhere, Category = "Look", meta = (ConsoleVariable = "r.lilToon.Look.WhiteIntensity", ClampMin = 1, ClampMax = 16))
	float WhiteIntensity = 3.5f;

	/** How much dark and middle values follow the view's film curve. Deepens darks; 0 keeps the authored tones. */
	UPROPERTY(config, EditAnywhere, Category = "Look", meta = (ConsoleVariable = "r.lilToon.Look.Punch", ClampMin = 0, ClampMax = 1))
	float Punch = 0.5f;

	/** Raises the saturation of moderately saturated colors. */
	UPROPERTY(config, EditAnywhere, Category = "Look", meta = (ConsoleVariable = "r.lilToon.Look.Vibrance", ClampMin = 0, ClampMax = 1))
	float Vibrance = 0.2f;

	/** How much characters follow the camera exposure. 1 brightens and darkens them with the scene; 0 shows the same colors at every exposure. */
	UPROPERTY(config, EditAnywhere, Category = "Look", meta = (ConsoleVariable = "r.lilToon.Look.ExposureFollow", ClampMin = 0, ClampMax = 1))
	float ExposureFollow = 1.0f;

	/** Illuminance in lux under which a surface shows its colors as authored: Unity's light of intensity 1. Raise it for scenes lit in physical units. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting", meta = (ConsoleVariable = "r.lilToon.ReferenceIlluminance", ClampMin = 0.0001))
	float ReferenceIlluminance = 3.14f;

	/** Point, spot and rect lights that light characters in a view. The ones that light them most are kept. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting", meta = (ConsoleVariable = "r.lilToon.MaxLocalLights", ClampMin = 0, ClampMax = 8))
	int32 MaxLocalLights = 8;

	/** Receiver depth bias in texels where surfaces read the engine's cascaded shadow maps. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting", meta = (ConsoleVariable = "r.lilToon.ShadowBias", ClampMin = 0, ClampMax = 16))
	float CascadeShadowBias = 1.0f;

	/**
	 * With virtual shadow maps, surfaces that receive shadows get a G-buffer the engine requests shadow map pages for.
	 * The engine then lights those pixels too. Off leaves their shadows coarse or missing.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Lighting", meta = (ConsoleVariable = "r.lilToon.ShadowPages"))
	bool bVirtualShadowMapPages = true;
};
