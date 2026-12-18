#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonDepthShaders.h"
#include "lilToonBaseShaders.h"
#include "lilToonFakeShadowShaders.h"
#include "lilToonFurShaders.h"
#include "lilToonOutlineShaders.h"
#include "lilToonRenderPassesInternal.h"
#include "lilToonAudioLinkWorldSubsystem.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "ScenePrivate.h"

void SetlilToonOriginalFamilyDefines(ElilToonShaderFamily ShaderFamily, FShaderCompilerEnvironment& OutEnvironment)
{
	// lilToon origin: lts.shader / lts_gem.shader / lts_ref.shader / lts_ref_blur.shader family defines.
	OutEnvironment.SetDefine(TEXT("LIL_GEM"), ShaderFamily == ElilToonShaderFamily::Gem ? 1u : 0u);
	OutEnvironment.SetDefine(TEXT("LIL_REFRACTION"), (ShaderFamily == ElilToonShaderFamily::Refraction || ShaderFamily == ElilToonShaderFamily::RefractionBlur) ? 1u : 0u);
	OutEnvironment.SetDefine(TEXT("LIL_REFRACTION_BLUR2"), ShaderFamily == ElilToonShaderFamily::RefractionBlur ? 1u : 0u);
}

bool Is_lilToon_InlineRayTracingSceneShadowPermutationSupported(EShaderPlatform Platform)
{
#if RHI_RAYTRACING
	return lilToon::Platform::AllowsRayTracing(Platform) && IsRayTracingEnabledForProject(Platform) &&
		RHISupportsRayTracing(Platform) &&
		RHISupportsInlineRayTracing(Platform);
#else
	return false;
#endif
}

ElilToonShaderFamily GetlilToonShaderFamily(const FlilToonMaterialRenderParameters& RenderParameters)
{
	const ElilToonBlendMode BlendMode = static_cast<ElilToonBlendMode>(FMath::RoundToInt(RenderParameters.Shader.RenderStateControls.X));
	if (BlendMode == ElilToonBlendMode::Gem)
	{
		return ElilToonShaderFamily::Gem;
	}
	if (BlendMode == ElilToonBlendMode::RefractionBlur)
	{
		return ElilToonShaderFamily::RefractionBlur;
	}
	if (BlendMode == ElilToonBlendMode::Refraction)
	{
		return ElilToonShaderFamily::Refraction;
	}
	return ElilToonShaderFamily::Normal;
}

namespace
{
FlilToonTextureBinding MakelilToonTextureBinding(const FTexture* Texture)
{
	return Texture
		? FlilToonTextureBinding{ Texture->TextureRHI.GetReference(), Texture->SamplerStateRHI.GetReference() }
		: FlilToonTextureBinding{};
}
}

FlilToonTextureBinding GetlilToonMainTextureResource(const FlilToonTextureRenderResource& Texture)
{
	FlilToonTextureBinding Binding = GetlilToonTextureResource(Texture, GWhiteTexture);
	if (!Texture.GetTextureRHI())
	{
		Binding.SamplerStateRHI = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
	}
	return Binding;
}

FlilToonTextureBinding GetlilToonTextureResource(
	const FlilToonTextureRenderResource& Texture,
	const FTexture* FallbackTexture)
{
	if (Texture.GetTextureRHI())
	{
		return FlilToonTextureBinding{ Texture.GetTextureRHI(), Texture.GetSamplerStateRHI() };
	}

	return MakelilToonTextureBinding(FallbackTexture);
}

FlilToonTextureBinding GetlilToonTextureResource(
	const FTexture* Texture,
	const FTexture* FallbackTexture)
{
	return MakelilToonTextureBinding(Texture && Texture->TextureRHI ? Texture : FallbackTexture);
}

FRHISamplerState* GetlilToonSamplerState(
	const FlilToonTextureBinding& Texture,
	const ElilToonSamplerSemantic Semantic)
{
	if (Semantic == ElilToonSamplerSemantic::LinearRepeat)
	{
		return TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
	}
	if (Semantic == ElilToonSamplerSemantic::TrilinearRepeat)
	{
		return TStaticSamplerState<SF_Trilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
	}
	if (Semantic == ElilToonSamplerSemantic::LinearClamp)
	{
		return TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	}
	return Texture.SamplerStateRHI
		? Texture.SamplerStateRHI
		: TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
}

void AddlilToonTextureIfBound(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& TextureParameter,
	const FShaderResourceParameter& SamplerParameter,
	const FlilToonTextureBinding& Texture,
	const ElilToonSamplerSemantic SamplerSemantic)
{
	if (Texture.TextureRHI && TextureParameter.IsBound())
	{
		ShaderBindings.Add(TextureParameter, Texture.TextureRHI);
	}
	if (SamplerParameter.IsBound())
	{
		ShaderBindings.Add(SamplerParameter, GetlilToonSamplerState(Texture, SamplerSemantic));
	}
}

void AddlilToonAudioLinkBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& TextureParameter,
	const FShaderResourceParameter& SamplerParameter,
	const FShaderResourceParameter& LocalMapParameter,
	const FShaderParameter& LiveInputParameter,
	const FScene* Scene,
	const FlilToonMaterialRenderParameters& RenderParameters)
{
	FlilToonTextureBinding Texture = GetlilToonTextureResource(
		RenderParameters.Textures.AudioLinkTexture, GBlackTexture);
	FlilToonAudioLinkRenderInput LiveInput;
	// _AudioLinkAsLocal reads the local map, black when it is unset, and never the input.
	const bool bHasLocalMap = RenderParameters.Shader.AudioLinkControls3.Z > 0.5f;
	// Shaders that alias the local map to this slot (lil_common_input.ush) read it from here.
	if (bHasLocalMap && !LocalMapParameter.IsBound())
	{
		Texture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkLocalMap, GBlackTexture);
	}
	// An authored manual input retains precedence even while its resource streams.
	if (!bHasLocalMap && RenderParameters.Shader.AudioLinkControls4.X <= 0.5f &&
		(TextureParameter.IsBound() || LiveInputParameter.IsBound()))
	{
		LiveInput = UlilToonAudioLinkWorldSubsystem::GetForScene(Scene);
	}
	const bool bUseLiveInput = LiveInput.bValid && LiveInput.Texture.IsValid();
	if (bUseLiveInput)
	{
		Texture = FlilToonTextureBinding{LiveInput.Texture.GetReference(), nullptr};
	}
	AddlilToonTextureIfBound(
		ShaderBindings, TextureParameter, SamplerParameter, Texture,
		ElilToonSamplerSemantic::LinearClamp);
	if (LiveInputParameter.IsBound())
	{
		ShaderBindings.Add(LiveInputParameter, bUseLiveInput ? 1.0f : 0.0f);
	}
}

void AddlilToonSamplerIfBound(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& SamplerParameter,
	const FlilToonTextureBinding& Texture)
{
	if (SamplerParameter.IsBound())
	{
		ShaderBindings.Add(SamplerParameter, GetlilToonSamplerState(Texture));
	}
}

void AddlilToonSceneColorBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& SceneColorTextureParameter,
	const FShaderResourceParameter& SceneColorSamplerParameter,
	const FlilToonMeshShaderElementData& ShaderElementData)
{
	if (SceneColorTextureParameter.IsBound() && ShaderElementData.SceneColorTextureRHI)
	{
		ShaderBindings.Add(SceneColorTextureParameter, ShaderElementData.SceneColorTextureRHI);
	}
	if (SceneColorSamplerParameter.IsBound())
	{
		ShaderBindings.Add(
			SceneColorSamplerParameter,
			TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());
	}
}

void AddlilToonSceneShadowBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderParameter& ControlsParameter,
	const FShaderParameter& BackendControlsParameter,
	const FShaderParameter& UVFromViewportUVParameter,
	const FShaderResourceParameter& DepthTextureParameter,
	const FShaderResourceParameter& DepthSamplerParameter,
	const FShaderResourceParameter& RawTextureParameter,
	const FShaderResourceParameter& FilteredTextureParameter,
	const FShaderResourceParameter& EngineSpotTextureParameter,
	const FShaderResourceParameter& EngineCubeTextureParameter,
	const FShaderResourceParameter& ShadowSamplerParameter,
	const FShaderResourceParameter& RayTracingSceneParameter,
	const FlilToonMeshShaderElementData& ShaderElementData)
{
	if (ControlsParameter.IsBound())
	{
		ShaderBindings.Add(ControlsParameter, ShaderElementData.SceneShadowControls);
	}
	if (BackendControlsParameter.IsBound())
	{
		ShaderBindings.Add(BackendControlsParameter, ShaderElementData.SceneShadowBackendControls);
	}
	if (UVFromViewportUVParameter.IsBound())
	{
		ShaderBindings.Add(UVFromViewportUVParameter, ShaderElementData.SceneShadowUVFromViewportUV);
	}
	if (DepthTextureParameter.IsBound() && ShaderElementData.SceneDepthTextureRHI)
	{
		ShaderBindings.Add(DepthTextureParameter, ShaderElementData.SceneDepthTextureRHI);
	}
	if (DepthSamplerParameter.IsBound())
	{
		ShaderBindings.Add(
			DepthSamplerParameter,
			TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());
	}
	// A shader that aliases scene depth to the raw slot (lil_common_input.ush) has no depth
	// parameter. Only the shadow map and the filtered ray traced backend read the raw texture,
	// and neither runs the screen-space trace. Every other backend may: a shader without an
	// inline ray query permutation (Fur) traces depth in an inline ray tracing view too.
	const int32 ActiveBackend = FMath::RoundToInt(ShaderElementData.SceneShadowBackendControls.Y);
	const bool bDepthInRawSlot = !DepthTextureParameter.IsBound() &&
		ActiveBackend != static_cast<int32>(ElilToonSceneShadowMode::ShadowMap) &&
		ActiveBackend != static_cast<int32>(ElilToonSceneShadowMode::RayTracedSoft);
	FRHITexture* const RawTextureRHI = bDepthInRawSlot
		? ShaderElementData.SceneDepthTextureRHI
		: ShaderElementData.SceneShadowRawTextureRHI;
	if (RawTextureParameter.IsBound() && RawTextureRHI)
	{
		ShaderBindings.Add(RawTextureParameter, RawTextureRHI);
	}
	if (FilteredTextureParameter.IsBound() && ShaderElementData.SceneShadowFilteredTextureRHI)
	{
		ShaderBindings.Add(FilteredTextureParameter, ShaderElementData.SceneShadowFilteredTextureRHI);
	}
	if (EngineSpotTextureParameter.IsBound() && ShaderElementData.SceneShadowEngineSpotTextureRHI)
	{
		ShaderBindings.Add(EngineSpotTextureParameter, ShaderElementData.SceneShadowEngineSpotTextureRHI);
	}
	if (EngineCubeTextureParameter.IsBound() && ShaderElementData.SceneShadowEngineCubeTextureRHI)
	{
		ShaderBindings.Add(EngineCubeTextureParameter, ShaderElementData.SceneShadowEngineCubeTextureRHI);
	}
	if (ShadowSamplerParameter.IsBound())
	{
		ShaderBindings.Add(
			ShadowSamplerParameter,
			TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());
	}
	FRHIShaderResourceView* RayTracingSceneRHI = ShaderElementData.RayTracingSceneRHI.GetReference();
	if (RayTracingSceneParameter.IsBound() && RayTracingSceneRHI)
	{
		ShaderBindings.Add(RayTracingSceneParameter, RayTracingSceneRHI);
	}
}

void AddlilToonPrimitiveTransformBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderParameter& LocalToWorldParameter,
	const FShaderParameter& DeterminantSignParameter,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy)
{
	if (!LocalToWorldParameter.IsBound() && !DeterminantSignParameter.IsBound())
	{
		return;
	}
	// The values GPUScene holds for this primitive, from the engine's own builder, so the shader
	// computes the same on either path: the rows of the 3x3 with one over each row's scale, and
	// the determinant sign.
	FPrimitiveUniformShaderParametersBuilder Builder;
	const FPrimitiveUniformShaderParameters& Primitive = Builder
		.Defaults()
		.LocalToWorld(PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLocalToWorld() : FMatrix::Identity)
		.Build();
	const FMatrix44f& LocalToRelativeWorld = Primitive.LocalToRelativeWorld;
	FVector4f Rows[3];
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Rows[Axis] = FVector4f(LocalToRelativeWorld.M[Axis][0], LocalToRelativeWorld.M[Axis][1],
			LocalToRelativeWorld.M[Axis][2], Primitive.InvNonUniformScale[Axis]);
	}
	ShaderBindings.Add(LocalToWorldParameter, Rows);
	ShaderBindings.Add(DeterminantSignParameter,
		(Primitive.Flags & PRIMITIVE_SCENE_DATA_FLAG_DETERMINANT_SIGN) != 0 ? -1.0f : 1.0f);
}

bool IslilToonSupportedVertexFactory(const FVertexFactoryType* VertexFactoryType)
{
	if (!VertexFactoryType)
	{
		return false;
	}

	const TCHAR* VertexFactoryName = VertexFactoryType->GetName();
	return FCString::Strstr(VertexFactoryName, TEXT("GPUSkin")) ||
		FCString::Strcmp(VertexFactoryName, TEXT("FLocalVertexFactory")) == 0;
}

bool IslilToonShaderHostMaterial(const FMaterialShaderParameters& MaterialParameters)
{
	// Draw commands deliberately switch to UMaterial::GetDefaultMaterial(MD_Surface)
	// as their shader-map host.  Compiling these large shader families for every
	// project surface material only grows shader jobs/DDC/cook size and can never
	// be consumed by this renderer.
	return MaterialParameters.bIsDefaultMaterial &&
		MaterialParameters.bIsSpecialEngineMaterial &&
		MaterialParameters.MaterialDomain == MD_Surface;
}

