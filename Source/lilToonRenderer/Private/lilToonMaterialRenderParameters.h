#pragma once

#include "CoreMinimal.h"
#include "RHIResources.h"
#include "ShaderParameterStruct.h"
#include "lilToonMaterialDefinition.h"

inline constexpr int32 GlilToonMaxAdditionalLightCount = 32;
inline constexpr int32 GlilToonMaxFurTouchCount = 4;

class FTexture;
class UTexture;

/**
 * Immutable, UObject-free texture binding captured while compiling a material.
 * The texture reference and sampler RHIs live inline in the compiled payload,
 * avoiding one heap allocation per material texture slot. The texture reference
 * follows streaming/reinit updates without dereferencing UTexture on the render
 * thread.
 */
struct LILTOONRENDERER_API FlilToonTextureRenderResource
{
	FlilToonTextureRenderResource() = default;
	explicit FlilToonTextureRenderResource(const UTexture* Texture);

	FlilToonTextureRenderResource& operator=(const UTexture* Texture);

	FRHITexture* GetTextureRHI() const
	{
		return TextureReferenceRHI.GetReference();
	}

	FRHISamplerState* GetSamplerStateRHI() const
	{
		return SamplerStateRHI.GetReference();
	}

	explicit operator bool() const
	{
		return TextureReferenceRHI.IsValid();
	}

private:
	FTextureRHIRef TextureReferenceRHI;
	FSamplerStateRHIRef SamplerStateRHI;
};

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonMaterialShaderParameters, LILTOONRENDERER_API)
#include "lilToonMaterialUniformParameters.inl"
END_GLOBAL_SHADER_PARAMETER_STRUCT()

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT_WITH_CONSTRUCTOR(
	FlilToonFurTouchRenderParameters,
	LILTOONRENDERER_API)
	SHADER_PARAMETER(uint32, Count)
	SHADER_PARAMETER_ARRAY(FVector4f, PositionAndAttenuation, [GlilToonMaxFurTouchCount])
	SHADER_PARAMETER_ARRAY(FVector4f, LightingChannelMask, [GlilToonMaxFurTouchCount])
END_GLOBAL_SHADER_PARAMETER_STRUCT()

static_assert(
	sizeof(FlilToonMaterialShaderParameters) >= 3u * 1024u &&
	sizeof(FlilToonMaterialShaderParameters) <= 4u * 1024u,
	"The shared lilToon material uniform buffer must remain within its 4 KiB budget.");

struct LILTOONRENDERER_API FlilToonMaterialTextureParameters
{
#define LILTOON_DECLARE_TEXTURE_Bool(Name)
#define LILTOON_DECLARE_TEXTURE_Scalar(Name)
#define LILTOON_DECLARE_TEXTURE_Vector(Name)
#define LILTOON_DECLARE_TEXTURE_Enum(Name)
#define LILTOON_DECLARE_TEXTURE_Texture(Name) FlilToonTextureRenderResource Name;
#define LILTOON_MATERIAL_PROPERTY(Group, Name, PropertyKind, PreviewKind, PreviewName) \
	LILTOON_DECLARE_TEXTURE_##PropertyKind(Name)
#include "lilToonMaterialSchema.inl"
#undef LILTOON_MATERIAL_PROPERTY
#undef LILTOON_DECLARE_TEXTURE_Texture
#undef LILTOON_DECLARE_TEXTURE_Enum
#undef LILTOON_DECLARE_TEXTURE_Vector
#undef LILTOON_DECLARE_TEXTURE_Scalar
#undef LILTOON_DECLARE_TEXTURE_Bool
};
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT_WITH_CONSTRUCTOR(
	FlilToonAdditionalLightRenderParameters,
	LILTOONRENDERER_API)
	SHADER_PARAMETER(uint32, Count)
	SHADER_PARAMETER_ARRAY(FVector4f, PositionAndType, [GlilToonMaxAdditionalLightCount])
	SHADER_PARAMETER_ARRAY(FVector4f, ColorAndInvRadius, [GlilToonMaxAdditionalLightCount])
	SHADER_PARAMETER_ARRAY(FVector4f, DirectionAndCone, [GlilToonMaxAdditionalLightCount])
	SHADER_PARAMETER_ARRAY(FVector4f, SpotAngles, [GlilToonMaxAdditionalLightCount])
	SHADER_PARAMETER_ARRAY(FVector4f, RectRightAndHalfWidth, [GlilToonMaxAdditionalLightCount])
	SHADER_PARAMETER_ARRAY(FVector4f, RectUpAndHalfHeight, [GlilToonMaxAdditionalLightCount])
	// X=lighting channels, Y=1 when the light casts the ScreenSpace / InlineRayTracing
	// scene shadow, Z/W=Rect barn door cosine and length.
	SHADER_PARAMETER_ARRAY(FVector4f, LightingChannelMask, [GlilToonMaxAdditionalLightCount])
