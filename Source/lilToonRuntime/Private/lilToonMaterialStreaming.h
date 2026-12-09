#pragma once

#include "Containers/StringView.h"
#include "Engine/TextureStreamingTypes.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Materials/MaterialInterface.h"
#include "lilToonMaterialDefinition.h"

namespace lilToon::MaterialStreaming::Internal
{
/** Game-thread snapshot; the dedicated shaders do not obtain textures from a UE material graph. */
struct FDefinitionTextures
{
	TArray<TWeakObjectPtr<UTexture>> Textures;
	float UVScale = 1.0f;

	uint32 GetSignature() const
	{
		uint32 Signature = GetTypeHash(UVScale);
		for (const TWeakObjectPtr<UTexture>& Texture : Textures)
		{
			Signature = HashCombineFast(Signature, GetTypeHash(Texture));
		}
		return Signature;
	}
};

inline FDefinitionTextures CaptureDefinitionTextures(const FlilToonMaterialDefinition& Definition)
{
	check(IsInGameThread());
	FDefinitionTextures Result;
	const auto FiniteMagnitude = [](const float Value) -> double
	{
		return FMath::IsFinite(Value) ? FMath::Abs(static_cast<double>(Value)) : 1.0;
	};
	const auto TransformScale = [&FiniteMagnitude](const FLinearColor& Transform) -> double
	{
		return FMath::Max(1.0, FMath::Max(FiniteMagnitude(Transform.R), FiniteMagnitude(Transform.G)));
	};
	const double MainUVScale = TransformScale(Definition.Main.MainTex_ST);
	double OtherUVScale = 1.0;
	// Use the schema so dedicated-only maps remain covered as features are added.
	// Masks and normals can apply their ST after Main ST. Multiplying their maximum
	// axis scales bounds that composition even with rotation between the transforms.
	// Independent UV channels are conservatively covered too; offsets do not matter.
#define LILTOON_STREAM_Bool(Group, Name)
#define LILTOON_STREAM_Enum(Group, Name)
#define LILTOON_STREAM_Scalar(Group, Name)
#define LILTOON_STREAM_Texture(Group, Name) \
	if (UTexture* Texture = Definition.Group.Name.Get()) { Result.Textures.AddUnique(Texture); }
#define LILTOON_STREAM_Vector(Group, Name) \
	if (FStringView(TEXT(#Name)).EndsWith(TEXT("_ST")) && FStringView(TEXT(#Name)) != FStringView(TEXT("MainTex_ST"))) \
	{ \
		OtherUVScale = FMath::Max(OtherUVScale, TransformScale(Definition.Group.Name)); \
	}
#define LILTOON_MATERIAL_PROPERTY(Group, Name, PropertyKind, PreviewKind, PreviewName) LILTOON_STREAM_##PropertyKind(Group, Name)
#include "lilToonMaterialSchema.inl"
#undef LILTOON_MATERIAL_PROPERTY
#undef LILTOON_STREAM_Vector
#undef LILTOON_STREAM_Texture
#undef LILTOON_STREAM_Scalar
#undef LILTOON_STREAM_Enum
#undef LILTOON_STREAM_Bool
	double UVScale = MainUVScale * OtherUVScale;
	const auto IncludeDecalAtlas = [&UVScale, &TransformScale, &FiniteMagnitude](
		const bool bEnabled, const FLinearColor& Transform, const FLinearColor& Animation, const FLinearColor& SubParam)
	{
		if (!bEnabled) { return; }
		const double Columns = FMath::IsFinite(Animation.R) ? FMath::Max(static_cast<double>(Animation.R), 1.0) : 1.0;
		const double Rows = FMath::IsFinite(Animation.G) ? FMath::Max(static_cast<double>(Animation.G), 1.0) : 1.0;
		const double AtlasScale = FMath::Max(1.0, FMath::Max(FiniteMagnitude(SubParam.R) / Columns, FiniteMagnitude(SubParam.G) / Rows));
		// Layer color starts from raw selected UV. Atlas border interpolation only
		// shrinks the result, so ST times atlas scale is a conservative upper bound.
		UVScale = FMath::Max(UVScale, TransformScale(Transform) * AtlasScale);
	};
	IncludeDecalAtlas(Definition.Main.bUseMain2ndTex,
		Definition.Main.Main2ndTex_ST, Definition.Main.Main2ndTexDecalAnimation, Definition.Main.Main2ndTexDecalSubParam);
	IncludeDecalAtlas(Definition.Main.bUseMain3rdTex,
		Definition.Main.Main3rdTex_ST, Definition.Main.Main3rdTexDecalAnimation, Definition.Main.Main3rdTexDecalSubParam);
	Result.UVScale = static_cast<float>(FMath::Min(UVScale, static_cast<double>(MAX_flt)));
	return Result;
}

inline void AppendDefinitionStreamingInfo(
	const FDefinitionTextures& DefinitionTextures,
	const FBoxSphereBounds& PrimitiveBounds,
	const FMeshUVChannelInfo& UVChannelData,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets,
	const float ComponentScaling = 1.0f)
{
	float Density = 0.0f;
	for (const float ChannelDensity : UVChannelData.LocalUVDensities)
	{
		if (FMath::IsFinite(ChannelDensity)) { Density = FMath::Max(Density, ChannelDensity); }
	}
	const double SafeComponentScaling = FMath::IsFinite(ComponentScaling) ? FMath::Max(static_cast<double>(ComponentScaling), 0.0) : 1.0;
	const double ScaledDensity = static_cast<double>(Density > 0.0f ? Density : 1.0f) * DefinitionTextures.UVScale * SafeComponentScaling;
	Density = static_cast<float>(FMath::Min(ScaledDensity, static_cast<double>(MAX_flt)));
	for (const TWeakObjectPtr<UTexture>& Texture : DefinitionTextures.Textures)
	{
		if (UTexture* Asset = Texture.Get())
		{
			OutStreamableRenderAssets.Emplace(Asset, PrimitiveBounds, Density, PackedRelativeBox_Identity);
		}
	}
}

inline void AppendCachedMaterialStreamingInfo(
	const FMaterialCachedTexturesSamplingInfo& CachedSamplingInfo,
	const FBoxSphereBounds& PrimitiveBounds,
	const FMeshUVChannelInfo& UVChannelData,
	const EMaterialQualityLevel::Type QualityLevel,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets)
{
	const TArray<uint16>& Mapping =
		CachedSamplingInfo.ShaderPlatformMapping.QualityMapping[QualityLevel];
	for (const uint16 SamplingInfoIndex : Mapping)
	{
		if (!CachedSamplingInfo.TextureSamplingInfos.IsValidIndex(SamplingInfoIndex))
		{
			ensureMsgf(false, TEXT("Skipping a stale lilToon material streaming cache index %u."), SamplingInfoIndex);
			continue;
		}
		const FTextureSamplingInfo& SamplingInfo =
			CachedSamplingInfo.TextureSamplingInfos[SamplingInfoIndex];
		UTexture* Texture = SamplingInfo.Texture.Get();
		if (!Texture)
		{
			continue;
		}
		float TextureDensity = SamplingInfo.GetTextureDensity(UVChannelData);
		if (TextureDensity == 0.0f)
		{
			TextureDensity = UVChannelData.LocalUVDensities[0];
		}
		if (!FMath::IsFinite(TextureDensity))
		{
			ensureMsgf(false, TEXT("Skipping non-finite lilToon streaming density for %s."), *Texture->GetName());
			continue;
		}
		OutStreamableRenderAssets.Emplace(
			Texture,
			PrimitiveBounds,
			TextureDensity,
			PackedRelativeBox_Identity);
}
}
}