void ApplylilToonViewMainLight(
	FlilToonMeshShaderElementData& ShaderElementData,
	const FlilToonViewLightParameters& ViewLightParameters,
	uint32 PrimitiveLightingChannelMask,
	bool bApplyDirection)
{
	const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
	FlilToonMaterialDrawOverrides& DrawOverrides = ShaderElementData.DrawOverrides;
	const int32 MaterialPipeline = static_cast<int32>(RenderParameters.RenderPipeline);
	const int32 Pipeline = MaterialPipeline >= 1 && MaterialPipeline <= 3
		? MaterialPipeline - 1 : static_cast<int32>(ViewLightParameters.RenderPipeline);
	ShaderElementData.PipelineControls = FVector4f(static_cast<float>(FMath::Clamp(Pipeline, 0, 2)),
		1.0f / ViewLightParameters.ReferenceIlluminanceLux, ViewLightParameters.CameraExposure,
		ShaderElementData.UnityMainLightDirection.W > 0.5f ? 0.0f : 1.0f);
	ShaderElementData.PipelineOutputUniformBuffer = ViewLightParameters.PipelineOutputUniformBuffer;
	ShaderElementData.PipelineFilmShape = ViewLightParameters.PipelineFilmShape;
	ShaderElementData.PipelineFilmWhiteClip = ViewLightParameters.PipelineFilmWhiteClip;
	ShaderElementData.GemSkyLightParameters = ViewLightParameters.GemSkyLightParameters;
	ShaderElementData.GemSkyLightColor = ViewLightParameters.GemSkyLightColor;
	// Environment data belongs to the view and remains available without a
	// matching direct light. GPU SH is never read back or replaced by a color.
	ShaderElementData.EnvironmentUniformBuffer = ViewLightParameters.EnvironmentUniformBuffer;
	ShaderElementData.EnvironmentSHBoost = ViewLightParameters.EnvironmentSHBoost;
	ShaderElementData.EnvironmentControls = FVector4f(
		ShaderElementData.UnityMainLightDirection.W > 0.5f ? 0.0f : 1.0f,
		ViewLightParameters.EnvironmentDirectStrength,
		ViewLightParameters.EnvironmentIndirectStrength,
		ViewLightParameters.DebugView == static_cast<uint32>(ElilToonDebugView::EnvironmentSource) ? 1.0f :
		ViewLightParameters.DebugView == static_cast<uint32>(ElilToonDebugView::EnvironmentReflectionSource) ? 2.0f :
		ViewLightParameters.DebugView == static_cast<uint32>(ElilToonDebugView::EnvironmentSkyReflectionScale) ? 3.0f : 0.0f);
	DrawOverrides.MainDirectSHLightColor = FVector4f(0, 0, 0, 0);
	DrawOverrides.MainIndirectLightColor = FVector4f(0, 0, 0, 0);

	const bool bUseViewMainLight = ViewLightParameters.bHasMainLight &&
		(ViewLightParameters.MainLightChannelMask & PrimitiveLightingChannelMask) != 0u;
	if (bUseViewMainLight && bApplyDirection)
	{
		// Keep the actual light direction for shadow queries; OpenLit combines
		// this with SH and the material override in the receiving shader.
		const FVector3f Direction = ViewLightParameters.MainLightDirection;
		DrawOverrides.MainLightDirectionAndCutoff.X = Direction.X;
		DrawOverrides.MainLightDirectionAndCutoff.Y = Direction.Y;
		DrawOverrides.MainLightDirectionAndCutoff.Z = Direction.Z;
	}
	// _lilDirectionalLightStrength scales the main light only in lilToon's HDRP LIL_CALC_MAINLIGHT.
	const float DirectionalLightStrength = Pipeline == 2 ? RenderParameters.Shader.LightControls3.Y : 1.0f;
	const FVector3f DirectColor = bUseViewMainLight
		? ViewLightParameters.MainLightColor * DirectionalLightStrength
		: (ViewLightParameters.bHasMainLight ? FVector3f::ZeroVector : FVector3f(DrawOverrides.MainDirectLightColor) * DirectionalLightStrength);
	DrawOverrides.MainDirectLightColor = FVector4f(DirectColor, bUseViewMainLight ? 1.0f : 0.0f);
	DrawOverrides.MainLightColor = DrawOverrides.MainDirectLightColor;
	const uint32 Channel = PrimitiveLightingChannelMask & 0x7u;
	ShaderElementData.HDRPDirectionalLightColor = FVector4f(
		ViewLightParameters.HDRPDirectionalColor[Channel] * DirectionalLightStrength,
		ViewLightParameters.bHasHDRPDirectional[Channel] ? 1.0f : 0.0f);
	ShaderElementData.HDRPDirectionalLightDirection = FVector4f(ViewLightParameters.HDRPDirectionalDirection[Channel], 0.0f);
}

IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonDepthVS, TEXT("/Plugin/lilToonUE/Private/lilToonPassDepth.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonDepthGS, TEXT("/Plugin/lilToonUE/Private/lilToonPassDepth.usf"), TEXT("MainGS"), SF_Geometry);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonAmbientOcclusionReceivePS, TEXT("/Plugin/lilToonUE/Private/lilToonPassAmbientOcclusionReceive.usf"), TEXT("MainPS"), SF_Pixel);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonFakeShadowVS, TEXT("/Plugin/lilToonUE/Private/lilToonPassFakeShadow.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonFakeShadowPS, TEXT("/Plugin/lilToonUE/Private/lilToonPassFakeShadow.usf"), TEXT("MainPS"), SF_Pixel);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonFurVS, TEXT("/Plugin/lilToonUE/Private/lilToonPassFur.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonFurGS, TEXT("/Plugin/lilToonUE/Private/lilToonPassFur.usf"), TEXT("MainGS"), SF_Geometry);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonFurPS, TEXT("/Plugin/lilToonUE/Private/lilToonPassFur.usf"), TEXT("MainPS"), SF_Pixel);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonBaseVS, TEXT("/Plugin/lilToonUE/Private/lilToonPassBase.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonBaseGS, TEXT("/Plugin/lilToonUE/Private/lilToonPassBase.usf"), TEXT("MainGS"), SF_Geometry);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonBasePS, TEXT("/Plugin/lilToonUE/Private/lilToonPassBase.usf"), TEXT("MainPS"), SF_Pixel);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonOutlineVS, TEXT("/Plugin/lilToonUE/Private/lilToonPassOutline.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonOutlineGS, TEXT("/Plugin/lilToonUE/Private/lilToonPassOutline.usf"), TEXT("MainGS"), SF_Geometry);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonOutlinePS, TEXT("/Plugin/lilToonUE/Private/lilToonPassOutline.usf"), TEXT("MainPS"), SF_Pixel);

bool GetlilToonRayTracedSoftReceiverPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bUseTessellation,
	TShaderRef<FlilToonDepthVS>& VertexShader,
	TShaderRef<FlilToonDepthGS>& GeometryShader,
	TShaderRef<FlilToonBasePS>& PixelShader)
{
	FMaterialShaderTypes ShaderTypes;
	FlilToonDepthVS::FPermutationDomain VertexPermutationVector;
	VertexPermutationVector.Set<FlilToonDepthVS::FlilToonTessellationPermutation>(bUseTessellation);
	VertexPermutationVector.Set<FlilToonDepthVS::FlilToonSceneShadowCasterPermutation>(false);
	ShaderTypes.AddShaderType<FlilToonDepthVS>(VertexPermutationVector.ToDimensionValueId());
	if (bUseTessellation)
	{
		ShaderTypes.AddShaderType<FlilToonDepthGS>();
	}
	FlilToonBasePS::FPermutationDomain PixelPermutationVector;
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderFamilyPermutation>(
		static_cast<int32>(ElilToonShaderFamily::Normal));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderTierPermutation>(
		static_cast<int32>(ElilToonShaderTier::Full));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderProfilePermutation>(
		static_cast<int32>(ElilToonShaderProfile::Full));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonInlineRayTracingSceneShadowPermutation>(false);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonDebugOutputsPermutation>(false);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShadowReceiverOutputPermutation>(true);
	ShaderTypes.AddShaderType<FlilToonBasePS>(PixelPermutationVector.ToDimensionValueId());

	FMaterialShaders Shaders;
	if (!Material.TryGetShaders(ShaderTypes, VertexFactoryType, Shaders))
	{
		return false;
	}

	Shaders.TryGetVertexShader(VertexShader);
	if (bUseTessellation)
	{
		Shaders.TryGetGeometryShader(GeometryShader);
	}
	Shaders.TryGetPixelShader(PixelShader);
	return VertexShader.IsValid() &&
		(!bUseTessellation || GeometryShader.IsValid()) &&
		PixelShader.IsValid();
}

bool GetlilToonGemShadowPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bUseTessellation,
	bool bSceneShadowCaster,
	TShaderRef<FlilToonDepthVS>& VertexShader,
	TShaderRef<FlilToonDepthGS>& GeometryShader,
	TShaderRef<FlilToonBasePS>& PixelShader)
{
	FMaterialShaderTypes ShaderTypes;
	FlilToonDepthVS::FPermutationDomain VertexPermutationVector;
	VertexPermutationVector.Set<FlilToonDepthVS::FlilToonTessellationPermutation>(bUseTessellation);
	VertexPermutationVector.Set<FlilToonDepthVS::FlilToonSceneShadowCasterPermutation>(bSceneShadowCaster);
	ShaderTypes.AddShaderType<FlilToonDepthVS>(VertexPermutationVector.ToDimensionValueId());
	if (bUseTessellation)
	{
		ShaderTypes.AddShaderType<FlilToonDepthGS>();
	}
	FlilToonBasePS::FPermutationDomain PixelPermutationVector;
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderFamilyPermutation>(
		static_cast<int32>(ElilToonShaderFamily::Gem));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderTierPermutation>(
		static_cast<int32>(ElilToonShaderTier::Full));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderProfilePermutation>(
		static_cast<int32>(ElilToonShaderProfile::Full));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonInlineRayTracingSceneShadowPermutation>(false);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonDebugOutputsPermutation>(false);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShadowReceiverOutputPermutation>(false);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonGemShadowCasterPermutation>(true);
	ShaderTypes.AddShaderType<FlilToonBasePS>(PixelPermutationVector.ToDimensionValueId());

	FMaterialShaders Shaders;
	if (!Material.TryGetShaders(ShaderTypes, VertexFactoryType, Shaders))
	{
		return false;
	}

	Shaders.TryGetVertexShader(VertexShader);
	if (bUseTessellation)
	{
		Shaders.TryGetGeometryShader(GeometryShader);
	}
	Shaders.TryGetPixelShader(PixelShader);
	return VertexShader.IsValid() &&
		(!bUseTessellation || GeometryShader.IsValid()) &&
		PixelShader.IsValid();
}

