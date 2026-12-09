#pragma once

#include "CoreMinimal.h"
#include "lilToonMaterialInstance.h"

namespace lilToonComponentBounds
{
constexpr float MaxAutoBoundsExpansionCm = 10000.0f;

inline bool IsFurFamily(const FlilToonMaterialDefinition& Definition)
{
	const bool bFurRole =
		Definition.RenderState.MaterialRole == ElilToonMaterialRole::Surface ||
		Definition.RenderState.MaterialRole == ElilToonMaterialRole::FurOnly;
	const bool bFurBlendMode =
		Definition.RenderState.BlendMode == ElilToonBlendMode::Fur ||
		Definition.RenderState.BlendMode == ElilToonBlendMode::FurCutout;
	return bFurRole && bFurBlendMode;
}

inline float GetMaterialFurExpansionCm(
	const FlilToonMaterialDefinition& Definition,
	const float MaxComponentScale)
{
	if (!IsFurFamily(Definition))
	{
		return 0.0f;
	}

	const double FurLengthCm = FMath::Abs(static_cast<double>(Definition.Fur.FurVector.A)) * 100.0;
	const double FurPreLengthScale =
		Definition.RenderState.TransparentPassMode == ElilToonTransparentPassMode::TwoPass
			? FMath::Max(1.0, FMath::Abs(static_cast<double>(Definition.Fur.FurCutoutLength)))
			: 1.0;
	const double ExpansionCm =
		FurLengthCm * FMath::Max(static_cast<double>(MaxComponentScale), 0.0) * FurPreLengthScale *
			(1.0 + FMath::Abs(static_cast<double>(Definition.Fur.FurGravity)) +
				4.0 * FMath::Abs(static_cast<double>(Definition.Fur.FurTouchStrength))) +
		FurLengthCm * FMath::Abs(static_cast<double>(Definition.Fur.FurRandomize));
	return FMath::IsFinite(ExpansionCm)
		? static_cast<float>(FMath::Min(ExpansionCm, static_cast<double>(MAX_flt)))
		: MAX_flt;
}

inline float GetMaterialAudioLinkExpansionCm(
	const FlilToonMaterialDefinition& Definition,
	const float MaxComponentScale)
{
	// Multi Gem evaluates vertex AudioLink independently of the fragment toggle.
	const bool bMultiGem = Definition.RenderState.BlendMode == ElilToonBlendMode::Gem &&
		Definition.Import.GemShaderVariant == ElilToonGemShaderVariant::Multi;
	if ((!Definition.AudioLink.bUseAudioLink && !bMultiGem) || !Definition.AudioLink.bAudioLink2Vertex)
	{
		return 0.0f;
	}

	// The shader offsets in Unity object meters, then transforms the centimeter
	// vector by LocalToWorld. Its largest absolute scale bounds every direction,
	// including negative and non-uniform scales and normal + directional offsets.
	const FLinearColor& Strength = Definition.AudioLink.AudioLinkVertexStrength;
	const double ExpansionCm =
		(FMath::Abs(static_cast<double>(Strength.A)) + FVector(Strength.R, Strength.G, Strength.B).Size()) *
		100.0 * FMath::Max(static_cast<double>(MaxComponentScale), 0.0);
	return FMath::IsFinite(ExpansionCm)
		? static_cast<float>(FMath::Min(ExpansionCm, static_cast<double>(MAX_flt)))
		: MAX_flt;
}

inline float GetMaterialNonFurExpansionCm(
	const FlilToonMaterialDefinition& Definition,
	const float BaseDiameterCm = 0.0f,
	const float MaxComponentScale = 1.0f)
{
	const bool bSurfaceMaterial =
		Definition.RenderState.MaterialRole == ElilToonMaterialRole::Surface;
	const bool bFurFamily = IsFurFamily(Definition);
	const float AudioLinkExpansionCm = GetMaterialAudioLinkExpansionCm(Definition, MaxComponentScale);

	// OutlineZBias is authored in lilToon meters, so include its UE centimeter offset in bounds.
	const float OutlineExpansionCm =
		bSurfaceMaterial && !bFurFamily && Definition.Outline.bUseOutline
			? FMath::Max(Definition.Outline.OutlineWidth, 0.0f) +
				FMath::Abs(Definition.Outline.OutlineZBias) * 100.0f
			: 0.0f;

	const bool bAllowsFakeShadow =
		(bSurfaceMaterial && !bFurFamily) ||
		Definition.RenderState.MaterialRole == ElilToonMaterialRole::FakeShadowOnly;
	const float FakeShadowExpansionCm =
		bAllowsFakeShadow && Definition.Lighting.bUseFakeShadow
			? FMath::Abs(Definition.Lighting.FakeShadowVector.A) * 100.0f
			: 0.0f;
	const float PreTessellationExpansionCm =
		AudioLinkExpansionCm +
		FMath::Max(OutlineExpansionCm, FakeShadowExpansionCm);

	// The PN projection can move an interpolated point by at most the control
	// triangle diameter, plus the pre-tessellation vertex displacement on both
	// ends and the authored shrink (which the GS evaluates in centimeters).
	const float TessellationExpansionCm = bSurfaceMaterial && !bFurFamily && Definition.Tessellation.bEnabled
		? FMath::Clamp(Definition.Tessellation.TessStrength, 0.0f, 1.0f) *
			(FMath::Max(BaseDiameterCm, 0.0f) +
			 2.0f * PreTessellationExpansionCm +
			 FMath::Clamp(Definition.Tessellation.TessShrink, 0.0f, 1.0f))
		: 0.0f;

	// An authored AudioLink displacement can exceed the legacy automatic-bounds
	// cap. Never return a box smaller than that displacement (or its tessellation).
	const double ExpansionCm = static_cast<double>(PreTessellationExpansionCm) + TessellationExpansionCm;
	return FMath::Clamp(
		FMath::IsFinite(ExpansionCm) ? static_cast<float>(FMath::Min(ExpansionCm, static_cast<double>(MAX_flt))) : MAX_flt,
		0.0f,
		AudioLinkExpansionCm > 0.0f ? MAX_flt : MaxAutoBoundsExpansionCm);
}

inline float GetMaterialExpansionCm(
	const FlilToonMaterialDefinition& Definition,
	const float BaseDiameterCm = 0.0f,
	const float MaxComponentScale = 1.0f)
{
	const double ExpansionCm =
		static_cast<double>(GetMaterialNonFurExpansionCm(Definition, BaseDiameterCm, MaxComponentScale)) +
		static_cast<double>(GetMaterialFurExpansionCm(Definition, MaxComponentScale));
	return FMath::IsFinite(ExpansionCm)
		? static_cast<float>(FMath::Min(ExpansionCm, static_cast<double>(MAX_flt)))
		: MAX_flt;
}

template <typename ComponentType>
float GetComponentExpansionCm(
	const ComponentType& Component,
	const float BaseDiameterCm = 0.0f,
	const float MaxComponentScale = 1.0f)
{
	float ExpansionCm = 0.0f;
	const int32 NumMaterials = Component.GetNumMaterials();
	for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
	{
		const UMaterialInterface* Material = Component.GetMaterial(MaterialIndex);
		const UlilToonMaterialInstance* lilToonMaterial = UlilToonMaterialInstance::FindlilToonMaterial(Material);
		if (!lilToonMaterial)
		{
			continue;
		}

		ExpansionCm = FMath::Max(
			ExpansionCm,
			GetMaterialExpansionCm(
				lilToonMaterial->GetMaterialDefinitionRef(),
				BaseDiameterCm,
				MaxComponentScale));
	}

	return ExpansionCm;
}

inline FBoxSphereBounds ExpandBounds(const FBoxSphereBounds& Bounds, const float ExpansionCm)
{
	if (ExpansionCm <= UE_SMALL_NUMBER)
	{
		return Bounds;
	}

	FBoxSphereBounds ExpandedBounds = Bounds;
	ExpandedBounds.BoxExtent += FVector(ExpansionCm);
	ExpandedBounds.SphereRadius += ExpansionCm;
	return ExpandedBounds;
}
}