END_GLOBAL_SHADER_PARAMETER_STRUCT()

struct LILTOONRENDERER_API FlilToonStencilRenderParameters
{
	uint8 Ref = 0u;
	uint8 ReadMask = 255u;
	uint8 WriteMask = 255u;
	ElilToonStencilCompare Compare = ElilToonStencilCompare::Always;
	ElilToonStencilOperation Pass = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation Fail = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation ZFail = ElilToonStencilOperation::Keep;
};

struct LILTOONRENDERER_API FlilToonBlendRenderParameters
{
	ElilToonRenderBlendFactor SrcBlend = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor DstBlend = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	ElilToonRenderBlendFactor SrcBlendAlpha = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor DstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	ElilToonRenderBlendOperation BlendOp = ElilToonRenderBlendOperation::Add;
	ElilToonRenderBlendOperation BlendOpAlpha = ElilToonRenderBlendOperation::Add;
};

struct LILTOONRENDERER_API FlilToonMaterialRenderParameters
{
	FlilToonMaterialShaderParameters Shader;
	FlilToonMaterialTextureParameters Textures;
	FlilToonStencilRenderParameters Stencil;
	FlilToonStencilRenderParameters PreStencil;
	FlilToonStencilRenderParameters OutlineStencil;
	FlilToonStencilRenderParameters FurStencil;
	FlilToonBlendRenderParameters Blend;
	FlilToonBlendRenderParameters PreBlend;
	FlilToonBlendRenderParameters OutlineBlend;
	FlilToonBlendRenderParameters FurBlend;
	ElilToonShaderProfile ShaderProfile = ElilToonShaderProfile::Full;
	ElilToonMaterialRenderPipeline RenderPipeline = ElilToonMaterialRenderPipeline::ProjectDefault;
	const FTexture* ReflectionCubeTextureOverride = nullptr;
	bool bAlphaToMask = false;
	bool bPreAlphaToMask = false;
	bool bOutlineAlphaToMask = false;
	bool bFurAlphaToMask = true;
	uint8 ColorMask = 15u;
	uint8 PreColorMask = 15u;
	uint8 OutlineColorMask = 15u;
	uint8 FurColorMask = 15u;
	// Main uses Shader.LightControls.x; the Outline and Fur processors write these there per draw.
	ElilToonAdditionalLightBlendMode OutlineAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Lighten;
	ElilToonAdditionalLightBlendMode FurAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Lighten;
	ElilToonCullMode PreCullMode = ElilToonCullMode::Back;
	bool bPreZWrite = true;
	ElilToonZTest PreZTest = ElilToonZTest::LessEqual;
	bool bPreZClip = true;
	float PreOffsetFactor = 0.0f;
	float PreOffsetUnits = 0.0f;
	// Fur pass render state. Only CPU code reads it (Fur mesh processor, early scene depth).
	ElilToonCullMode FurCullMode = ElilToonCullMode::Off;
	bool bFurZWrite = false;
	ElilToonZTest FurZTest = ElilToonZTest::LessEqual;
	bool bFurZClip = true;
	float FurOffsetFactor = 0.0f;
	float FurOffsetUnits = 0.0f;
	ElilToonTransparentPassMode TransparentPassMode = ElilToonTransparentPassMode::Normal;
	ElilToonTransparentSortMode TransparentSortMode = ElilToonTransparentSortMode::ByComponentBounds;
	int32 UnityRenderQueue = INDEX_NONE;
	int32 TransparentSortPriority = 0;
	float TransparentSortDistanceOffset = 0.0f;
	// Strength at which the material receives the ambient occlusion of the lilToon Post Process Volume. Only CPU code
	// reads it (the receive mask draw).
	float AmbientOcclusionReceive = 1.0f;

	static FlilToonMaterialRenderParameters FromMaterialDefinition(const FlilToonMaterialDefinition& Definition);
};