bool GetlilToonAmbientOcclusionReceivePixelShader(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	TShaderRef<FlilToonAmbientOcclusionReceivePS>& PixelShader)
{
	PixelShader = Material.GetShader<FlilToonAmbientOcclusionReceivePS>(const_cast<FVertexFactoryType*>(VertexFactoryType), 0, false);
	return PixelShader.IsValid();
}

bool GetlilToonAmbientOcclusionReceivePassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	const bool bUseTessellation,
	TShaderRef<FlilToonDepthVS>& VertexShader,
	TShaderRef<FlilToonDepthGS>& GeometryShader,
	TShaderRef<FlilToonAmbientOcclusionReceivePS>& PixelShader)
{
	FlilToonDepthVS::FPermutationDomain VertexPermutationVector;
	VertexPermutationVector.Set<FlilToonDepthVS::FlilToonTessellationPermutation>(bUseTessellation);
	VertexPermutationVector.Set<FlilToonDepthVS::FlilToonSceneShadowCasterPermutation>(false);
	VertexShader = Material.GetShader<FlilToonDepthVS>(const_cast<FVertexFactoryType*>(VertexFactoryType), VertexPermutationVector, false);
	if (bUseTessellation)
	{
		GeometryShader = Material.GetShader<FlilToonDepthGS>(const_cast<FVertexFactoryType*>(VertexFactoryType), 0, false);
	}
	return VertexShader.IsValid() &&
		(!bUseTessellation || GeometryShader.IsValid()) &&
		GetlilToonAmbientOcclusionReceivePixelShader(Material, VertexFactoryType, PixelShader);
}

bool GetlilToonFakeShadowPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	TShaderRef<FlilToonFakeShadowVS>& VertexShader,
	TShaderRef<FlilToonFakeShadowPS>& PixelShader,
	bool bAttenuationExport, bool bAttenuationMSAA, bool bAttenuationSceneMSAA)
{
	FMaterialShaderTypes ShaderTypes;
	ShaderTypes.AddShaderType<FlilToonFakeShadowVS>();
	FlilToonFakeShadowPS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonFakeShadowPS::FAttenuationExport>(bAttenuationExport);
	Permutation.Set<FlilToonFakeShadowPS::FAttenuationMSAA>(bAttenuationMSAA);
	Permutation.Set<FlilToonFakeShadowPS::FAttenuationSceneMSAA>(bAttenuationSceneMSAA);
	ShaderTypes.AddShaderType<FlilToonFakeShadowPS>(Permutation.ToDimensionValueId());

	FMaterialShaders Shaders;
	if (!Material.TryGetShaders(ShaderTypes, VertexFactoryType, Shaders))
	{
		return false;
	}

	Shaders.TryGetVertexShader(VertexShader);
	Shaders.TryGetPixelShader(PixelShader);
	return VertexShader.IsValid() && PixelShader.IsValid();
}

bool GetlilToonFurPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bPrePass,
	bool bZClip,
	TShaderRef<FlilToonFurVS>& VertexShader,
	TShaderRef<FlilToonFurGS>& GeometryShader,
	TShaderRef<FlilToonFurPS>& PixelShader,
	bool bAttenuationExport,
	bool bAttenuationMSAA,
	bool bAttenuationSceneMSAA)
{
	FlilToonFurVS::FPermutationDomain VertexPermutation;
	VertexPermutation.Set<FlilToonFurVS::FlilToonPrePassPermutation>(bPrePass);
	FlilToonFurGS::FPermutationDomain GeometryPermutation;
	GeometryPermutation.Set<FlilToonFurGS::FlilToonPrePassPermutation>(bPrePass);
	GeometryPermutation.Set<FlilToonFurGS::FlilToonZClipPermutation>(bZClip);
	FlilToonFurPS::FPermutationDomain PixelPermutation;
	PixelPermutation.Set<FlilToonFurPS::FlilToonPrePassPermutation>(bPrePass);

	PixelPermutation.Set<FlilToonFurPS::FAttenuationExport>(bAttenuationExport);
	PixelPermutation.Set<FlilToonFurPS::FAttenuationMSAA>(bAttenuationMSAA);
	PixelPermutation.Set<FlilToonFurPS::FAttenuationSceneMSAA>(bAttenuationSceneMSAA);

	VertexShader = Material.GetShader<FlilToonFurVS>(
		const_cast<FVertexFactoryType*>(VertexFactoryType),
		VertexPermutation,
		false);
	GeometryShader = Material.GetShader<FlilToonFurGS>(
		const_cast<FVertexFactoryType*>(VertexFactoryType),
		GeometryPermutation,
		false);
	PixelShader = Material.GetShader<FlilToonFurPS>(
		const_cast<FVertexFactoryType*>(VertexFactoryType),
		PixelPermutation,
		false);
	return VertexShader.IsValid() && GeometryShader.IsValid() && PixelShader.IsValid();
}

