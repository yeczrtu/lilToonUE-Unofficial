#include "lilToonUnityReferenceInputs.h"
#include "Engine/TextureCube.h"
#include "TextureResource.h"

namespace
{
	bool IsShaderFinite(const FVector& Value)
	{
		return FMath::IsFinite(static_cast<float>(Value.X)) && FMath::IsFinite(static_cast<float>(Value.Y)) &&
			FMath::IsFinite(static_cast<float>(Value.Z));
	}
	bool IsShaderFinite(const FVector4& Value)
	{
		return FMath::IsFinite(static_cast<float>(Value.X)) && FMath::IsFinite(static_cast<float>(Value.Y)) &&
			FMath::IsFinite(static_cast<float>(Value.Z)) && FMath::IsFinite(static_cast<float>(Value.W));
	}
	bool IsSourceSpace(ElilToonSourceUnityColorSpace Space)
	{
		return Space == ElilToonSourceUnityColorSpace::Gamma || Space == ElilToonSourceUnityColorSpace::Linear;
	}
}

struct FlilToonUnityReflectionSnapshot::FTextureReferences
{
	FTextureReferenceRHIRef Cubes[2];
	FTextureReferenceRHIRef CustomCube;
};

FRHITexture* FlilToonUnityReflectionSnapshot::GetCubeTexture(int32 Index) const
{
	return TextureReferences && Index >= 0 && Index < Count
		? TextureReferences->Cubes[Index].GetReference() : nullptr;
}

FRHITexture* FlilToonUnityReflectionSnapshot::GetCustomCubeTexture() const
{
	return TextureReferences ? TextureReferences->CustomCube.GetReference() : nullptr;
}

bool FlilToonUnityLightingInput::Validate(FString& OutError) const
{
	if (VertexLights.Num() > 4)
	{
		OutError = TEXT("Unity BRP accepts at most four vertex lights.");
		return false;
	}
	for (const FlilToonUnityVertexLight& Light : VertexLights)
	{
		if (!IsShaderFinite(Light.Position) || !FMath::IsFinite(Light.Attenuation) ||
			!FMath::IsFinite(Light.ShaderColor.R) || !FMath::IsFinite(Light.ShaderColor.G) ||
			!FMath::IsFinite(Light.ShaderColor.B) || Light.Attenuation < 0.0f)
		{
			OutError = TEXT("Unity vertex light contains a non-finite value or negative attenuation.");
			return false;
		}
	}
	OutError.Reset();
	return true;
}

bool FlilToonUnityReflectionInput::Validate(FString& OutError) const
{
	if (Probes.Num() > 2 || !FMath::IsFinite(Probe0Weight) || Probe0Weight < 0 || Probe0Weight > 1)
	{
		OutError = TEXT("Provide at most two probes and a finite weight in [0,1].");
		return false;
	}
	if (bOverrideCustomCubeInput && (!CustomCubeInput.Cube || CustomCubeInput.Cube->SRGB ||
		!IsShaderFinite(CustomCubeInput.HDRDecode) || !IsSourceSpace(CustomCubeInput.ColorSpace)))
	{
		OutError = TEXT("Explicit Custom Cube requires raw SRGB-off texels and finite HDR decode metadata.");
		return false;
	}
	for (const auto& Probe : Probes)
	{
		if (!Probe.Cube || Probe.Cube->SRGB || !IsShaderFinite(Probe.Position) || !IsShaderFinite(Probe.BoxMin) ||
			!IsShaderFinite(Probe.BoxMax) || !IsShaderFinite(Probe.HDRDecode) || !IsSourceSpace(Probe.ColorSpace) ||
			(Probe.bBoxProjection && (Probe.BoxMin.X >= Probe.BoxMax.X || Probe.BoxMin.Y >= Probe.BoxMax.Y || Probe.BoxMin.Z >= Probe.BoxMax.Z)))
		{
			OutError = TEXT("Probe requires a raw SRGB-off cube, finite values and increasing box bounds. Original cube mips must be supplied.");
			return false;
		}
	}
	OutError.Reset();
	return true;
}

FlilToonUnityReflectionSnapshot FlilToonUnityReflectionSnapshot::Create(const FlilToonUnityReflectionInput& Input)
{
	FlilToonUnityReflectionSnapshot Result;
	FString Error;
	if (!Input.Validate(Error))
	{
		UE_LOG(LogTemp, Warning, TEXT("lilToon reference probes disabled: %s"), *Error);
		return Result;
	}
	Result.bEnabled = Input.bEnabled;
	// UTexture replaces its FTexture resource after async compilation/reimport.
	// The RHI reference follows that replacement and keeps queued draws safe.
	auto References = MakeShared<FTextureReferences, ESPMode::ThreadSafe>();
	Result.TextureReferences = References;
	Result.bOverrideCustomCubeInput = Input.bOverrideCustomCubeInput;
	if (Input.bOverrideCustomCubeInput)
	{
		References->CustomCube = Input.CustomCubeInput.Cube->TextureReference.TextureReferenceRHI;
		Result.CustomHDR = FVector4f(Input.CustomCubeInput.HDRDecode);
		Result.CustomGamma = Input.CustomCubeInput.ColorSpace == ElilToonSourceUnityColorSpace::Gamma;
	}
	Result.Count = Input.Probes.Num();
	Result.Weight = Input.Probe0Weight;
	for (int32 I = 0; I < Result.Count; ++I)
	{
		const auto& Probe = Input.Probes[I];
		References->Cubes[I] = Probe.Cube->TextureReference.TextureReferenceRHI;
		Result.Positions[I] = Probe.Position;
		Result.Min[I] = Probe.BoxMin;
		Result.Max[I] = Probe.BoxMax;
		Result.HDR[I] = FVector4f(Probe.HDRDecode);
		Result.BoxProjection[I] = Probe.bBoxProjection;
		Result.Gamma[I] = Probe.ColorSpace == ElilToonSourceUnityColorSpace::Gamma;
		Result.InterpolateMips[I] = Probe.bInterpolateMips;
	}
	return Result;
}
