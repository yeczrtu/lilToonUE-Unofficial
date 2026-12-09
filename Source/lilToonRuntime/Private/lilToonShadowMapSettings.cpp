#include "lilToonShadowMapSettings.h"

void FlilToonShadowMapSettings::Sanitize()
{
	CascadeCount = CascadeCount >= 4 ? 4 : CascadeCount >= 2 ? 2 : 1;
	CascadeResolution = FMath::RoundUpToPowerOfTwo(FMath::Clamp(CascadeResolution, 128, 2048));
	LocalResolution = FMath::RoundUpToPowerOfTwo(FMath::Clamp(LocalResolution, 128, 2048));
	Distance = FMath::IsFinite(Distance) ? FMath::Clamp(Distance, 10.0f, 1000000.0f) : 2000.0f;
	CasterDistance = FMath::IsFinite(CasterDistance) ? FMath::Clamp(CasterDistance, 1.0f, 1000000.0f) : 10000.0f;
	if (CascadeSplits.ContainsNaN()) CascadeSplits = FVector(0.1, 0.25, 0.5);
	CascadeSplits.X = FMath::Clamp(CascadeSplits.X, 0.01, 0.97);
	CascadeSplits.Y = FMath::Clamp(CascadeSplits.Y, CascadeSplits.X + 0.01, 0.98);
	CascadeSplits.Z = FMath::Clamp(CascadeSplits.Z, CascadeSplits.Y + 0.01, 0.99);
	MaxLocalLights = FMath::Clamp(MaxLocalLights, 0, 4);
	MaxLocalFaces = FMath::Clamp(MaxLocalFaces, 0, 8);
	MaxCharacters = FMath::Clamp(MaxCharacters, 0, 8);
	CharacterResolution = FMath::RoundUpToPowerOfTwo(FMath::Clamp(CharacterResolution, 256, 2048));
	CharacterDistance = FMath::IsFinite(CharacterDistance) ? FMath::Clamp(CharacterDistance, 10.0f, Distance) : Distance;
	CharacterNormalBias = FMath::IsFinite(CharacterNormalBias) ? FMath::Clamp(CharacterNormalBias, 0.0f, 4.0f) : 1.0f;
	CharacterDepthBias = FMath::IsFinite(CharacterDepthBias) ? FMath::Clamp(CharacterDepthBias, 0.0f, 10.0f) : 0.2f;
	Filter = Filter == ElilToonShadowMapFilter::Hard ? Filter : ElilToonShadowMapFilter::Soft;
	NormalBias = FMath::IsFinite(NormalBias) ? FMath::Clamp(NormalBias, 0.0f, 4.0f) : 0.4f;
	DepthBias = FMath::IsFinite(DepthBias) ? FMath::Clamp(DepthBias, 0.0f, 16.0f) : 1.0f;
	EngineDepthBias = FMath::IsFinite(EngineDepthBias) ? FMath::Clamp(EngineDepthBias, 0.0f, 16.0f) : 1.0f;
	EngineCharacterSkip = FMath::IsFinite(EngineCharacterSkip) ? FMath::Clamp(EngineCharacterSkip, 0.0f, 1.0f) : 1.0f;
	if (DirectionalSource > ElilToonShadowMapDirectionalSource::Engine) DirectionalSource = ElilToonShadowMapDirectionalSource::Engine;
	if (LocalSource > ElilToonShadowMapLocalSource::Engine) LocalSource = ElilToonShadowMapLocalSource::Engine;
}