bool GetlilToonBasePassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	ElilToonShaderFamily ShaderFamily,
	ElilToonShaderTier ShaderTier,
	ElilToonShaderProfile ShaderProfile,
	bool bUseInlineRayTracingSceneShadow,
	bool bWriteDebugOutputs,
	bool bFurCutoutBaseAO,
	bool bUseTessellation,
	TShaderRef<FlilToonBaseVS>& VertexShader,
	TShaderRef<FlilToonBaseGS>& GeometryShader,
	TShaderRef<FlilToonBasePS>& PixelShader,
	bool bAttenuationExport,
	bool bAttenuationMSAA,
	bool bAttenuationSceneMSAA,
	bool bTemporal,
	bool bTemporalSurfaceDepth,
	bool bTemporalVelocity2D,
	int32 TemporalDepthMode)
{
	FlilToonBaseVS::FPermutationDomain VertexPermutationVector;
	VertexPermutationVector.Set<FlilToonBaseVS::FTemporal>(bTemporal);
	VertexPermutationVector.Set<FlilToonBaseVS::FlilToonShaderFamilyPermutation>(static_cast<int32>(ShaderFamily));
	VertexPermutationVector.Set<FlilToonBaseVS::FlilToonShaderProfilePermutation>(static_cast<int32>(ShaderProfile));
	VertexPermutationVector.Set<FlilToonBaseVS::FlilToonTessellationPermutation>(bUseTessellation);
	FlilToonBasePS::FPermutationDomain PixelPermutationVector;
	PixelPermutationVector.Set<FlilToonBasePS::FTemporal>(bTemporal);
	PixelPermutationVector.Set<FlilToonBasePS::FTemporalNoSurfaceDepth>(bTemporal && !bTemporalSurfaceDepth);
	PixelPermutationVector.Set<FlilToonBasePS::FTemporalVelocity2D>(bTemporal && bTemporalVelocity2D);
	PixelPermutationVector.Set<FlilToonBasePS::FTemporalDepthMode>(bTemporal ? TemporalDepthMode : 0);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderFamilyPermutation>(static_cast<int32>(ShaderFamily));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderTierPermutation>(static_cast<int32>(ShaderTier));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShaderProfilePermutation>(static_cast<int32>(ShaderProfile));
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonInlineRayTracingSceneShadowPermutation>(bUseInlineRayTracingSceneShadow);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonDebugOutputsPermutation>(bWriteDebugOutputs);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonShadowReceiverOutputPermutation>(false);
	PixelPermutationVector.Set<FlilToonBasePS::FlilToonFurCutoutBasePermutation>(bFurCutoutBaseAO);

	PixelPermutationVector.Set<FlilToonBasePS::FAttenuationExport>(bAttenuationExport);
	PixelPermutationVector.Set<FlilToonBasePS::FAttenuationMSAA>(bAttenuationMSAA);
	PixelPermutationVector.Set<FlilToonBasePS::FAttenuationSceneMSAA>(bAttenuationSceneMSAA);

	VertexShader = Material.GetShader<FlilToonBaseVS>(const_cast<FVertexFactoryType*>(VertexFactoryType), VertexPermutationVector, false);
	if (bUseTessellation)
	{
		FlilToonBaseGS::FPermutationDomain GeometryPermutation;
		GeometryPermutation.Set<FlilToonBaseGS::FGemPermutation>(ShaderFamily == ElilToonShaderFamily::Gem);
		GeometryShader = Material.GetShader<FlilToonBaseGS>(
			const_cast<FVertexFactoryType*>(VertexFactoryType),
			GeometryPermutation,
			false);
	}
	PixelShader = Material.GetShader<FlilToonBasePS>(const_cast<FVertexFactoryType*>(VertexFactoryType), PixelPermutationVector, false);
	return VertexShader.IsValid() &&
		(!bUseTessellation || GeometryShader.IsValid()) &&
		PixelShader.IsValid();
}

