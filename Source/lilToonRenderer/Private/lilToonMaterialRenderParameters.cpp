#include "lilToonMaterialRenderParameters.h"
#include "lilToonColor.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonMaterialShaderParameters, "lilToonMaterial");

#include "Engine/Texture.h"
#include "TextureResource.h"
#include "Rendering/StreamableTextureResource.h"

FlilToonTextureRenderResource::FlilToonTextureRenderResource(const UTexture* Texture)
{
	*this = Texture;
}

FlilToonTextureRenderResource& FlilToonTextureRenderResource::operator=(const UTexture* Texture)
{
	check(IsInGameThread());
	TextureReferenceRHI.SafeRelease();
	SamplerStateRHI.SafeRelease();
	if (Texture)
	{
		if (const FTextureResource* TextureResource = Texture->GetResource();
			TextureResource && Texture->TextureReference.TextureReferenceRHI)
		{
			TextureReferenceRHI = Texture->TextureReference.TextureReferenceRHI;
			SamplerStateRHI = TextureResource->SamplerStateRHI;
		}
	}
	return *this;
}

namespace
{
// D3D12 and Vulkan read these formats through an sRGB view when the texture is sRGB; other formats
// (G8, BC4, BC5, float formats) are read as stored whatever the flag says.
bool IslilToonSRGBViewFormat(const EPixelFormat Format)
{
	switch (Format)
	{
	case PF_B8G8R8A8:
	case PF_R8G8B8A8:
	case PF_DXT1:
	case PF_DXT3:
	case PF_DXT5:
	case PF_BC7:
	case PF_ETC2_RGB:
	case PF_ETC2_RGBA:
	case PF_ASTC_4x4:
	case PF_ASTC_6x6:
	case PF_ASTC_8x8:
	case PF_ASTC_10x10:
	case PF_ASTC_12x12:
		return true;
	default:
		return false;
	}
}

// Whether the shader reads this texture through an sRGB view. Without a streamable resource
// (render targets, a texture still building) the texture's own flag decides.
bool IslilToonTextureReadAsSRGB(const UTexture* Texture)
{
	if (!Texture || !Texture->SRGB)
	{
		return false;
	}
	const FTextureResource* Resource = Texture->GetResource();
	const FStreamableTextureResource* Streamable = Resource ? Resource->GetStreamableTextureResource() : nullptr;
	return Streamable ? IslilToonSRGBViewFormat(Streamable->GetPixelFormat()) : true;
}

FVector4f TolilToonVector4f(const FLinearColor& Color)
{
	return FVector4f(Color.R, Color.G, Color.B, Color.A);
}

FVector4f TolilToonMaterialColorVector4f(
	const FlilToonMaterialDefinition& Parameters,
	const FLinearColor& Color)
{
	// Color properties without [HDR] ([lilHDR] is only an inspector drawer). A
	// Linear Unity project uploads them through GammaToLinearSpace, including
	// its pow 2.2 branch above one, in every lilToon shader.
	return TolilToonVector4f(Parameters.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear
		? lilToon::Color::UnitySerializedToLinear(Color) : Color);
}

float BoolToFloat(const bool bValue)
{
	return bValue ? 1.0f : 0.0f;
}

float GetOutlineVertexColorModeValue(const FlilToonMaterialDefinition& Parameters)
{
	return static_cast<float>(
		FMath::Clamp(static_cast<int32>(Parameters.Outline.OutlineVertexR2Width), 0, 2));
}

FVector4f MakeDirectionAndCutoff(const FlilToonMaterialDefinition& Parameters)
{
	FVector3f Direction(
		Parameters.Lighting.MainLightDirection.R,
		Parameters.Lighting.MainLightDirection.G,
		Parameters.Lighting.MainLightDirection.B);

	if (!Direction.Normalize())
	{
		Direction = FVector3f(-0.35f, -0.45f, 0.82f).GetSafeNormal();
	}

	return FVector4f(Direction.X, Direction.Y, Direction.Z, Parameters.Main.AlphaCutoff);
}

FVector4f MakeMainLightColor(const FlilToonMaterialDefinition& Parameters)
{
	// _lilDirectionalLightStrength applies only under HDRP; the mesh pass scales this per draw.
	return TolilToonVector4f(Parameters.Lighting.MainLightColor);
}

uint8 ClampStencilValue(const int32 Value)
{
	return static_cast<uint8>(FMath::Clamp(Value, 0, 255));
}

FlilToonStencilRenderParameters MakeStencilRenderParameters(
	const int32 Ref,
	const int32 ReadMask,
	const int32 WriteMask,
	const ElilToonStencilCompare Compare,
	const ElilToonStencilOperation Pass,
	const ElilToonStencilOperation Fail,
	const ElilToonStencilOperation ZFail)
{
	FlilToonStencilRenderParameters Result;
	Result.Ref = ClampStencilValue(Ref);
	Result.ReadMask = ClampStencilValue(ReadMask);
	Result.WriteMask = ClampStencilValue(WriteMask);
	Result.Compare = Compare;
	Result.Pass = Pass;
	Result.Fail = Fail;
	Result.ZFail = ZFail;
	return Result;
}

FlilToonBlendRenderParameters MakeBlendRenderParameters(
	const ElilToonRenderBlendFactor SrcBlend,
	const ElilToonRenderBlendFactor DstBlend,
	const ElilToonRenderBlendFactor SrcBlendAlpha,
	const ElilToonRenderBlendFactor DstBlendAlpha,
	const ElilToonRenderBlendOperation BlendOp,
	const ElilToonRenderBlendOperation BlendOpAlpha)
{
	FlilToonBlendRenderParameters Result;
	Result.SrcBlend = SrcBlend;
	Result.DstBlend = DstBlend;
	Result.SrcBlendAlpha = SrcBlendAlpha;
	Result.DstBlendAlpha = DstBlendAlpha;
	Result.BlendOp = BlendOp;
	Result.BlendOpAlpha = BlendOpAlpha;
	return Result;
}
}

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(
	FlilToonAdditionalLightRenderParameters,
	"lilToonAdditionalLights");

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(
	FlilToonFurTouchRenderParameters,
	"lilToonFurTouch");

FlilToonAdditionalLightRenderParameters::FlilToonAdditionalLightRenderParameters()
	: Count(0)
{
	for (int32 LightIndex = 0; LightIndex < GlilToonMaxAdditionalLightCount; ++LightIndex)
	{
		PositionAndType[LightIndex] = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		ColorAndInvRadius[LightIndex] = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		DirectionAndCone[LightIndex] = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		SpotAngles[LightIndex] = FVector4f(-1.0f, 1.0f, 0.0f, 0.0f);
		RectRightAndHalfWidth[LightIndex] = FVector4f(0,0,0,0);
		RectUpAndHalfHeight[LightIndex] = FVector4f(0,0,0,0);
		LightingChannelMask[LightIndex] = FVector4f(1.0f, 0.0f, 0.0f, 0.0f);
	}
}

FlilToonFurTouchRenderParameters::FlilToonFurTouchRenderParameters()
	: Count(0u)
{
	for (int32 TouchIndex = 0; TouchIndex < GlilToonMaxFurTouchCount; ++TouchIndex)
	{
		PositionAndAttenuation[TouchIndex] = FVector4f::Zero();
		LightingChannelMask[TouchIndex] = FVector4f::Zero();
	}
}