bool GetlilToonOutlinePassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	ElilToonShaderProfile ShaderProfile,
	bool bUseDeleteMeshClip,
	bool bUseInlineRayTracingSceneShadow,
	bool bOpaqueCoverage,
	bool bUseTessellation,
	TShaderRef<FlilToonOutlineVS>& VertexShader,
	TShaderRef<FlilToonOutlineGS>& GeometryShader,
	TShaderRef<FlilToonOutlinePS>& PixelShader,
	bool bAttenuationExport,
	bool bAttenuationMSAA,
	bool bAttenuationSceneMSAA,
	bool bTemporal,
	bool bTemporalSurfaceDepth,
	bool bTemporalVelocity2D,
	int32 TemporalDepthMode)
{
	FlilToonOutlineVS::FPermutationDomain VertexPermutationVector;
	VertexPermutationVector.Set<FlilToonOutlineVS::FTemporal>(bTemporal);
	VertexPermutationVector.Set<FlilToonOutlineVS::FlilToonDeleteMeshClipPermutation>(bUseDeleteMeshClip);
	VertexPermutationVector.Set<FlilToonOutlineVS::FlilToonShaderProfilePermutation>(static_cast<int32>(ShaderProfile));
	VertexPermutationVector.Set<FlilToonOutlineVS::FlilToonTessellationPermutation>(bUseTessellation);
	FlilToonOutlinePS::FPermutationDomain PixelPermutationVector;
	PixelPermutationVector.Set<FlilToonOutlinePS::FTemporal>(bTemporal);
	PixelPermutationVector.Set<FlilToonOutlinePS::FTemporalNoSurfaceDepth>(bTemporal && !bTemporalSurfaceDepth);
	PixelPermutationVector.Set<FlilToonOutlinePS::FTemporalVelocity2D>(bTemporal && bTemporalVelocity2D);
	PixelPermutationVector.Set<FlilToonOutlinePS::FTemporalDepthMode>(bTemporal ? TemporalDepthMode : 0);
	PixelPermutationVector.Set<FlilToonOutlinePS::FlilToonInlineRayTracingSceneShadowPermutation>(bUseInlineRayTracingSceneShadow);
	PixelPermutationVector.Set<FlilToonOutlinePS::FlilToonOpaqueCoveragePermutation>(bOpaqueCoverage);
	PixelPermutationVector.Set<FlilToonOutlinePS::FlilToonShaderProfilePermutation>(static_cast<int32>(ShaderProfile));

	PixelPermutationVector.Set<FlilToonOutlinePS::FAttenuationExport>(bAttenuationExport);
	PixelPermutationVector.Set<FlilToonOutlinePS::FAttenuationMSAA>(bAttenuationMSAA);
	PixelPermutationVector.Set<FlilToonOutlinePS::FAttenuationSceneMSAA>(bAttenuationSceneMSAA);

	VertexShader = Material.GetShader<FlilToonOutlineVS>(
		const_cast<FVertexFactoryType*>(VertexFactoryType),
		VertexPermutationVector,
		false);
	if (bUseTessellation)
	{
		FlilToonOutlineGS::FPermutationDomain GeometryPermutationVector;
		GeometryPermutationVector.Set<FlilToonOutlineGS::FlilToonDeleteMeshClipPermutation>(bUseDeleteMeshClip);
		GeometryShader = Material.GetShader<FlilToonOutlineGS>(
			const_cast<FVertexFactoryType*>(VertexFactoryType),
			GeometryPermutationVector,
			false);
	}
	PixelShader = Material.GetShader<FlilToonOutlinePS>(const_cast<FVertexFactoryType*>(VertexFactoryType), PixelPermutationVector, false);
	return VertexShader.IsValid() &&
		(!bUseTessellation || GeometryShader.IsValid()) &&
		PixelShader.IsValid();
}

bool GetlilToonOutlineEarlySceneDepthPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	const ElilToonShaderProfile ShaderProfile,
	const bool bUseDeleteMeshClip,
	const bool bUseTessellation,
	TShaderRef<FlilToonOutlineVS>& VertexShader,
	TShaderRef<FlilToonOutlineGS>& GeometryShader,
	TShaderRef<FlilToonOutlinePS>& PixelShader)
{
	// The vertex stages the color pass draws with, so both rasterize the same samples.
	FlilToonOutlineVS::FPermutationDomain VertexPermutationVector;
	VertexPermutationVector.Set<FlilToonOutlineVS::FlilToonDeleteMeshClipPermutation>(bUseDeleteMeshClip);
	VertexPermutationVector.Set<FlilToonOutlineVS::FlilToonShaderProfilePermutation>(static_cast<int32>(ShaderProfile));
	VertexPermutationVector.Set<FlilToonOutlineVS::FlilToonTessellationPermutation>(bUseTessellation);
	FlilToonOutlinePS::FPermutationDomain PixelPermutationVector;
	PixelPermutationVector.Set<FlilToonOutlinePS::FlilToonShaderProfilePermutation>(static_cast<int32>(ShaderProfile));
	PixelPermutationVector.Set<FlilToonOutlinePS::FlilToonOpaqueCoveragePermutation>(true);
	PixelPermutationVector.Set<FlilToonOutlinePS::FDepthOnly>(true);

	VertexShader = Material.GetShader<FlilToonOutlineVS>(
		const_cast<FVertexFactoryType*>(VertexFactoryType),
		VertexPermutationVector,
		false);
	if (bUseTessellation)
	{
		FlilToonOutlineGS::FPermutationDomain GeometryPermutationVector;
		GeometryPermutationVector.Set<FlilToonOutlineGS::FlilToonDeleteMeshClipPermutation>(bUseDeleteMeshClip);
		GeometryShader = Material.GetShader<FlilToonOutlineGS>(
			const_cast<FVertexFactoryType*>(VertexFactoryType),
			GeometryPermutationVector,
			false);
	}
	PixelShader = Material.GetShader<FlilToonOutlinePS>(const_cast<FVertexFactoryType*>(VertexFactoryType), PixelPermutationVector, false);
	return VertexShader.IsValid() &&
		(!bUseTessellation || GeometryShader.IsValid()) &&
		PixelShader.IsValid();
}