FlilToonMaterialRenderParameters FlilToonMaterialRenderParameters::FromMaterialDefinition(
	const FlilToonMaterialDefinition& Parameters)
{
	FlilToonMaterialRenderParameters Result;
	Result.RenderPipeline = Parameters.Import.RenderPipeline;
	Result.ShaderProfile = Parameters.RenderState.BlendMode == ElilToonBlendMode::Gem
		? ElilToonShaderProfile::Full : Parameters.Import.ShaderProfile;

	Result.Shader.BaseColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Main.BaseColor);
	Result.Shader.MainTexHSVG = TolilToonVector4f(Parameters.Main.MainTexHSVG);
	Result.Shader.MainAdjustControls = FVector4f(
		Parameters.Main.MainGradationStrength,
		BoolToFloat(Parameters.Main.bMain2ndTexIsMSDF),
		BoolToFloat(Parameters.Main.bMain3rdTexIsMSDF),
		0.0f);
	Result.Shader.ShadowColor1 = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.ShadowColor1);
	Result.Shader.ShadowColor2 = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.ShadowColor2);
	Result.Shader.ShadowColor3 = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.ShadowColor3);
	Result.Shader.ShadowBorderColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.ShadowBorderColor);
	Result.Shader.BackfaceColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Main.BackfaceColor);
	Result.Shader.Main2ndColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Main.Main2ndColor);
	Result.Shader.Main3rdColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Main.Main3rdColor);
	Result.Shader.MatCapColor = TolilToonMaterialColorVector4f(Parameters, Parameters.MatCap.MatCapColor);
	Result.Shader.MatCap2ndColor = TolilToonMaterialColorVector4f(Parameters, Parameters.MatCap.MatCap2ndColor);
	Result.Shader.RimColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Rim.RimColor);
	Result.Shader.RimIndirColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Rim.RimIndirColor);
	Result.Shader.RimShadeColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.RimShadeColor);
	Result.Shader.BacklightColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.BacklightColor);
	Result.Shader.ReflectionColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Reflection.ReflectionColor);
	Result.Shader.ReflectionCubeColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Reflection.ReflectionCubeColor);
	Result.Shader.RefractionColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Reflection.RefractionColor);
	Result.Shader.GemEnvColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Reflection.GemEnvColor);
	Result.Shader.GemParticleColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Reflection.GemParticleColor);
	Result.Shader.FurVector = TolilToonVector4f(Parameters.Fur.FurVector);
	Result.Shader.FurRimColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Fur.FurRimColor);
	Result.Shader.GlitterColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Glitter.GlitterColor);
	Result.Shader.DissolveColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Dissolve.DissolveColor);
	Result.Shader.Main2ndDissolveColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Main.Main2ndDissolveColor);
	Result.Shader.Main3rdDissolveColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Main.Main3rdDissolveColor);
	Result.Shader.DistanceFadeColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.DistanceFadeColor);
	Result.Shader.DistanceFadeRimColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.DistanceFadeRimColor);
	// _EmissionColor and _Emission2ndColor are [HDR] in every lilToon shader, so
	// Unity uploads them unconverted.
	Result.Shader.EmissionColor = TolilToonVector4f(Parameters.Emission.EmissionColor);
	Result.Shader.Emission2ndColor = TolilToonVector4f(Parameters.Emission.Emission2ndColor);
	Result.Shader.OutlineColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Outline.OutlineColor);
	Result.Shader.OutlineLitColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Outline.OutlineLitColor);
	Result.Shader.FakeShadowColor = TolilToonMaterialColorVector4f(Parameters, Parameters.Lighting.FakeShadowColor);
	Result.Shader.FakeShadowVector = FVector4f(
		Parameters.Lighting.FakeShadowVector.R,
		Parameters.Lighting.FakeShadowVector.G,
		Parameters.Lighting.FakeShadowVector.B,
		Parameters.Lighting.bUseFakeShadow ? Parameters.Lighting.FakeShadowVector.A : 0.0f);
	Result.Shader.PreColor = TolilToonMaterialColorVector4f(Parameters, Parameters.RenderState.PreColor);
	Result.Shader.PreControls = FVector4f(
		Parameters.RenderState.PreCutoff,
		static_cast<float>(Parameters.RenderState.PreOutType),
		0.0f,
		static_cast<float>(Parameters.RenderState.TransparentPassMode));
	Result.Shader.MainLightColor = MakeMainLightColor(Parameters);
	Result.Shader.MainDirectLightColor = Result.Shader.MainLightColor;
	Result.Shader.MainDirectSHLightColor = FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
	Result.Shader.MainIndirectLightColor = FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
	Result.Shader.MainLightDirectionAndCutoff = MakeDirectionAndCutoff(Parameters);
	Result.Shader.LightDirectionOverride = TolilToonVector4f(Parameters.Lighting.LightDirectionOverride);
	Result.Shader.ShadowControls = FVector4f(
		Parameters.Lighting.ShadowBorder,
		Parameters.Lighting.ShadowBlur,
		Parameters.Lighting.bUseShadow ? Parameters.Lighting.ShadowStrength : 0.0f,
		Parameters.Main.AlphaCutoff);
	Result.Shader.ShadowControls2 = FVector4f(
		Parameters.Lighting.Shadow2ndBorder,
		Parameters.Lighting.Shadow2ndBlur,
		Parameters.Lighting.Shadow3rdBorder,
		Parameters.Lighting.Shadow3rdBlur);
	Result.Shader.FeatureControls0 = FVector4f(
		Parameters.MatCap.bUseMatCap ? Parameters.MatCap.MatCapBlend : 0.0f,
		Parameters.Rim.RimPower,
		BoolToFloat(Parameters.Rim.bUseRim),
		Parameters.Emission.bUseEmission ? Parameters.Emission.EmissionStrength : 0.0f);
	Result.Shader.FeatureControls1 = FVector4f(
		Parameters.Emission.bUseEmission2nd ? Parameters.Emission.Emission2ndStrength : 0.0f,
		Parameters.Outline.OutlineWidth,
		Parameters.Outline.OutlineZBias,
		Parameters.Lighting.ShadowCasterBias);
	Result.Shader.TessellationControls = FVector4f(
		Parameters.Tessellation.TessEdge,
		Parameters.Tessellation.TessStrength,
		Parameters.Tessellation.TessShrink,
		Parameters.Tessellation.TessFactorMax);
	Result.Shader.RimControls = FVector4f(
		Parameters.Rim.RimBorder,
		Parameters.Rim.RimBlur,
		Parameters.Rim.RimEnableLighting,
		Parameters.Rim.RimShadowMask);
	Result.Shader.RimControls2 = FVector4f(
		Parameters.Rim.RimNormalStrength,
		Parameters.Rim.RimMainStrength,
		BoolToFloat(Parameters.Rim.bRimBackfaceMask),
		Parameters.Rim.RimVRParallaxStrength);
	Result.Shader.RimControls3 = FVector4f(
		Parameters.Rim.RimDirStrength,
		Parameters.Rim.RimDirRange,
		Parameters.Rim.RimIndirRange,
		0.0f);
	Result.Shader.RimControls4 = FVector4f(
		Parameters.Rim.RimIndirBorder,
		Parameters.Rim.RimIndirBlur,
		BoolToFloat(Parameters.Rim.bRimApplyTransparency),
		0.0f);
	Result.Shader.RimShadeControls = FVector4f(
		BoolToFloat(Parameters.Lighting.bUseRimShade),
		Parameters.Lighting.RimShadeNormalStrength,
		Parameters.Lighting.RimShadeBorder,
		Parameters.Lighting.RimShadeBlur);
	Result.Shader.RimShadeControls2 = FVector4f(
		Parameters.Lighting.RimShadeFresnelPower,
		0.0f,
		0.0f,
		0.0f);
	Result.Shader.NormalControls = FVector4f(
		Parameters.Normal.NormalMapScale,
		static_cast<float>(Parameters.Normal.NormalMap2ndUVMode),
		Parameters.Normal.NormalMap2ndScale,
		0.0f);
	Result.Shader.BackfaceControls = FVector4f(
		BoolToFloat(Parameters.Main.bFlipBackfaceNormal),
		BoolToFloat(Parameters.Main.bShiftBackfaceUV),
		0.0f,
		0.0f);
	Result.Shader.MainLayerControls = FVector4f(
		static_cast<float>(Parameters.Main.Main2ndTexBlendMode),
		static_cast<float>(Parameters.Main.Main2ndTexAlphaMode),
		Parameters.Main.Main2ndEnableLighting,
		static_cast<float>(Parameters.Main.Main3rdTexBlendMode));
	Result.Shader.MainLayerControls2 = FVector4f(
		static_cast<float>(Parameters.Main.Main3rdTexAlphaMode),
		Parameters.Main.Main3rdEnableLighting,
		static_cast<float>(Parameters.Main.Main2ndTexUVMode),
		static_cast<float>(Parameters.Main.Main3rdTexUVMode));
	Result.Shader.MainLayerControls3 = FVector4f(
		static_cast<float>(Parameters.Main.Main2ndTexCullMode),
		static_cast<float>(Parameters.Main.Main3rdTexCullMode),
		Parameters.Main.Main2ndTexAngle,
		Parameters.Main.Main3rdTexAngle);
	Result.Shader.Main2ndDecalControls = FVector4f(
		BoolToFloat(Parameters.Main.bMain2ndTexIsDecal),
		BoolToFloat(Parameters.Main.bMain2ndTexIsLeftOnly),
		BoolToFloat(Parameters.Main.bMain2ndTexIsRightOnly),
		BoolToFloat(Parameters.Main.bMain2ndTexShouldCopy));
	Result.Shader.Main2ndDecalControls2 = FVector4f(
		BoolToFloat(Parameters.Main.bMain2ndTexShouldFlipMirror),
		BoolToFloat(Parameters.Main.bMain2ndTexShouldFlipCopy),
		0.0f,
		0.0f);
	Result.Shader.Main2ndDecalAnimation = TolilToonVector4f(Parameters.Main.Main2ndTexDecalAnimation);
	Result.Shader.Main2ndDecalSubParam = TolilToonVector4f(Parameters.Main.Main2ndTexDecalSubParam);
	Result.Shader.Main3rdDecalControls = FVector4f(
		BoolToFloat(Parameters.Main.bMain3rdTexIsDecal),
		BoolToFloat(Parameters.Main.bMain3rdTexIsLeftOnly),
		BoolToFloat(Parameters.Main.bMain3rdTexIsRightOnly),
		BoolToFloat(Parameters.Main.bMain3rdTexShouldCopy));
	Result.Shader.Main3rdDecalControls2 = FVector4f(
		BoolToFloat(Parameters.Main.bMain3rdTexShouldFlipMirror),
		BoolToFloat(Parameters.Main.bMain3rdTexShouldFlipCopy),
		0.0f,
		0.0f);
	Result.Shader.Main3rdDecalAnimation = TolilToonVector4f(Parameters.Main.Main3rdTexDecalAnimation);
	Result.Shader.Main3rdDecalSubParam = TolilToonVector4f(Parameters.Main.Main3rdTexDecalSubParam);
	Result.Shader.Main2ndDistanceFade = TolilToonVector4f(Parameters.Main.Main2ndDistanceFade);
	Result.Shader.Main3rdDistanceFade = TolilToonVector4f(Parameters.Main.Main3rdDistanceFade);
	Result.Shader.BlendModeControls = FVector4f(
		static_cast<float>(Parameters.MatCap.MatCapBlendMode),
		static_cast<float>(Parameters.Rim.RimBlendMode),
		static_cast<float>(Parameters.Emission.EmissionBlendMode),
		static_cast<float>(Parameters.Emission.Emission2ndBlendMode));
	Result.Shader.EmissionControls = FVector4f(
		Parameters.Emission.EmissionFluorescence,
		BoolToFloat(Parameters.Emission.bEmissionUseGrad),
		Parameters.Emission.EmissionGradSpeed,
		Parameters.Emission.EmissionMainStrength);
	Result.Shader.EmissionBlink = FVector4f(
		Parameters.Emission.EmissionBlinkStrength,
		BoolToFloat(Parameters.Emission.bEmissionBlinkSequence),
		Parameters.Emission.EmissionBlinkSpeed,
		Parameters.Emission.EmissionBlinkOffset);
	Result.Shader.Emission2ndControls = FVector4f(
		Parameters.Emission.Emission2ndFluorescence,
		BoolToFloat(Parameters.Emission.bEmission2ndUseGrad),
		Parameters.Emission.Emission2ndGradSpeed,
		Parameters.Emission.Emission2ndMainStrength);
	Result.Shader.Emission2ndBlink = FVector4f(
		Parameters.Emission.Emission2ndBlinkStrength,
		BoolToFloat(Parameters.Emission.bEmission2ndBlinkSequence),
		Parameters.Emission.Emission2ndBlinkSpeed,
		Parameters.Emission.Emission2ndBlinkOffset);
	Result.Shader.EmissionUVControls = FVector4f(
		static_cast<float>(Parameters.Emission.EmissionTexUVMode),
		static_cast<float>(Parameters.Emission.Emission2ndTexUVMode),
		Parameters.Emission.EmissionParallaxDepth,
		Parameters.Emission.Emission2ndParallaxDepth);
	Result.Shader.AudioLinkDefaultValue = TolilToonVector4f(Parameters.AudioLink.AudioLinkDefaultValue);
	Result.Shader.AudioLinkUVParams = TolilToonVector4f(Parameters.AudioLink.AudioLinkUVParams);
	Result.Shader.AudioLinkStart = TolilToonVector4f(Parameters.AudioLink.AudioLinkStart);
	Result.Shader.AudioLinkControls = FVector4f(
		BoolToFloat(Parameters.AudioLink.bUseAudioLink),
		static_cast<float>(Parameters.AudioLink.AudioLinkUVMode),
		BoolToFloat(Parameters.AudioLink.bAudioLink2Main2nd),
		BoolToFloat(Parameters.AudioLink.bAudioLink2Main3rd));
	Result.Shader.AudioLinkControls2 = FVector4f(
		BoolToFloat(Parameters.AudioLink.bAudioLink2Emission),
		BoolToFloat(Parameters.AudioLink.bAudioLink2Emission2nd),
		Parameters.AudioLink.AudioLink2EmissionGrad,
		Parameters.AudioLink.AudioLink2Emission2ndGrad);
	Result.Shader.AudioLinkControls3 = FVector4f(
		static_cast<float>(Parameters.AudioLink.AudioLinkMaskUVMode),
		Parameters.AudioLink.AudioLinkMask ? 1.0f : 0.0f,
		BoolToFloat(Parameters.AudioLink.bAudioLinkAsLocal),
		0.0f); // unused
	Result.Shader.AudioLinkControls4 = FVector4f(
		Parameters.AudioLink.AudioLinkTexture ? 1.0f : 0.0f,
		0.0f,
		0.0f,
		0.0f);
	Result.Shader.AudioLinkMaskST = TolilToonVector4f(Parameters.AudioLink.AudioLinkMask_ST);
	Result.Shader.AudioLinkMaskScrollRotate = TolilToonVector4f(Parameters.AudioLink.AudioLinkMask_ScrollRotate);
	Result.Shader.AudioLinkLocalMapParams = TolilToonVector4f(Parameters.AudioLink.AudioLinkLocalMapParams);
	Result.Shader.AudioLinkVertexControls = FVector4f(
		BoolToFloat(Parameters.AudioLink.bAudioLink2Vertex),
		static_cast<float>(Parameters.AudioLink.AudioLinkVertexUVMode),
		0.0f,
		0.0f);
	Result.Shader.AudioLinkVertexUVParams = TolilToonVector4f(Parameters.AudioLink.AudioLinkVertexUVParams);
	Result.Shader.AudioLinkVertexStart = TolilToonVector4f(Parameters.AudioLink.AudioLinkVertexStart);
	Result.Shader.AudioLinkVertexStrength = TolilToonVector4f(Parameters.AudioLink.AudioLinkVertexStrength);
	Result.Shader.BacklightControls = FVector4f(
		BoolToFloat(Parameters.Lighting.bUseBacklight),
		Parameters.Lighting.BacklightMainStrength,
		Parameters.Lighting.BacklightNormalStrength,
		Parameters.Lighting.BacklightBorder);
	Result.Shader.BacklightControls2 = FVector4f(
		Parameters.Lighting.BacklightBlur,
		Parameters.Lighting.BacklightDirectivity,
		Parameters.Lighting.BacklightViewStrength,
		BoolToFloat(Parameters.Lighting.bBacklightReceiveShadow));
	Result.Shader.BacklightControls3 = FVector4f(
		BoolToFloat(Parameters.Lighting.bBacklightBackfaceMask),
		0.0f,
		0.0f,
		0.0f);
	Result.Shader.MatCapControls = FVector4f(
		Parameters.MatCap.MatCapEnableLighting,
		Parameters.MatCap.MatCapShadowMask,
		Parameters.MatCap.MatCapMainStrength,
		BoolToFloat(Parameters.MatCap.bMatCapBackfaceMask));
	Result.Shader.MatCapControls2 = FVector4f(
		Parameters.MatCap.MatCapNormalStrength,
		BoolToFloat(Parameters.MatCap.bMatCapCustomNormal),
		Parameters.MatCap.MatCapBumpScale,
		BoolToFloat(Parameters.MatCap.bMatCapApplyTransparency));
	Result.Shader.MatCapProjection = FVector4f(
		Parameters.MatCap.MatCapBlendUV1.R,
		Parameters.MatCap.MatCapBlendUV1.G,
		BoolToFloat(Parameters.MatCap.bMatCapZRotCancel),
		BoolToFloat(Parameters.MatCap.bMatCapPerspective));
	Result.Shader.MatCapProjection2 = FVector4f(
		Parameters.MatCap.MatCapVRParallaxStrength,
		Parameters.MatCap.MatCapLod,
		Parameters.MatCap.MatCapBumpMap ? 1.0f : 0.0f,
		0.0f);
	Result.Shader.MatCap2ndControls = FVector4f(
		BoolToFloat(Parameters.MatCap.bUseMatCap2nd),
		Parameters.MatCap.MatCap2ndBlend,
		static_cast<float>(Parameters.MatCap.MatCap2ndBlendMode),
		Parameters.MatCap.MatCap2ndEnableLighting);
	Result.Shader.MatCap2ndControls2 = FVector4f(
		Parameters.MatCap.MatCap2ndShadowMask,
		Parameters.MatCap.MatCap2ndMainStrength,
		BoolToFloat(Parameters.MatCap.bMatCap2ndBackfaceMask),
		Parameters.MatCap.MatCap2ndNormalStrength);
	Result.Shader.MatCap2ndControls3 = FVector4f(
		BoolToFloat(Parameters.MatCap.bMatCap2ndApplyTransparency),
		Parameters.MatCap.MatCap2ndBumpMap ? 1.0f : 0.0f,
		0.0f,
		0.0f);
	Result.Shader.MatCap2ndProjection = FVector4f(
		Parameters.MatCap.MatCap2ndBlendUV1.R,
		Parameters.MatCap.MatCap2ndBlendUV1.G,
		BoolToFloat(Parameters.MatCap.bMatCap2ndZRotCancel),
		BoolToFloat(Parameters.MatCap.bMatCap2ndPerspective));
	Result.Shader.MatCap2ndProjection2 = FVector4f(
		Parameters.MatCap.MatCap2ndVRParallaxStrength,
		Parameters.MatCap.MatCap2ndLod,
		BoolToFloat(Parameters.MatCap.bMatCap2ndCustomNormal),
		Parameters.MatCap.MatCap2ndBumpScale);
	Result.Shader.AnisotropyControls = FVector4f(
		BoolToFloat(Parameters.Reflection.bUseAnisotropy),
		Parameters.Reflection.AnisotropyScale,
		BoolToFloat(Parameters.Reflection.bAnisotropy2Reflection),
		BoolToFloat(Parameters.Reflection.bAnisotropy2MatCap));
	Result.Shader.AnisotropyControls2 = FVector4f(
		BoolToFloat(Parameters.Reflection.bAnisotropy2MatCap2nd),
		Parameters.Reflection.AnisotropyShift,
		Parameters.Reflection.AnisotropyShiftNoiseScale,
		Parameters.Reflection.AnisotropySpecularStrength);
	Result.Shader.AnisotropyControls3 = FVector4f(
		Parameters.Reflection.AnisotropyTangentWidth,
		Parameters.Reflection.AnisotropyBitangentWidth,
		Parameters.Reflection.Anisotropy2ndTangentWidth,
		Parameters.Reflection.Anisotropy2ndBitangentWidth);
	Result.Shader.AnisotropyControls4 = FVector4f(
		Parameters.Reflection.Anisotropy2ndShift,
		Parameters.Reflection.Anisotropy2ndShiftNoiseScale,
		Parameters.Reflection.Anisotropy2ndSpecularStrength,
		0.0f);
	Result.Shader.ShadowLayerControls = FVector4f(
		Parameters.Lighting.Shadow2ndNormalStrength,
		Parameters.Lighting.Shadow2ndReceive,
		Parameters.Lighting.Shadow3rdNormalStrength,
		Parameters.Lighting.Shadow3rdReceive);
	Result.Shader.ShadowLayerControls2 = FVector4f(
		Parameters.Lighting.ShadowBorderRange,
		Parameters.Lighting.BackfaceForceShadow,
		BoolToFloat(Parameters.Lighting.bShadowPostAO),
		Parameters.Lighting.ShadowNormalStrength);
	Result.Shader.ShadowLayerControls3 = FVector4f(
		Parameters.Lighting.ShadowMainStrength,
		Parameters.Lighting.ShadowEnvStrength,
		static_cast<float>(Parameters.Lighting.ShadowColorType),
		0.0f);
	Result.Shader.ShadowMaskControls = FVector4f(
		static_cast<float>(Parameters.Lighting.ShadowMaskType),
		Parameters.Lighting.ShadowReceive,
		Parameters.Lighting.ShadowFlatBorder,
		Parameters.Lighting.ShadowFlatBlur);
	Result.Shader.ShadowMaskLODControls = FVector4f(
		Parameters.Lighting.ShadowStrengthMaskLOD,
		Parameters.Lighting.ShadowBlurMaskLOD,
		Parameters.Lighting.ShadowBorderMaskLOD,
		0.0f);
	Result.Shader.OutlineControls = FVector4f(
		Parameters.Outline.OutlineEnableLighting,
		Parameters.Outline.OutlineFixWidth,
		GetOutlineVertexColorModeValue(Parameters),
		Parameters.Outline.OutlineVectorScale);
	Result.Shader.OutlineControls2 = FVector4f(
		BoolToFloat(Parameters.Outline.bOutlineLitApplyTex),
		Parameters.Outline.OutlineLitScale,
		Parameters.Outline.OutlineLitOffset,
		BoolToFloat(Parameters.Outline.bOutlineLitShadowReceive));
	Result.Shader.OutlineControls3 = FVector4f(
		BoolToFloat(Parameters.Outline.bOutlineDeleteMesh),
		static_cast<float>(Parameters.Outline.OutlineVectorUVMode),
		BoolToFloat(Parameters.Outline.bUseOutline),
		static_cast<float>(Parameters.Outline.OutlineCullMode));
	Result.Shader.OutlineControls4 = FVector4f(
		static_cast<float>(Parameters.Outline.OutlineZTest),
		BoolToFloat(Parameters.Outline.bOutlineDisableInVR),
		0.0f,
		0.0f);
	Result.Shader.ParallaxControls = FVector4f(
		BoolToFloat(Parameters.Normal.bUseParallax),
		Parameters.Normal.Parallax,
		Parameters.Normal.ParallaxOffset,
		BoolToFloat(Parameters.Normal.bUsePOM));
	Result.Shader.ReflectionControls = FVector4f(
		BoolToFloat(Parameters.Reflection.bUseReflection),
		0.0f, // unused
		static_cast<float>(Parameters.Reflection.ReflectionBlendMode),
		Parameters.Reflection.ReflectionNormalStrength);
	Result.Shader.ReflectionControls2 = FVector4f(
		BoolToFloat(Parameters.Reflection.bApplyReflection),
		BoolToFloat(Parameters.Reflection.bReflectionCubeOverride),
		Parameters.Reflection.ReflectionCubeEnableLighting,
		0.0f);
	Result.Shader.GemControls = FVector4f(
		BoolToFloat(Parameters.RenderState.BlendMode == ElilToonBlendMode::Gem),
		Parameters.Reflection.GemChromaticAberration,
		Parameters.Reflection.GemEnvContrast,
		Parameters.Reflection.GemParticleLoop);
	// SceneShadowDepth currently projects directional lights (orthographic).
	const bool bMultiGem = Parameters.Import.GemShaderVariant == ElilToonGemShaderVariant::Multi;
	Result.Shader.GemPassControls = FVector4f(static_cast<float>(Parameters.Import.GemShaderVariant), 1.0f,
		BoolToFloat(!bMultiGem || Parameters.Normal.bUseBumpMap || Parameters.Normal.bUseBump2ndMap),
		0.0f);
	Result.Shader.GemControls2 = FVector4f(
		Parameters.Reflection.GemVRParallaxStrength,
		Parameters.Reflection.RefractionStrength,
		Parameters.Reflection.RefractionFresnelPower,
		BoolToFloat(Parameters.Reflection.bRefractionColorFromMain));
	const bool bUseFur =
		(Parameters.RenderState.BlendMode == ElilToonBlendMode::Fur ||
		 Parameters.RenderState.BlendMode == ElilToonBlendMode::FurCutout) &&
		(Parameters.RenderState.MaterialRole == ElilToonMaterialRole::Surface ||
		 Parameters.RenderState.MaterialRole == ElilToonMaterialRole::FurOnly);
	Result.Shader.FurControls = FVector4f(
		BoolToFloat(bUseFur),
		Parameters.Fur.FurVectorScale,
		Parameters.Fur.FurGravity,
		Parameters.Fur.FurAO);
	Result.Shader.FurControls2 = FVector4f(
		Parameters.Fur.FurLayerNum,
		Parameters.Fur.FurRootOffset,
		Parameters.Fur.FurCutoutLength,
		Parameters.Fur.FurRimFresnelPower);
	Result.Shader.FurControls3 = FVector4f(
		Parameters.Fur.FurRimAntiLight,
		0.0f,
		Parameters.Fur.FurRandomize,
		0.0f);
	Result.Shader.FurControls4 = FVector4f(
		BoolToFloat(Parameters.Fur.bVertexColor2FurVector),
		Parameters.Fur.FurTouchStrength,
		0.0f,
		0.0f);
	// Fur render state stays on the CPU. bFurAlphaToMask and FurColorMask are set below.
	Result.FurCullMode = Parameters.Fur.FurCullMode;
	Result.bFurZWrite = Parameters.Fur.bFurZWrite;
	Result.FurZTest = Parameters.Fur.FurZTest;
	Result.bFurZClip = Parameters.Fur.bFurZClip;
	Result.FurOffsetFactor = Parameters.Fur.FurOffsetFactor;
	Result.FurOffsetUnits = Parameters.Fur.FurOffsetUnits;
	Result.Shader.SpecularControls = FVector4f(
		BoolToFloat(Parameters.Reflection.bApplySpecular),
		BoolToFloat(Parameters.Reflection.bSpecularToon),
		Parameters.Reflection.SpecularNormalStrength,
		Parameters.Reflection.SpecularBorder);
	// Unity converts [Gamma] scalar properties (_Metallic, _Reflectance) when
	// uploading a Linear material.
	const bool bLinearSource = Parameters.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear;
	const FLinearColor GammaScalars = bLinearSource
		? lilToon::Color::UnitySerializedToLinear(FLinearColor(Parameters.Reflection.Metallic, Parameters.Reflection.Reflectance, 0, 1))
		: FLinearColor(Parameters.Reflection.Metallic, Parameters.Reflection.Reflectance, 0, 1);
	Result.Shader.SpecularControls2 = FVector4f(
		Parameters.Reflection.SpecularBlur,
		Parameters.Reflection.Smoothness,
		GammaScalars.R,
		GammaScalars.G);
	Result.Shader.SpecularControls3 = FVector4f(
		BoolToFloat(Parameters.Reflection.bApplySpecularFA),
		Parameters.Reflection.GSAAStrength,
		0.0f,
		0.0f);
	Result.Shader.GlitterControls = FVector4f(
		BoolToFloat(Parameters.Glitter.bUseGlitter),
		Parameters.Glitter.GlitterMainStrength,
		Parameters.Glitter.GlitterNormalStrength,
		Parameters.Glitter.GlitterScaleRandomize);
	Result.Shader.DistanceFade = TolilToonVector4f(Parameters.Lighting.DistanceFade);
	Result.Shader.DistanceFadeControls = FVector4f(
		0.0f, // unused
		static_cast<float>(Parameters.Lighting.DistanceFadeMode),
		Parameters.Lighting.DistanceFadeRimFresnelPower,
		0.0f);
	Result.Shader.GlitterParams1 = TolilToonVector4f(Parameters.Glitter.GlitterParams1);
	Result.Shader.GlitterParams2 = TolilToonVector4f(Parameters.Glitter.GlitterParams2);
	Result.Shader.GlitterControls2 = FVector4f(
		Parameters.Glitter.GlitterPostContrast,
		Parameters.Glitter.GlitterSensitivity,
		Parameters.Glitter.GlitterEnableLighting,
		Parameters.Glitter.GlitterShadowMask);
	Result.Shader.GlitterControls3 = FVector4f(
		BoolToFloat(Parameters.Glitter.bGlitterBackfaceMask),
		BoolToFloat(Parameters.Glitter.bGlitterApplyTransparency),
		BoolToFloat(Parameters.Glitter.bGlitterApplyShape),
		BoolToFloat(Parameters.Glitter.bGlitterAngleRandomize));
	Result.Shader.GlitterUVControls = FVector4f(
		static_cast<float>(Parameters.Glitter.GlitterUVMode),
		static_cast<float>(Parameters.Glitter.GlitterColorTexUVMode),
		Parameters.Glitter.GlitterVRParallaxStrength,
		0.0f);
	Result.Shader.DissolveControls = FVector4f(
		static_cast<float>(Parameters.Dissolve.DissolveMode),
		static_cast<float>(Parameters.Dissolve.DissolveShape),
		Parameters.Dissolve.DissolveThreshold,
		Parameters.Dissolve.DissolveBorder);
	Result.Shader.DissolvePosition = TolilToonVector4f(Parameters.Dissolve.DissolvePosition);
	Result.Shader.Main2ndDissolveControls = FVector4f(
		static_cast<float>(Parameters.Main.Main2ndDissolveMode),
		static_cast<float>(Parameters.Main.Main2ndDissolveShape),
		Parameters.Main.Main2ndDissolveThreshold,
		Parameters.Main.Main2ndDissolveBorder);
	Result.Shader.Main2ndDissolveControls2 = FVector4f(
		Parameters.Main.Main2ndDissolveMask ? 1.0f : 0.0f,
		Parameters.Main.Main2ndDissolveNoiseMask ? 1.0f : 0.0f,
		Parameters.Main.Main2ndDissolveNoiseStrength,
		0.0f);
	Result.Shader.Main2ndDissolvePosition = TolilToonVector4f(Parameters.Main.Main2ndDissolvePosition);
	Result.Shader.Main3rdDissolveControls = FVector4f(
		static_cast<float>(Parameters.Main.Main3rdDissolveMode),
		static_cast<float>(Parameters.Main.Main3rdDissolveShape),
		Parameters.Main.Main3rdDissolveThreshold,
		Parameters.Main.Main3rdDissolveBorder);
	Result.Shader.Main3rdDissolveControls2 = FVector4f(
		Parameters.Main.Main3rdDissolveMask ? 1.0f : 0.0f,
		Parameters.Main.Main3rdDissolveNoiseMask ? 1.0f : 0.0f,
		Parameters.Main.Main3rdDissolveNoiseStrength,
		0.0f);
	Result.Shader.Main3rdDissolvePosition = TolilToonVector4f(Parameters.Main.Main3rdDissolvePosition);
	const bool bHasIDMaskFlags =
		Parameters.Dissolve.bIDMask1 || Parameters.Dissolve.bIDMask2 || Parameters.Dissolve.bIDMask3 || Parameters.Dissolve.bIDMask4 ||
		Parameters.Dissolve.bIDMask5 || Parameters.Dissolve.bIDMask6 || Parameters.Dissolve.bIDMask7 || Parameters.Dissolve.bIDMask8;
	const bool bHasIDMaskPriorFlags =
		Parameters.Dissolve.bIDMaskPrior1 || Parameters.Dissolve.bIDMaskPrior2 || Parameters.Dissolve.bIDMaskPrior3 || Parameters.Dissolve.bIDMaskPrior4 ||
		Parameters.Dissolve.bIDMaskPrior5 || Parameters.Dissolve.bIDMaskPrior6 || Parameters.Dissolve.bIDMaskPrior7 || Parameters.Dissolve.bIDMaskPrior8;
	// Upstream compiles ID Mask out of LIL_LITE; the depth and caster shaders have no profile permutation.
	Result.Shader.IDMaskControls = FVector4f(
		BoolToFloat(Result.ShaderProfile != ElilToonShaderProfile::Lite &&
			(Parameters.Dissolve.bIDMaskCompile || bHasIDMaskFlags || bHasIDMaskPriorFlags)),
		static_cast<float>(Parameters.Dissolve.IDMaskFrom),
		BoolToFloat(Parameters.Dissolve.bIDMaskIsBitmap),
		BoolToFloat(Parameters.Dissolve.bIDMaskControlsDissolve));
	Result.Shader.IDMaskFlags0 = FVector4f(
		BoolToFloat(Parameters.Dissolve.bIDMask1),
		BoolToFloat(Parameters.Dissolve.bIDMask2),
		BoolToFloat(Parameters.Dissolve.bIDMask3),
		BoolToFloat(Parameters.Dissolve.bIDMask4));
	Result.Shader.IDMaskFlags1 = FVector4f(
		BoolToFloat(Parameters.Dissolve.bIDMask5),
		BoolToFloat(Parameters.Dissolve.bIDMask6),
		BoolToFloat(Parameters.Dissolve.bIDMask7),
		BoolToFloat(Parameters.Dissolve.bIDMask8));
	Result.Shader.IDMaskPriorFlags0 = FVector4f(
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior1),
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior2),
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior3),
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior4));
	Result.Shader.IDMaskPriorFlags1 = FVector4f(
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior5),
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior6),
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior7),
		BoolToFloat(Parameters.Dissolve.bIDMaskPrior8));
	Result.Shader.IDMaskIndices0 = FVector4f(
		static_cast<float>(Parameters.Dissolve.IDMaskIndex1),
		static_cast<float>(Parameters.Dissolve.IDMaskIndex2),
		static_cast<float>(Parameters.Dissolve.IDMaskIndex3),
		static_cast<float>(Parameters.Dissolve.IDMaskIndex4));
	Result.Shader.IDMaskIndices1 = FVector4f(
		static_cast<float>(Parameters.Dissolve.IDMaskIndex5),
		static_cast<float>(Parameters.Dissolve.IDMaskIndex6),
		static_cast<float>(Parameters.Dissolve.IDMaskIndex7),
		static_cast<float>(Parameters.Dissolve.IDMaskIndex8));
	Result.Shader.AlphaMaskControls = FVector4f(
		static_cast<float>(Parameters.Main.AlphaMaskMode),
		Parameters.Main.AlphaMaskScale,
		Parameters.Main.AlphaMaskValue,
		Parameters.Main.AlphaBoostFA);
	Result.Shader.UDIMDiscardControls = FVector4f(
		BoolToFloat(Parameters.Main.bUseUDIMDiscard),
		static_cast<float>(Parameters.Main.UDIMDiscardMode),
		static_cast<float>(Parameters.Main.UDIMDiscardUVMode),
		0.0f);
	Result.Shader.UDIMDiscardRow0 = TolilToonVector4f(Parameters.Main.UDIMDiscardRow0);
	Result.Shader.UDIMDiscardRow1 = TolilToonVector4f(Parameters.Main.UDIMDiscardRow1);
	Result.Shader.UDIMDiscardRow2 = TolilToonVector4f(Parameters.Main.UDIMDiscardRow2);
	Result.Shader.UDIMDiscardRow3 = TolilToonVector4f(Parameters.Main.UDIMDiscardRow3);
	Result.Shader.DitherControls = FVector4f(
		BoolToFloat(Parameters.Main.bUseDither),
		Parameters.Main.DitherMaxValue,
		Parameters.Main.DitherTex ? 1.0f : 0.0f,
		0.0f);
	Result.Shader.RenderStateControls = FVector4f(
		static_cast<float>(Parameters.RenderState.BlendMode),
		static_cast<float>(Parameters.RenderState.CullMode),
		Parameters.RenderState.bZWrite ? 1.0f : 0.0f,
		static_cast<float>(Parameters.RenderState.ZTest));
	Result.Shader.RenderStateControls2 = FVector4f(
		BoolToFloat(Parameters.RenderState.bUseClippingCanceller),
		BoolToFloat(Parameters.RenderState.bZClip),
		BoolToFloat(Parameters.Outline.bOutlineZClip),
		BoolToFloat(Parameters.Outline.bOutlineZWrite));
	Result.Shader.RenderStateControls3 = FVector4f(
		Parameters.RenderState.OffsetFactor,
		Parameters.RenderState.OffsetUnits,
		Parameters.Outline.OutlineOffsetFactor,
		Parameters.Outline.OutlineOffsetUnits);
	Result.Shader.RenderStateControls4 = FVector4f(
		Parameters.Main.SubpassCutoff,
		static_cast<float>(FMath::Clamp(Parameters.RenderState.ColorMask, 0, 15)),
		static_cast<float>(FMath::Clamp(Parameters.Outline.OutlineColorMask, 0, 15)),
		Parameters.RenderState.SrcBlend == ElilToonRenderBlendFactor::One ? 1.0f : 0.0f);
	// y, z and w are unused.
	Result.Shader.SourceColorSpaceControls = FVector4f(
		Parameters.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f,
		0.0f,
		0.0f,
		0.0f);
	Result.Shader.LightControls = FVector4f(
		static_cast<float>(Parameters.Lighting.AdditionalLightBlendMode),
		0.0f,
		Parameters.Lighting.LightMinLimit,
		Parameters.Lighting.LightMaxLimit);
	Result.Shader.LightControls2 = FVector4f(
		Parameters.Lighting.AsUnlit,
		Parameters.Lighting.MonochromeLighting,
		Parameters.Lighting.BeforeExposureLimit,
		Parameters.Lighting.VertexLightStrength);
	Result.Shader.LightControls3 = FVector4f(
		Parameters.Lighting.AAStrength,
		Parameters.Lighting.DirectionalLightStrength,
		Parameters.Lighting.EnvRimBorder,
		Parameters.Lighting.EnvRimBlur);
	Result.Shader.DebugControls = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	Result.bAlphaToMask = Parameters.RenderState.bAlphaToMask;
	Result.bPreAlphaToMask = Parameters.RenderState.bPreAlphaToMask;
	Result.bOutlineAlphaToMask = Parameters.Outline.bOutlineAlphaToMask;
	Result.bFurAlphaToMask = Parameters.Fur.bFurAlphaToMask;
	Result.ColorMask = static_cast<uint8>(FMath::Clamp(Parameters.RenderState.ColorMask, 0, 15));
	Result.PreColorMask = static_cast<uint8>(FMath::Clamp(Parameters.RenderState.PreColorMask, 0, 15));
	Result.OutlineColorMask = static_cast<uint8>(FMath::Clamp(Parameters.Outline.OutlineColorMask, 0, 15));
	Result.FurColorMask = static_cast<uint8>(FMath::Clamp(Parameters.Fur.FurColorMask, 0, 15));
	Result.OutlineAdditionalLightBlendMode = Parameters.Outline.OutlineAdditionalLightBlendMode;
	Result.FurAdditionalLightBlendMode = Parameters.Fur.FurAdditionalLightBlendMode;
	Result.PreCullMode = Parameters.RenderState.PreCullMode;
	Result.bPreZWrite = Parameters.RenderState.bPreZWrite;
	Result.PreZTest = Parameters.RenderState.PreZTest;
	Result.bPreZClip = Parameters.RenderState.bPreZClip;
	Result.PreOffsetFactor = Parameters.RenderState.PreOffsetFactor;
	Result.PreOffsetUnits = Parameters.RenderState.PreOffsetUnits;
	Result.TransparentPassMode = Parameters.RenderState.TransparentPassMode;
	Result.TransparentSortMode = Parameters.RenderState.TransparentSortMode;
	Result.UnityRenderQueue = FMath::Clamp(Parameters.Import.UnityRenderQueue, -1, 5000);
	Result.TransparentSortPriority = FMath::Clamp(Parameters.RenderState.TransparentSortPriority, static_cast<int32>(MIN_int16), static_cast<int32>(MAX_int16));
	Result.TransparentSortDistanceOffset = Parameters.RenderState.TransparentSortDistanceOffset;
	Result.AmbientOcclusionReceive = FMath::IsFinite(Parameters.RenderState.AmbientOcclusionReceive)
		? FMath::Clamp(Parameters.RenderState.AmbientOcclusionReceive, 0.0f, 1.0f) : 1.0f;
	Result.Blend = MakeBlendRenderParameters(
		Parameters.RenderState.SrcBlend,
		Parameters.RenderState.DstBlend,
		Parameters.RenderState.SrcBlendAlpha,
		Parameters.RenderState.DstBlendAlpha,
		Parameters.RenderState.BlendOp,
		Parameters.RenderState.BlendOpAlpha);
	Result.PreBlend = MakeBlendRenderParameters(
		Parameters.RenderState.PreSrcBlend,
		Parameters.RenderState.PreDstBlend,
		Parameters.RenderState.PreSrcBlendAlpha,
		Parameters.RenderState.PreDstBlendAlpha,
		Parameters.RenderState.PreBlendOp,
		Parameters.RenderState.PreBlendOpAlpha);
	Result.OutlineBlend = MakeBlendRenderParameters(
		Parameters.Outline.OutlineSrcBlend,
		Parameters.Outline.OutlineDstBlend,
		Parameters.Outline.OutlineSrcBlendAlpha,
		Parameters.Outline.OutlineDstBlendAlpha,
		Parameters.Outline.OutlineBlendOp,
		Parameters.Outline.OutlineBlendOpAlpha);
	Result.FurBlend = MakeBlendRenderParameters(
		Parameters.Fur.FurSrcBlend,
		Parameters.Fur.FurDstBlend,
		Parameters.Fur.FurSrcBlendAlpha,
		Parameters.Fur.FurDstBlendAlpha,
		Parameters.Fur.FurBlendOp,
		Parameters.Fur.FurBlendOpAlpha);
	Result.Stencil = MakeStencilRenderParameters(
		Parameters.RenderState.StencilRef,
		Parameters.RenderState.StencilReadMask,
		Parameters.RenderState.StencilWriteMask,
		Parameters.RenderState.StencilComp,
		Parameters.RenderState.StencilPass,
		Parameters.RenderState.StencilFail,
		Parameters.RenderState.StencilZFail);
	Result.PreStencil = MakeStencilRenderParameters(
		Parameters.RenderState.PreStencilRef,
		Parameters.RenderState.PreStencilReadMask,
		Parameters.RenderState.PreStencilWriteMask,
		Parameters.RenderState.PreStencilComp,
		Parameters.RenderState.PreStencilPass,
		Parameters.RenderState.PreStencilFail,
		Parameters.RenderState.PreStencilZFail);
	Result.OutlineStencil = MakeStencilRenderParameters(
		Parameters.Outline.OutlineStencilRef,
		Parameters.Outline.OutlineStencilReadMask,
		Parameters.Outline.OutlineStencilWriteMask,
		Parameters.Outline.OutlineStencilComp,
		Parameters.Outline.OutlineStencilPass,
		Parameters.Outline.OutlineStencilFail,
		Parameters.Outline.OutlineStencilZFail);
	Result.FurStencil = MakeStencilRenderParameters(
		Parameters.Fur.FurStencilRef,
		Parameters.Fur.FurStencilReadMask,
		Parameters.Fur.FurStencilWriteMask,
		Parameters.Fur.FurStencilComp,
		Parameters.Fur.FurStencilPass,
		Parameters.Fur.FurStencilFail,
		Parameters.Fur.FurStencilZFail);
	Result.Shader.MainTexST = TolilToonVector4f(Parameters.Main.MainTex_ST);
	Result.Shader.MainTexScrollRotate = TolilToonVector4f(Parameters.Main.MainTex_ScrollRotate);
	Result.Shader.Main2ndTexST = TolilToonVector4f(Parameters.Main.Main2ndTex_ST);
	Result.Shader.Main2ndTexScrollRotate = TolilToonVector4f(Parameters.Main.Main2ndTex_ScrollRotate);
	Result.Shader.Main3rdTexST = TolilToonVector4f(Parameters.Main.Main3rdTex_ST);
	Result.Shader.Main3rdTexScrollRotate = TolilToonVector4f(Parameters.Main.Main3rdTex_ScrollRotate);
	Result.Shader.ShadowAOShift = TolilToonVector4f(Parameters.Lighting.ShadowAOShift);
	Result.Shader.ShadowAOShift2 = TolilToonVector4f(Parameters.Lighting.ShadowAOShift2);
	Result.Shader.NormalMapST = TolilToonVector4f(Parameters.Normal.NormalMap_ST);
	Result.Shader.NormalMap2ndST = TolilToonVector4f(Parameters.Normal.NormalMap2nd_ST);
	Result.Shader.NormalMap2ndScaleMaskST = TolilToonVector4f(Parameters.Normal.NormalMap2ndScaleMask_ST);
	Result.Shader.MatCapTexST = TolilToonVector4f(Parameters.MatCap.MatCapTex_ST);
	Result.Shader.MatCapBlendMaskST = TolilToonVector4f(Parameters.MatCap.MatCapBlendMask_ST);
	Result.Shader.MatCapBumpMapST = TolilToonVector4f(Parameters.MatCap.MatCapBumpMap_ST);
	Result.Shader.MatCap2ndTexST = TolilToonVector4f(Parameters.MatCap.MatCap2ndTex_ST);
	Result.Shader.MatCap2ndBlendMaskST = TolilToonVector4f(Parameters.MatCap.MatCap2ndBlendMask_ST);
	Result.Shader.MatCap2ndBumpMapST = TolilToonVector4f(Parameters.MatCap.MatCap2ndBumpMap_ST);
	Result.Shader.AnisotropyTangentMapST = TolilToonVector4f(Parameters.Reflection.AnisotropyTangentMap_ST);
	Result.Shader.AnisotropyScaleMaskST = TolilToonVector4f(Parameters.Reflection.AnisotropyScaleMask_ST);
	Result.Shader.AnisotropyShiftNoiseMaskST = TolilToonVector4f(Parameters.Reflection.AnisotropyShiftNoiseMask_ST);
	Result.Shader.RimColorTexST = TolilToonVector4f(Parameters.Rim.RimColorTex_ST);
	Result.Shader.BacklightColorTexST = TolilToonVector4f(Parameters.Lighting.BacklightColorTex_ST);
	Result.Shader.ReflectionColorTexST = TolilToonVector4f(Parameters.Reflection.ReflectionColorTex_ST);
	Result.Shader.SmoothnessTexST = TolilToonVector4f(Parameters.Reflection.SmoothnessTex_ST);
	Result.Shader.MetallicGlossMapST = TolilToonVector4f(Parameters.Reflection.MetallicGlossMap_ST);
	Result.Shader.GlitterColorTexST = TolilToonVector4f(Parameters.Glitter.GlitterColorTex_ST);
	Result.Shader.GlitterShapeTexST = TolilToonVector4f(Parameters.Glitter.GlitterShapeTex_ST);
	Result.Shader.GlitterAtras = TolilToonVector4f(Parameters.Glitter.GlitterAtras);
	Result.Shader.FurNoiseMaskST = TolilToonVector4f(Parameters.Fur.FurNoiseMask_ST);
	Result.Shader.DissolveMaskST = TolilToonVector4f(Parameters.Dissolve.DissolveMask_ST);
	Result.Shader.DissolveNoiseMaskST = TolilToonVector4f(Parameters.Dissolve.DissolveNoiseMask_ST);
	Result.Shader.DissolveNoiseMaskScrollRotate = TolilToonVector4f(Parameters.Dissolve.DissolveNoiseMask_ScrollRotate);
	Result.Shader.Main2ndDissolveMaskST = TolilToonVector4f(Parameters.Main.Main2ndDissolveMask_ST);
	Result.Shader.Main2ndDissolveNoiseMaskST = TolilToonVector4f(Parameters.Main.Main2ndDissolveNoiseMask_ST);
	Result.Shader.Main2ndDissolveNoiseMaskScrollRotate = TolilToonVector4f(Parameters.Main.Main2ndDissolveNoiseMask_ScrollRotate);
	Result.Shader.Main3rdDissolveMaskST = TolilToonVector4f(Parameters.Main.Main3rdDissolveMask_ST);
	Result.Shader.Main3rdDissolveNoiseMaskST = TolilToonVector4f(Parameters.Main.Main3rdDissolveNoiseMask_ST);
	Result.Shader.Main3rdDissolveNoiseMaskScrollRotate = TolilToonVector4f(Parameters.Main.Main3rdDissolveNoiseMask_ScrollRotate);
	Result.Shader.AlphaMaskST = TolilToonVector4f(Parameters.Main.AlphaMask_ST);
	Result.Shader.EmissionTexST = TolilToonVector4f(Parameters.Emission.EmissionTex_ST);
	Result.Shader.EmissionTexScrollRotate = TolilToonVector4f(Parameters.Emission.EmissionTex_ScrollRotate);
	Result.Shader.EmissionBlendMaskST = TolilToonVector4f(Parameters.Emission.EmissionBlendMask_ST);
	Result.Shader.EmissionBlendMaskScrollRotate = TolilToonVector4f(Parameters.Emission.EmissionBlendMask_ScrollRotate);
	Result.Shader.Emission2ndTexST = TolilToonVector4f(Parameters.Emission.Emission2ndTex_ST);
	Result.Shader.Emission2ndTexScrollRotate = TolilToonVector4f(Parameters.Emission.Emission2ndTex_ScrollRotate);
	Result.Shader.Emission2ndBlendMaskST = TolilToonVector4f(Parameters.Emission.Emission2ndBlendMask_ST);
	Result.Shader.Emission2ndBlendMaskScrollRotate = TolilToonVector4f(Parameters.Emission.Emission2ndBlendMask_ScrollRotate);
	Result.Shader.OutlineColorTexST = TolilToonVector4f(Parameters.Outline.OutlineColorTex_ST);
	Result.Shader.OutlineColorTexScrollRotate = TolilToonVector4f(Parameters.Outline.OutlineColorTex_ScrollRotate);
	Result.Shader.OutlineTexHSVG = TolilToonVector4f(Parameters.Outline.OutlineTexHSVG);
	Result.Shader.TextureFeatureFlags = FVector4f(
		(Parameters.Normal.bUseBumpMap && Parameters.Normal.NormalMap) ? 1.0f : 0.0f,
		BoolToFloat(Parameters.MatCap.bUseMatCap),
		0.0f, // unused
		BoolToFloat(Parameters.Emission.bUseEmission));
	Result.Shader.TextureFeatureFlags2 = FVector4f(
		BoolToFloat(Parameters.Main.bUseMain2ndTex),
		BoolToFloat(Parameters.Main.bUseMain3rdTex),
		Parameters.Outline.OutlineWidthMask ? 1.0f : 0.0f,
		Parameters.Outline.OutlineColorTex ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags3 = FVector4f(
		(Parameters.Normal.bUseBump2ndMap && Parameters.Normal.NormalMap2nd) ? 1.0f : 0.0f,
		BoolToFloat(Parameters.Emission.bUseEmission2nd),
		Parameters.Lighting.Shadow2ndColorTex ? 1.0f : 0.0f,
		Parameters.Lighting.Shadow3rdColorTex ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags4 = FVector4f(
		Parameters.Main.Main2ndBlendMask ? 1.0f : 0.0f,
		Parameters.Main.Main3rdBlendMask ? 1.0f : 0.0f,
		Parameters.Lighting.BacklightColorTex ? 1.0f : 0.0f,
		Parameters.MatCap.bUseMatCap2nd ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags5 = FVector4f(
		Parameters.MatCap.MatCap2ndBlendMask ? 1.0f : 0.0f,
		Parameters.Emission.EmissionBlendMask ? 1.0f : 0.0f,
		Parameters.Emission.EmissionGradTex ? 1.0f : 0.0f,
		Parameters.Emission.Emission2ndBlendMask ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags6 = FVector4f(
		Parameters.Emission.Emission2ndGradTex ? 1.0f : 0.0f,
		Parameters.Outline.OutlineVectorTex ? 1.0f : 0.0f,
		Parameters.Normal.ParallaxMap ? 1.0f : 0.0f,
		BoolToFloat(Parameters.Reflection.bReflectionApplyTransparency));
	Result.Shader.TextureFeatureFlags7 = FVector4f(
		Parameters.Reflection.ReflectionColorTex ? 1.0f : 0.0f,
		Parameters.Reflection.ReflectionCubeTex ? 1.0f : 0.0f,
		Parameters.Glitter.GlitterColorTex ? 1.0f : 0.0f,
		Parameters.Glitter.GlitterShapeTex ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags8 = FVector4f(
		Parameters.Dissolve.DissolveMask ? 1.0f : 0.0f,
		Parameters.Dissolve.DissolveNoiseMask ? 1.0f : 0.0f,
		Parameters.Dissolve.DissolveNoiseStrength,
		Parameters.Main.AlphaMask ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags9 = FVector4f(
		Parameters.Main.MainGradationStrength > 0.0f ? 1.0f : 0.0f,
		Parameters.Main.MainColorAdjustMask ? 1.0f : 0.0f,
		Parameters.MatCap.MatCapBlendMask ? 1.0f : 0.0f,
		Parameters.Rim.RimColorTex ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags10 = FVector4f(
		Parameters.Reflection.AnisotropyTangentMap ? 1.0f : 0.0f,
		Parameters.Reflection.AnisotropyScaleMask ? 1.0f : 0.0f,
		Parameters.Reflection.AnisotropyShiftNoiseMask ? 1.0f : 0.0f,
		Parameters.Lighting.ShadowColorTex ? 1.0f : 0.0f);
	Result.Shader.TextureFeatureFlags11 = FVector4f(
		Parameters.Fur.FurNoiseMask ? 1.0f : 0.0f,
		Parameters.Fur.FurMask ? 1.0f : 0.0f,
		Parameters.Fur.FurLengthMask ? 1.0f : 0.0f,
		Parameters.Fur.FurVectorTex ? 1.0f : 0.0f);

#define LILTOON_BIND_TEXTURE_Bool(Group, Name)
#define LILTOON_BIND_TEXTURE_Scalar(Group, Name)
#define LILTOON_BIND_TEXTURE_Vector(Group, Name)
#define LILTOON_BIND_TEXTURE_Enum(Group, Name)
#define LILTOON_BIND_TEXTURE_Texture(Group, Name) Result.Textures.Name = Parameters.Group.Name;
#define LILTOON_MATERIAL_PROPERTY(Group, Name, PropertyKind, PreviewKind, PreviewName) \
	LILTOON_BIND_TEXTURE_##PropertyKind(Group, Name)
#include "lilToonMaterialSchema.inl"
#undef LILTOON_MATERIAL_PROPERTY
#undef LILTOON_BIND_TEXTURE_Texture
#undef LILTOON_BIND_TEXTURE_Enum
#undef LILTOON_BIND_TEXTURE_Vector
#undef LILTOON_BIND_TEXTURE_Scalar
#undef LILTOON_BIND_TEXTURE_Bool

	// Bit N is set when the texture of schema texture slot N is read through an sRGB view. A source
	// Unity project in Gamma reads every texture as stored, so the shader re-encodes those slots
	// (LIL_TEXTURE_SLOT_* in lilToonMaterialUniform.ush follows the same order).
	uint32 TextureSRGBMask[2] = { 0u, 0u };
	int32 TextureSlot = 0;
#define LILTOON_SRGB_TEXTURE_Bool(Group, Name)
#define LILTOON_SRGB_TEXTURE_Scalar(Group, Name)
#define LILTOON_SRGB_TEXTURE_Vector(Group, Name)
#define LILTOON_SRGB_TEXTURE_Enum(Group, Name)
#define LILTOON_SRGB_TEXTURE_Texture(Group, Name) \
	if (IslilToonTextureReadAsSRGB(Parameters.Group.Name)) \
	{ \
		TextureSRGBMask[TextureSlot / 32] |= 1u << (TextureSlot % 32); \
	} \
	++TextureSlot;
#define LILTOON_MATERIAL_PROPERTY(Group, Name, PropertyKind, PreviewKind, PreviewName) \
	LILTOON_SRGB_TEXTURE_##PropertyKind(Group, Name)
#include "lilToonMaterialSchema.inl"
#undef LILTOON_MATERIAL_PROPERTY
#undef LILTOON_SRGB_TEXTURE_Texture
#undef LILTOON_SRGB_TEXTURE_Enum
#undef LILTOON_SRGB_TEXTURE_Vector
#undef LILTOON_SRGB_TEXTURE_Scalar
#undef LILTOON_SRGB_TEXTURE_Bool
	check(TextureSlot <= 64);
	Result.Shader.TextureSRGBMask0 = TextureSRGBMask[0];
	Result.Shader.TextureSRGBMask1 = TextureSRGBMask[1];

	return Result;
}
