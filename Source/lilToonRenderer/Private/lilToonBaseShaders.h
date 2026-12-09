#pragma once

#include "lilToonPlatformSupport.h"
#include "lilToonEngineShadow.h"
#include "lilToonTessellationShaders.h"
#include "RenderUtils.h"

class FlilToonBaseGS final : public FlilToonTessellationGS
{
public:
	DECLARE_SHADER_TYPE(FlilToonBaseGS, MeshMaterial);
	using Super = FlilToonTessellationGS;
	class FGemPermutation : SHADER_PERMUTATION_BOOL("LIL_GEM");
	using FPermutationDomain = TShaderPermutationDomain<FGemPermutation>;

	FlilToonBaseGS() = default;
	FlilToonBaseGS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: Super(Initializer)
	{
	}
};

class FlilToonBaseVS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonBaseVS, MeshMaterial);

	class FlilToonShaderFamilyPermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_FAMILY", 4);
	class FlilToonShaderProfilePermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_PROFILE", 2);
	class FlilToonTessellationPermutation : SHADER_PERMUTATION_BOOL("LIL_UE_TESSELLATION");
	class FTemporal : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_OUTPUT");
	using FPermutationDomain = TShaderPermutationDomain<FTemporal,
		FlilToonShaderFamilyPermutation,
		FlilToonShaderProfilePermutation,
		FlilToonTessellationPermutation>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FTemporal>() && (IsMobilePlatform(Parameters.Platform) || PermutationVector.Get<FlilToonTessellationPermutation>() || PermutationVector.Get<FlilToonShaderFamilyPermutation>() != 0)) return false;
		const bool bLiteProfile =
			PermutationVector.Get<FlilToonShaderProfilePermutation>() ==
			static_cast<int32>(ElilToonShaderProfile::Lite);
		if (PermutationVector.Get<FlilToonTessellationPermutation>() &&
			!lilToon::Platform::SupportsGeometryRendering(Parameters.Platform))
		{
			return false;
		}
		if (bLiteProfile &&
			PermutationVector.Get<FlilToonShaderFamilyPermutation>() !=
			static_cast<int32>(ElilToonShaderFamily::Normal))
		{
			return false;
		}
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			IslilToonShaderHostMaterial(Parameters.MaterialParameters) &&
			IslilToonSupportedVertexFactory(Parameters.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("LILTOON_BASE_VS_BINDING_VERSION"), 3u);
		OutEnvironment.SetDefine(TEXT("MIN_MATERIAL_TEXCOORDS"), 4u);
		OutEnvironment.SetDefine(TEXT("LIL_UE_ANDROID_UV_ACCESS"), lilToon::Platform::IsAndroid(Parameters.Platform));
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		SetlilToonOriginalFamilyDefines(
			static_cast<ElilToonShaderFamily>(PermutationVector.Get<FlilToonShaderFamilyPermutation>()),
			OutEnvironment);
		OutEnvironment.SetDefine(
			TEXT("LIL_UE_SHADER_PROFILE"),
			PermutationVector.Get<FlilToonShaderProfilePermutation>());
		if (PermutationVector.Get<FlilToonTessellationPermutation>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_VertexToGeometryShader);
		}
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonBaseVS() = default;
	FlilToonBaseVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilPipelineControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPipelineControls"));
		lilHDRPDirectionalLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightColor"));
		lilHDRPDirectionalLightDirectionParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightDirection"));
		lilPreControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPreControls"));
		lilRenderStateControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls2"));
		lilRenderStateControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls3"));
		lilAudioLinkTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkTexture"));
		lilAudioLinkLiveInputParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLiveInput"));
		lilAudioLinkTextureSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkTextureSampler"));
		lilAudioLinkMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkMask"));
		lilAudioLinkMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkMaskSampler"));
		lilAudioLinkLocalMapParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLocalMap"));
		lilAudioLinkLocalMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLocalMapSampler"));
		lilGemVertexLightPositionParameter.Bind(Initializer.ParameterMap, TEXT("lilGemVertexLightPositionAndInvRadius"));
		lilGemVertexLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilGemVertexLightColor"));
		lilUnityFogParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityFog"));
		lilUnityFogProjectionParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityFogProjection"));
		lilMainTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTexSampler"));
	}

	void GetShaderBindings(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonMeshShaderElementData& ShaderElementData,
		FMeshDrawSingleShaderBindings& ShaderBindings) const
	{
		FMeshMaterialShader::GetShaderBindings(Scene, FeatureLevel, PrimitiveSceneProxy, MaterialRenderProxy, Material, ShaderElementData, ShaderBindings);
		if (GetUniformBufferParameter<FlilToonTemporalUniform>().IsBound() && ShaderElementData.TemporalUniform.IsValid())
			ShaderBindings.Add(GetUniformBufferParameter<FlilToonTemporalUniform>(), ShaderElementData.TemporalUniform);
		if (lilPipelineControlsParameter.IsBound()) ShaderBindings.Add(lilPipelineControlsParameter, ShaderElementData.PipelineControls);
		if (lilHDRPDirectionalLightColorParameter.IsBound()) ShaderBindings.Add(lilHDRPDirectionalLightColorParameter, ShaderElementData.HDRPDirectionalLightColor);
		if (lilHDRPDirectionalLightDirectionParameter.IsBound()) ShaderBindings.Add(lilHDRPDirectionalLightDirectionParameter, ShaderElementData.HDRPDirectionalLightDirection);
		if (GetUniformBufferParameter<FlilToonShadowMapUniform>().IsBound() && ShaderElementData.ShadowMapUniformBuffer.IsValid())
			ShaderBindings.Add(GetUniformBufferParameter<FlilToonShadowMapUniform>(), ShaderElementData.ShadowMapUniformBuffer);
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);

		ShaderBindings.Add(lilGemVertexLightPositionParameter, ShaderElementData.GemVertexLightPositionAndInvRadius);
		ShaderBindings.Add(lilGemVertexLightColorParameter, ShaderElementData.GemVertexLightColor);
		ShaderBindings.Add(lilUnityFogParameter, ShaderElementData.UnityFog);
		ShaderBindings.Add(lilUnityFogProjectionParameter, ShaderElementData.UnityFogProjection);
		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		const FlilToonTextureBinding AudioLinkMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkMask, GWhiteTexture);
		const FlilToonTextureBinding AudioLinkLocalMapTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkLocalMap, GBlackTexture);
		ShaderBindings.Add(lilPreControlsParameter, ShaderElementData.DrawOverrides.PreControls);
		ShaderBindings.Add(lilRenderStateControls2Parameter, ShaderElementData.DrawOverrides.RenderStateControls2);
		ShaderBindings.Add(lilRenderStateControls3Parameter, ShaderElementData.DrawOverrides.RenderStateControls3);
		AddlilToonAudioLinkBindings(ShaderBindings, lilAudioLinkTextureParameter, lilAudioLinkTextureSamplerParameter, lilAudioLinkLocalMapParameter, lilAudioLinkLiveInputParameter, Scene, RenderParameters);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkMaskParameter, lilAudioLinkMaskSamplerParameter, AudioLinkMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkLocalMapParameter, lilAudioLinkLocalMapSamplerParameter, AudioLinkLocalMapTexture, ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonSamplerIfBound(ShaderBindings, lilMainTexSamplerParameter, MainTexture);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilPipelineControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightDirectionParameter);
	LAYOUT_FIELD(FShaderParameter, lilGemVertexLightPositionParameter);
	LAYOUT_FIELD(FShaderParameter, lilGemVertexLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityFogParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityFogProjectionParameter);
	LAYOUT_FIELD(FShaderParameter, lilPreControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls2Parameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls3Parameter);
	LAYOUT_FIELD(FShaderParameter, lilAudioLinkLiveInputParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkTextureSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkLocalMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkLocalMapSamplerParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexSamplerParameter);
};

class FlilToonBasePS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonBasePS, MeshMaterial);

	class FlilToonShaderFamilyPermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_FAMILY", 4);
	class FlilToonShaderTierPermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_TIER", 3);
	class FlilToonShaderProfilePermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_PROFILE", 2);
	class FlilToonInlineRayTracingSceneShadowPermutation : SHADER_PERMUTATION_BOOL("LIL_INLINE_RT_SHADOW");
	class FlilToonDebugOutputsPermutation : SHADER_PERMUTATION_BOOL("LIL_UE_DEBUG_OUTPUTS");
	class FlilToonShadowReceiverOutputPermutation : SHADER_PERMUTATION_BOOL("LIL_SHADOW_RECEIVER_OUTPUT");
	class FAttenuationExport : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_EXPORT");
	class FAttenuationMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_MSAA");
	class FAttenuationSceneMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_SCENE_MSAA");
	class FlilToonGemShadowCasterPermutation : SHADER_PERMUTATION_BOOL("LIL_GEM_SHADOW_CASTER");
	class FlilToonFurCutoutBasePermutation : SHADER_PERMUTATION_BOOL("LIL_FUR_CUTOUT_BASE_AO");
	class FTemporal : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_OUTPUT");
	class FTemporalNoSurfaceDepth : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_NO_SURFACE_DEPTH");
	class FTemporalVelocity2D : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_VELOCITY_2D");
	class FTemporalDepthMode : SHADER_PERMUTATION_INT("LIL_TEMPORAL_DEPTH_MODE", 3);
	using FPermutationDomain = TShaderPermutationDomain<FTemporal,
		FlilToonShaderFamilyPermutation,
		FlilToonShaderTierPermutation,
		FlilToonShaderProfilePermutation,
		FlilToonInlineRayTracingSceneShadowPermutation,
		FlilToonDebugOutputsPermutation,
		FlilToonShadowReceiverOutputPermutation,
		FlilToonFurCutoutBasePermutation,
		FlilToonGemShadowCasterPermutation, FAttenuationExport, FAttenuationMSAA, FAttenuationSceneMSAA, FTemporalNoSurfaceDepth, FTemporalVelocity2D, FTemporalDepthMode>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (!PermutationVector.Get<FTemporal>() &&
			(PermutationVector.Get<FTemporalNoSurfaceDepth>() || PermutationVector.Get<FTemporalVelocity2D>() || PermutationVector.Get<FTemporalDepthMode>() != 0)) return false;
		if (PermutationVector.Get<FTemporalDepthMode>() != 0 && !PermutationVector.Get<FTemporalNoSurfaceDepth>()) return false;
		if (PermutationVector.Get<FTemporal>() && (IsMobilePlatform(Parameters.Platform) || PermutationVector.Get<FAttenuationExport>() || PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>() || PermutationVector.Get<FlilToonShaderFamilyPermutation>() != 0 || PermutationVector.Get<FlilToonDebugOutputsPermutation>() || PermutationVector.Get<FlilToonShadowReceiverOutputPermutation>() || PermutationVector.Get<FlilToonGemShadowCasterPermutation>() || PermutationVector.Get<FlilToonFurCutoutBasePermutation>())) return false;
		const bool bExport = PermutationVector.Get<FAttenuationExport>();
		if ((PermutationVector.Get<FAttenuationMSAA>() || PermutationVector.Get<FAttenuationSceneMSAA>()) && !bExport) return false;
		if (bExport && (IsMobilePlatform(Parameters.Platform) ||
			PermutationVector.Get<FlilToonShadowReceiverOutputPermutation>() ||
			PermutationVector.Get<FlilToonGemShadowCasterPermutation>() ||
			PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>() ||
			PermutationVector.Get<FlilToonDebugOutputsPermutation>())) return false;
		const bool bShadowReceiverOutput =
			PermutationVector.Get<FlilToonShadowReceiverOutputPermutation>();
		const int32 ShaderFamily = PermutationVector.Get<FlilToonShaderFamilyPermutation>();
		const int32 ShaderTier = PermutationVector.Get<FlilToonShaderTierPermutation>();
		const int32 ShaderProfile = PermutationVector.Get<FlilToonShaderProfilePermutation>();
		const bool bLiteProfile =
			ShaderProfile == static_cast<int32>(ElilToonShaderProfile::Lite);
		if (PermutationVector.Get<FlilToonGemShadowCasterPermutation>() &&
			(ShaderFamily != static_cast<int32>(ElilToonShaderFamily::Gem) ||
			 bLiteProfile || bShadowReceiverOutput ||
			 PermutationVector.Get<FlilToonFurCutoutBasePermutation>() ||
			 PermutationVector.Get<FlilToonDebugOutputsPermutation>() ||
			 PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>()))
		{
			return false;
		}
		if (PermutationVector.Get<FlilToonFurCutoutBasePermutation>() &&
			(ShaderFamily != static_cast<int32>(ElilToonShaderFamily::Normal) ||
			 bLiteProfile ||
			 bShadowReceiverOutput))
		{
			return false;
		}
		if (bLiteProfile &&
			(ShaderFamily != static_cast<int32>(ElilToonShaderFamily::Normal) ||
			 ShaderTier != static_cast<int32>(ElilToonShaderTier::Standard) ||
			 bShadowReceiverOutput))
		{
			return false;
		}
		if (ShaderFamily != static_cast<int32>(ElilToonShaderFamily::Normal) &&
			ShaderTier != static_cast<int32>(ElilToonShaderTier::Full))
		{
			return false;
		}
		if (bShadowReceiverOutput &&
			(ShaderFamily !=
				static_cast<int32>(ElilToonShaderFamily::Normal) ||
			 ShaderTier != static_cast<int32>(ElilToonShaderTier::Full) ||
			 PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>() ||
			 PermutationVector.Get<FlilToonDebugOutputsPermutation>()))
		{
			return false;
		}
		if (PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>() &&
			!Is_lilToon_InlineRayTracingSceneShadowPermutationSupported(Parameters.Platform))
		{
			return false;
		}
		if (PermutationVector.Get<FlilToonDebugOutputsPermutation>() &&
			(!IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6) ||
			 (!bLiteProfile && ShaderTier != static_cast<int32>(ElilToonShaderTier::Full))))
		{
			return false;
		}
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			IslilToonShaderHostMaterial(Parameters.MaterialParameters) &&
			IslilToonSupportedVertexFactory(Parameters.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("MIN_MATERIAL_TEXCOORDS"), 4u);
		OutEnvironment.SetDefine(TEXT("LIL_UE_ANDROID_UV_ACCESS"), lilToon::Platform::IsAndroid(Parameters.Platform));
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		SetlilToonOriginalFamilyDefines(
			static_cast<ElilToonShaderFamily>(PermutationVector.Get<FlilToonShaderFamilyPermutation>()),
			OutEnvironment);
		OutEnvironment.SetDefine(
			TEXT("LIL_UE_SHADER_TIER"),
			PermutationVector.Get<FlilToonShaderTierPermutation>());
		OutEnvironment.SetDefine(
			TEXT("LIL_UE_SHADER_PROFILE"),
			PermutationVector.Get<FlilToonShaderProfilePermutation>());
		// Prevent cached shaders from deserializing an older C++ resource-binding layout.
		OutEnvironment.SetDefine(TEXT("LILTOON_BASE_PS_BINDING_VERSION"), 13u);
		// The capture arrays must match the C++ per-draw arrays bound below. Refraction,
		// RefractionBlur and FurCutout fill SM6's 64 SRVs with the capture cubemap array.
		OutEnvironment.SetDefine(TEXT("LIL_MAX_REFLECTION_CAPTURES"), GlilToonMaxReflectionCapturesPerDraw);
		OutEnvironment.SetDefine(TEXT("LIL_ENVIRONMENT_SUPPORTS_GI_VOLUME"), DoesPlatformSupportLumenGI(Parameters.Platform));
		OutEnvironment.SetDefine(TEXT("LIL_GEM_SHADOW_CASTER"),
			PermutationVector.Get<FlilToonGemShadowCasterPermutation>() ? 1u : 0u);
		if (PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);
			OutEnvironment.CompilerFlags.Add(CFLAG_ForceBindful);
		}
		OutEnvironment.SetDefine(
			TEXT("LIL_UE_DEBUG_OUTPUTS"),
			PermutationVector.Get<FlilToonDebugOutputsPermutation>() ? 1u : 0u);
		OutEnvironment.SetDefine(
			TEXT("LIL_SHADOW_RECEIVER_OUTPUT"),
			PermutationVector.Get<FlilToonShadowReceiverOutputPermutation>() ? 1u : 0u);
		OutEnvironment.SetDefine(
			TEXT("LIL_FUR_CUTOUT_BASE_AO"),
			PermutationVector.Get<FlilToonFurCutoutBasePermutation>() ? 1u : 0u);
		// Scene shadows look up the engine's virtual shadow maps where the platform has them.
		SetlilToonEngineVirtualShadowMapDefines(Parameters.Platform, OutEnvironment);
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		if (PermutationVector.Get<FTemporal>())
		{
			OutEnvironment.SetRenderTargetOutputFormat(0,
				PermutationVector.Get<FTemporalVelocity2D>() ? PF_G16R16 : PF_A16B16G16R16);
			if (!PermutationVector.Get<FTemporalNoSurfaceDepth>())
				OutEnvironment.SetRenderTargetOutputFormat(1, PF_R32_FLOAT);
		}
	}

	FlilToonBasePS() = default;
	FlilToonBasePS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilPipelineControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPipelineControls"));
		lilHDRPDirectionalLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightColor"));
		lilHDRPDirectionalLightDirectionParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightDirection"));
		lilPipelineFilmSlopeParameter.Bind(Initializer.ParameterMap, TEXT("FilmSlope"));
		lilPipelineFilmToeParameter.Bind(Initializer.ParameterMap, TEXT("FilmToe"));
		lilPipelineFilmShoulderParameter.Bind(Initializer.ParameterMap, TEXT("FilmShoulder"));
		lilPipelineFilmBlackClipParameter.Bind(Initializer.ParameterMap, TEXT("FilmBlackClip"));
		lilPipelineFilmWhiteClipParameter.Bind(Initializer.ParameterMap, TEXT("FilmWhiteClip"));
		lilPipelineOutputUniformParameter.Bind(Initializer.ParameterMap, TEXT("lilToonPipelineOutput"));
		lilEnvironmentUniformParameter.Bind(Initializer.ParameterMap, TEXT("lilToonEnvironment"));
		lilEnvironmentControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilEnvironmentControls"));
		lilEnvironmentSHBoostParameter.Bind(Initializer.ParameterMap, TEXT("lilEnvironmentSHBoost"));
		AttenuationExportUniform.Bind(Initializer.ParameterMap, TEXT("lilAttenuationExport"));
		AttenuationOutputUniform.Bind(Initializer.ParameterMap, TEXT("lilAttenuationOutput"));
		TemporalVisibleDepth.Bind(Initializer.ParameterMap, TEXT("lilTemporalVisibleDepth"));
		AttenuationExportDepth.Bind(Initializer.ParameterMap, TEXT("lilAttenuationDepth"));
		AttenuationExportSceneDepth.Bind(Initializer.ParameterMap, TEXT("lilAttenuationSceneDepth"));
		lilReceiverLightingChannelMaskParameter.Bind(
			Initializer.ParameterMap,
			TEXT("lilReceiverLightingChannelMask"));
		lilAlphaToCoverageParameter.Bind(Initializer.ParameterMap, TEXT("lilAlphaToCoverage"));
		lilPreControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPreControls"));
		lilPrimitiveLocalToWorldParameter.Bind(Initializer.ParameterMap, TEXT("lilPrimitiveLocalToWorld"));
		lilPrimitiveDeterminantSignParameter.Bind(Initializer.ParameterMap, TEXT("lilPrimitiveDeterminantSign"));
		lilMainLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightColor"));
		lilMainDirectLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainDirectLightColor"));
		lilMainDirectSHLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainDirectSHLightColor"));
		lilMainIndirectLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainIndirectLightColor"));
		lilShadowMapCasterControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowMapCasterControls"));
		lilShadowMapLightPositionParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowMapLightPosition"));
		lilMainLightDirectionAndCutoffParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightDirectionAndCutoff"));
		lilShadowMaskControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowMaskControls"));
		lilReflectionControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionControls2"));
		lilGemSkyLightParametersParameter.Bind(Initializer.ParameterMap, TEXT("lilGemSkyLightParameters"));
		lilGemSkyLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilGemSkyLightColor"));
		lilFurControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilFurControls3"));
		lilLightControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilLightControls"));
		lilDebugControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilDebugControls"));
		lilMaterialFeatureMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMaterialFeatureMask"));
		lilSceneDepthUVFromViewportUVParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneDepthUVFromViewportUV"));
		lilUnityProbeControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbeControls"));
		lilUnityProbePositionParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbePosition"));
		lilUnityProbeMinParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbeMin"));
		lilUnityProbeMaxParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbeMax"));
		lilUnityProbeHDRParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbeHDR"));
		lilUnityProbeCube0Parameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbeCube0"));
		lilUnityProbeCube1Parameter.Bind(Initializer.ParameterMap, TEXT("lilUnityProbeCube1"));
		lilReflectionCaptureControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureControls"));
		lilReflectionCapturePositionHighAndRadiusParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCapturePositionHighAndRadius"));
		lilReflectionCapturePositionLowAndShapeParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCapturePositionLowAndShape"));
		lilReflectionCapturePropertiesParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureProperties"));
		lilReflectionCaptureOffsetParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureOffset"));
		lilReflectionCaptureBoxRow0Parameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureBoxRow0"));
		lilReflectionCaptureBoxRow1Parameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureBoxRow1"));
		lilReflectionCaptureBoxRow2Parameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureBoxRow2"));
		lilReflectionCaptureCubemapParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCaptureCubemap"));
		lilReferenceTargetControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceTargetControls"));
		lilReferenceShadowControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceShadowControls"));
		lilReferenceShadowMatrixParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceShadowMatrix"));
		lilReferenceShadowProjectionParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceShadowProjection"));
		lilUnityMainLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityMainLightColor"));
		lilUnityMainLightSHParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityMainLightSH"));
		lilUnityMainLightDirectionParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityMainLightDirection"));
		lilReferenceShadowAtlasParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceShadowAtlas"));
		lilUnityFogParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityFog"));
		lilSceneColorUVFromSvPositionParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneColorUVFromSvPosition"));
		lilSceneColorTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneColorTexture"));
		lilSceneColorSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneColorSampler"));
		lilSceneShadowControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowControls"));
		lilSceneShadowBackendControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowBackendControls"));
		lilSceneShadowUVFromViewportUVParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowUVFromViewportUV"));
		lilSceneDepthTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneDepthTexture"));
		lilSceneDepthSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneDepthSampler"));
		lilSceneShadowRawTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowRawTexture"));
		lilSceneShadowFilteredTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowFilteredTexture"));
		lilSceneShadowEngineSpotTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowEngineSpotTexture"));
		lilSceneShadowEngineCubeTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowEngineCubeTexture"));
		lilSceneShadowSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowSampler"));
		lilRayTracingSceneParameter.Bind(Initializer.ParameterMap, TEXT("lilRayTracingScene"));
		lilMainTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTex"));
		lilMainTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTexSampler"));
		lilMainGradationTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMainGradationTex"));
		lilMainGradationTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMainGradationTexSampler"));
		lilMainColorAdjustMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMainColorAdjustMask"));
		lilMainColorAdjustMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMainColorAdjustMaskSampler"));
		lilTriMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilTriMask"));
		lilTriMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilTriMaskSampler"));
		lilMain2ndTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndTex"));
		lilMain2ndTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndTexSampler"));
		lilMain3rdTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdTex"));
		lilMain3rdTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdTexSampler"));
		lilMain2ndBlendMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndBlendMask"));
		lilMain2ndBlendMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndBlendMaskSampler"));
		lilMain3rdBlendMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdBlendMask"));
		lilMain3rdBlendMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdBlendMaskSampler"));
		lilShadowStrengthMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowStrengthMask"));
		lilShadowStrengthMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowStrengthMaskSampler"));
		lilShadowBlurMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowBlurMask"));
		lilShadowBlurMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowBlurMaskSampler"));
		lilShadowBorderMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowBorderMask"));
		lilShadowBorderMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowBorderMaskSampler"));
		lilShadowColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowColorTex"));
		lilShadowColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowColorTexSampler"));
		lilShadow2ndColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilShadow2ndColorTex"));
		lilShadow2ndColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilShadow2ndColorTexSampler"));
		lilShadow3rdColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilShadow3rdColorTex"));
		lilShadow3rdColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilShadow3rdColorTexSampler"));
		lilNormalMapParameter.Bind(Initializer.ParameterMap, TEXT("lilNormalMap"));
		lilNormalMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilNormalMapSampler"));
		lilNormalMap2ndParameter.Bind(Initializer.ParameterMap, TEXT("lilNormalMap2nd"));
		lilNormalMap2ndSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilNormalMap2ndSampler"));
		lilNormalMap2ndScaleMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilNormalMap2ndScaleMask"));
		lilNormalMap2ndScaleMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilNormalMap2ndScaleMaskSampler"));
		lilParallaxMapParameter.Bind(Initializer.ParameterMap, TEXT("lilParallaxMap"));
		lilParallaxMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilParallaxMapSampler"));
		lilMatCapTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCapTex"));
		lilMatCapTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCapTexSampler"));
		lilMatCapBlendMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCapBlendMask"));
		lilMatCapBlendMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCapBlendMaskSampler"));
		lilMatCapBumpMapParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCapBumpMap"));
		lilMatCapBumpMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCapBumpMapSampler"));
		lilMatCap2ndTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCap2ndTex"));
		lilMatCap2ndTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCap2ndTexSampler"));
		lilMatCap2ndBlendMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCap2ndBlendMask"));
		lilMatCap2ndBlendMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCap2ndBlendMaskSampler"));
		lilMatCap2ndBumpMapParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCap2ndBumpMap"));
		lilMatCap2ndBumpMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMatCap2ndBumpMapSampler"));
		lilAnisotropyTangentMapParameter.Bind(Initializer.ParameterMap, TEXT("lilAnisotropyTangentMap"));
		lilAnisotropyTangentMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAnisotropyTangentMapSampler"));
		lilAnisotropyScaleMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAnisotropyScaleMask"));
		lilAnisotropyScaleMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAnisotropyScaleMaskSampler"));
		lilAnisotropyShiftNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAnisotropyShiftNoiseMask"));
		lilAnisotropyShiftNoiseMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAnisotropyShiftNoiseMaskSampler"));
		lilRimColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilRimColorTex"));
		lilRimColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilRimColorTexSampler"));
		lilRimShadeMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilRimShadeMask"));
		lilRimShadeMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilRimShadeMaskSampler"));
		lilBacklightColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilBacklightColorTex"));
		lilBacklightColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilBacklightColorTexSampler"));
		lilReflectionColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionColorTex"));
		lilReflectionColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionColorTexSampler"));
		lilReflectionCubeTexParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCubeTex"));
		lilReflectionCubeTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilReflectionCubeTexSampler"));
		lilSmoothnessTexParameter.Bind(Initializer.ParameterMap, TEXT("lilSmoothnessTex"));
		lilRefractionBlurSmoothnessSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilRefractionBlurSmoothnessSampler"));
		lilSmoothnessTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilSmoothnessTexSampler"));
		lilMetallicGlossMapParameter.Bind(Initializer.ParameterMap, TEXT("lilMetallicGlossMap"));
		lilMetallicGlossMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMetallicGlossMapSampler"));
		lilGlitterColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilGlitterColorTex"));
		lilGlitterColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilGlitterColorTexSampler"));
		lilGlitterShapeTexParameter.Bind(Initializer.ParameterMap, TEXT("lilGlitterShapeTex"));
		lilGlitterShapeTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilGlitterShapeTexSampler"));
		lilFurNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilFurNoiseMask"));
		lilFurNoiseMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilFurNoiseMaskSampler"));
		lilFurMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilFurMask"));
		lilFurMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilFurMaskSampler"));
		lilFurLengthMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilFurLengthMask"));
		lilFurLengthMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilFurLengthMaskSampler"));
		lilFurVectorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilFurVectorTex"));
		lilFurVectorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilFurVectorTexSampler"));
		lilDissolveMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveMask"));
		lilDissolveMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveMaskSampler"));
		lilDissolveNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveNoiseMask"));
		lilDissolveNoiseMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveNoiseMaskSampler"));
		lilMain2ndDissolveMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndDissolveMask"));
		lilMain2ndDissolveMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndDissolveMaskSampler"));
		lilMain2ndDissolveNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndDissolveNoiseMask"));
		lilMain2ndDissolveNoiseMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain2ndDissolveNoiseMaskSampler"));
		lilMain3rdDissolveMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdDissolveMask"));
		lilMain3rdDissolveMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdDissolveMaskSampler"));
		lilMain3rdDissolveNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdDissolveNoiseMask"));
		lilMain3rdDissolveNoiseMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMain3rdDissolveNoiseMaskSampler"));
		lilAlphaMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAlphaMask"));
		lilAlphaMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAlphaMaskSampler"));
		lilDitherTexParameter.Bind(Initializer.ParameterMap, TEXT("lilDitherTex"));
		lilDitherTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilDitherTexSampler"));
		lilEmissionTexParameter.Bind(Initializer.ParameterMap, TEXT("lilEmissionTex"));
		lilEmissionTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilEmissionTexSampler"));
		lilEmissionBlendMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilEmissionBlendMask"));
		lilEmissionBlendMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilEmissionBlendMaskSampler"));
		lilEmissionGradTexParameter.Bind(Initializer.ParameterMap, TEXT("lilEmissionGradTex"));
		lilEmissionGradTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilEmissionGradTexSampler"));
		lilEmission2ndTexParameter.Bind(Initializer.ParameterMap, TEXT("lilEmission2ndTex"));
		lilEmission2ndTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilEmission2ndTexSampler"));
		lilEmission2ndBlendMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilEmission2ndBlendMask"));
		lilEmission2ndBlendMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilEmission2ndBlendMaskSampler"));
		lilEmission2ndGradTexParameter.Bind(Initializer.ParameterMap, TEXT("lilEmission2ndGradTex"));
		lilEmission2ndGradTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilEmission2ndGradTexSampler"));
		lilAudioLinkTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkTexture"));
		lilAudioLinkLiveInputParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLiveInput"));
		lilAudioLinkTextureSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkTextureSampler"));
		lilAudioLinkMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkMask"));
		lilAudioLinkMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkMaskSampler"));
		lilAudioLinkLocalMapParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLocalMap"));
		lilAudioLinkLocalMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLocalMapSampler"));
	}

	/** Whether this permutation composites UE Reflection Captures in front of the sky. */
	bool UsesReflectionCaptures() const
	{
		return lilReflectionCaptureControlsParameter.IsBound();
	}

	void GetShaderBindings(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonMeshShaderElementData& ShaderElementData,
		FMeshDrawSingleShaderBindings& ShaderBindings) const
	{
		FMeshMaterialShader::GetShaderBindings(Scene, FeatureLevel, PrimitiveSceneProxy, MaterialRenderProxy, Material, ShaderElementData, ShaderBindings);
		if (GetUniformBufferParameter<FlilToonTemporalUniform>().IsBound() && ShaderElementData.TemporalUniform.IsValid())
			ShaderBindings.Add(GetUniformBufferParameter<FlilToonTemporalUniform>(), ShaderElementData.TemporalUniform);
		if (lilPipelineControlsParameter.IsBound()) ShaderBindings.Add(lilPipelineControlsParameter, ShaderElementData.PipelineControls);
		if (lilHDRPDirectionalLightColorParameter.IsBound()) ShaderBindings.Add(lilHDRPDirectionalLightColorParameter, ShaderElementData.HDRPDirectionalLightColor);
		if (lilHDRPDirectionalLightDirectionParameter.IsBound()) ShaderBindings.Add(lilHDRPDirectionalLightDirectionParameter, ShaderElementData.HDRPDirectionalLightDirection);
		if (lilPipelineFilmSlopeParameter.IsBound()) ShaderBindings.Add(lilPipelineFilmSlopeParameter, ShaderElementData.PipelineFilmShape.X);
		if (lilPipelineFilmToeParameter.IsBound()) ShaderBindings.Add(lilPipelineFilmToeParameter, ShaderElementData.PipelineFilmShape.Y);
		if (lilPipelineFilmShoulderParameter.IsBound()) ShaderBindings.Add(lilPipelineFilmShoulderParameter, ShaderElementData.PipelineFilmShape.Z);
		if (lilPipelineFilmBlackClipParameter.IsBound()) ShaderBindings.Add(lilPipelineFilmBlackClipParameter, ShaderElementData.PipelineFilmShape.W);
		if (lilPipelineFilmWhiteClipParameter.IsBound()) ShaderBindings.Add(lilPipelineFilmWhiteClipParameter, ShaderElementData.PipelineFilmWhiteClip);
		if (lilGemSkyLightParametersParameter.IsBound()) ShaderBindings.Add(lilGemSkyLightParametersParameter, ShaderElementData.GemSkyLightParameters);
		if (lilGemSkyLightColorParameter.IsBound()) ShaderBindings.Add(lilGemSkyLightColorParameter, ShaderElementData.GemSkyLightColor);
		if (lilPipelineOutputUniformParameter.IsBound())
		{
			check(ShaderElementData.PipelineOutputUniformBuffer.IsValid());
			ShaderBindings.Add(lilPipelineOutputUniformParameter, ShaderElementData.PipelineOutputUniformBuffer.GetReference());
		}
		if (lilEnvironmentUniformParameter.IsBound())
		{
			check(ShaderElementData.EnvironmentUniformBuffer.IsValid());
			ShaderBindings.Add(lilEnvironmentUniformParameter, ShaderElementData.EnvironmentUniformBuffer.GetReference());
		}
		if (lilEnvironmentControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilEnvironmentControlsParameter, ShaderElementData.EnvironmentControls);
		}
		if (lilEnvironmentSHBoostParameter.IsBound())
		{
			ShaderBindings.Add(lilEnvironmentSHBoostParameter, ShaderElementData.EnvironmentSHBoost);
		}
		if (AttenuationExportUniform.IsBound()) ShaderBindings.Add(AttenuationExportUniform, ShaderElementData.AttenuationExportUniform);
		if (AttenuationOutputUniform.IsBound()) ShaderBindings.Add(AttenuationOutputUniform, ShaderElementData.AttenuationOutputUniform);
		if (TemporalVisibleDepth.IsBound()) ShaderBindings.Add(TemporalVisibleDepth, ShaderElementData.TemporalVisibleDepth);
		if (AttenuationExportDepth.IsBound()) ShaderBindings.Add(AttenuationExportDepth, ShaderElementData.AttenuationExportDepth);
		if (AttenuationExportSceneDepth.IsBound()) ShaderBindings.Add(AttenuationExportSceneDepth, ShaderElementData.AttenuationExportSceneDepth);
		if (GetUniformBufferParameter<FlilToonShadowMapUniform>().IsBound() && ShaderElementData.ShadowMapUniformBuffer.IsValid())
			ShaderBindings.Add(GetUniformBufferParameter<FlilToonShadowMapUniform>(), ShaderElementData.ShadowMapUniformBuffer);
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);

		ShaderBindings.Add(lilShadowMapCasterControlsParameter, ShaderElementData.ShadowMapCasterControls);
		ShaderBindings.Add(lilShadowMapLightPositionParameter, ShaderElementData.ShadowMapLightPosition);
		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		if (lilReceiverLightingChannelMaskParameter.IsBound())
		{
			ShaderBindings.Add(
				lilReceiverLightingChannelMaskParameter,
				ShaderElementData.ReceiverLightingChannelMask);
		}
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		const FlilToonTextureBinding MainGradationTexture = GetlilToonTextureResource(RenderParameters.Textures.MainGradationTex, GWhiteTexture);
		const FlilToonTextureBinding MainColorAdjustMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.MainColorAdjustMask, GWhiteTexture);
		const FlilToonTextureBinding TriMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.TriMask, GWhiteTexture);
		const FlilToonTextureBinding Main2ndTexture = GetlilToonTextureResource(RenderParameters.Textures.Main2ndTex, GWhiteTexture);
		const FlilToonTextureBinding Main3rdTexture = GetlilToonTextureResource(RenderParameters.Textures.Main3rdTex, GWhiteTexture);
		const FlilToonTextureBinding Main2ndBlendMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.Main2ndBlendMask, GWhiteTexture);
		const FlilToonTextureBinding Main3rdBlendMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.Main3rdBlendMask, GWhiteTexture);
		const FlilToonTextureBinding ShadowStrengthMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.ShadowStrengthMask, GWhiteTexture);
		const FlilToonTextureBinding ShadowBlurMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.ShadowBlurMask, GWhiteTexture);
		const FlilToonTextureBinding ShadowBorderMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.ShadowBorderMask, GWhiteTexture);
		const FlilToonTextureBinding ShadowColorTexture = GetlilToonTextureResource(RenderParameters.Textures.ShadowColorTex, GWhiteTexture);
		const FlilToonTextureBinding Shadow2ndColorTexture = GetlilToonTextureResource(RenderParameters.Textures.Shadow2ndColorTex, GWhiteTexture);
		const FlilToonTextureBinding Shadow3rdColorTexture = GetlilToonTextureResource(RenderParameters.Textures.Shadow3rdColorTex, GWhiteTexture);
		const FlilToonTextureBinding NormalTexture = GetlilToonTextureResource(RenderParameters.Textures.NormalMap, GBlackTexture);
		const FlilToonTextureBinding Normal2ndTexture = GetlilToonTextureResource(RenderParameters.Textures.NormalMap2nd, GBlackTexture);
		const FlilToonTextureBinding Normal2ndScaleMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.NormalMap2ndScaleMask, GWhiteTexture);
		const FlilToonTextureBinding ParallaxTexture = GetlilToonTextureResource(RenderParameters.Textures.ParallaxMap, GBlackTexture);
		const FlilToonTextureBinding MatCapTexture = GetlilToonTextureResource(RenderParameters.Textures.MatCapTex, GWhiteTexture);
		const FlilToonTextureBinding MatCapBlendMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.MatCapBlendMask, GWhiteTexture);
		const FlilToonTextureBinding MatCapBumpTexture = GetlilToonTextureResource(RenderParameters.Textures.MatCapBumpMap, GBlackTexture);
		const FlilToonTextureBinding MatCap2ndTexture = GetlilToonTextureResource(RenderParameters.Textures.MatCap2ndTex, GWhiteTexture);
		const FlilToonTextureBinding MatCap2ndBlendMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.MatCap2ndBlendMask, GWhiteTexture);
		const FlilToonTextureBinding MatCap2ndBumpTexture = GetlilToonTextureResource(RenderParameters.Textures.MatCap2ndBumpMap, GBlackTexture);
		const FlilToonTextureBinding AnisotropyTangentTexture = GetlilToonTextureResource(RenderParameters.Textures.AnisotropyTangentMap, GBlackTexture);
		const FlilToonTextureBinding AnisotropyScaleMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AnisotropyScaleMask, GWhiteTexture);
		const FlilToonTextureBinding AnisotropyShiftNoiseTexture = GetlilToonTextureResource(RenderParameters.Textures.AnisotropyShiftNoiseMask, GBlackTexture);
		const FlilToonTextureBinding RimColorTexture = GetlilToonTextureResource(RenderParameters.Textures.RimColorTex, GWhiteTexture);
		const FlilToonTextureBinding RimShadeMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.RimShadeMask, GWhiteTexture);
		const FlilToonTextureBinding BacklightColorTexture = GetlilToonTextureResource(RenderParameters.Textures.BacklightColorTex, GWhiteTexture);
		const FlilToonTextureBinding ReflectionColorTexture = GetlilToonTextureResource(RenderParameters.Textures.ReflectionColorTex, GWhiteTexture);
		const FlilToonTextureBinding ReflectionCubeTexture = ShaderElementData.UnityCustomCube
			? FlilToonTextureBinding{ShaderElementData.UnityCustomCube, nullptr}
			: ShaderElementData.DrawOverrides.ReflectionCubeTextureOverride
			? GetlilToonTextureResource(ShaderElementData.DrawOverrides.ReflectionCubeTextureOverride, GBlackTextureCube)
			: GetlilToonTextureResource(RenderParameters.Textures.ReflectionCubeTex, GBlackTextureCube);
		const FlilToonTextureBinding SmoothnessTexture = GetlilToonTextureResource(RenderParameters.Textures.SmoothnessTex, GWhiteTexture);
		const FlilToonTextureBinding MetallicGlossTexture = GetlilToonTextureResource(RenderParameters.Textures.MetallicGlossMap, GWhiteTexture);
		const FlilToonTextureBinding GlitterColorTexture = GetlilToonTextureResource(RenderParameters.Textures.GlitterColorTex, GWhiteTexture);
		const FlilToonTextureBinding GlitterShapeTexture = GetlilToonTextureResource(RenderParameters.Textures.GlitterShapeTex, GWhiteTexture);
		const FlilToonTextureBinding FurNoiseMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.FurNoiseMask, GWhiteTexture);
		const FlilToonTextureBinding FurMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.FurMask, GWhiteTexture);
		const FlilToonTextureBinding FurLengthMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.FurLengthMask, GWhiteTexture);
		const FlilToonTextureBinding FurVectorTexture = GetlilToonTextureResource(RenderParameters.Textures.FurVectorTex, GBlackTexture);
		const FlilToonTextureBinding DissolveMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.DissolveMask, GWhiteTexture);
		const FlilToonTextureBinding DissolveNoiseTexture = GetlilToonTextureResource(RenderParameters.Textures.DissolveNoiseMask, GWhiteTexture);
		const FlilToonTextureBinding Main2ndDissolveMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.Main2ndDissolveMask, GWhiteTexture);
		const FlilToonTextureBinding Main2ndDissolveNoiseTexture = GetlilToonTextureResource(RenderParameters.Textures.Main2ndDissolveNoiseMask, GWhiteTexture);
		const FlilToonTextureBinding Main3rdDissolveMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.Main3rdDissolveMask, GWhiteTexture);
		const FlilToonTextureBinding Main3rdDissolveNoiseTexture = GetlilToonTextureResource(RenderParameters.Textures.Main3rdDissolveNoiseMask, GWhiteTexture);
		const FlilToonTextureBinding AlphaMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AlphaMask, GWhiteTexture);
		const FlilToonTextureBinding DitherTexture = GetlilToonTextureResource(RenderParameters.Textures.DitherTex, GWhiteTexture);
		const FlilToonTextureBinding EmissionTexture = GetlilToonTextureResource(RenderParameters.Textures.EmissionTex, GWhiteTexture);
		const FlilToonTextureBinding EmissionBlendMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.EmissionBlendMask, GWhiteTexture);
		const FlilToonTextureBinding EmissionGradTexture = GetlilToonTextureResource(RenderParameters.Textures.EmissionGradTex, GWhiteTexture);
		const FlilToonTextureBinding Emission2ndTexture = GetlilToonTextureResource(RenderParameters.Textures.Emission2ndTex, GWhiteTexture);
		const FlilToonTextureBinding Emission2ndBlendMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.Emission2ndBlendMask, GWhiteTexture);
		const FlilToonTextureBinding Emission2ndGradTexture = GetlilToonTextureResource(RenderParameters.Textures.Emission2ndGradTex, GWhiteTexture);
		const FlilToonTextureBinding AudioLinkMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkMask, GWhiteTexture);
		const FlilToonTextureBinding AudioLinkLocalMapTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkLocalMap, GBlackTexture);
		ShaderBindings.Add(lilSceneDepthUVFromViewportUVParameter, ShaderElementData.SceneDepthUVFromViewportUV);
		ShaderBindings.Add(lilUnityProbeControlsParameter, ShaderElementData.UnityProbeControls);
		ShaderBindings.Add(lilUnityProbePositionParameter, ShaderElementData.UnityProbePosition);
		ShaderBindings.Add(lilUnityProbeMinParameter, ShaderElementData.UnityProbeMin);
		ShaderBindings.Add(lilUnityProbeMaxParameter, ShaderElementData.UnityProbeMax);
		ShaderBindings.Add(lilUnityProbeHDRParameter, ShaderElementData.UnityProbeHDR);
		if (lilUnityProbeCube0Parameter.IsBound()) ShaderBindings.Add(lilUnityProbeCube0Parameter, ShaderElementData.UnityProbeCubes[0] ? ShaderElementData.UnityProbeCubes[0] : GBlackTextureCube->TextureRHI.GetReference());
		if (lilUnityProbeCube1Parameter.IsBound()) ShaderBindings.Add(lilUnityProbeCube1Parameter, ShaderElementData.UnityProbeCubes[1] ? ShaderElementData.UnityProbeCubes[1] : GBlackTextureCube->TextureRHI.GetReference());
		if (lilReflectionCaptureControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilReflectionCaptureControlsParameter, ShaderElementData.ReflectionCaptureControls);
			ShaderBindings.Add(lilReflectionCapturePositionHighAndRadiusParameter, ShaderElementData.ReflectionCapturePositionHighAndRadius);
			ShaderBindings.Add(lilReflectionCapturePositionLowAndShapeParameter, ShaderElementData.ReflectionCapturePositionLowAndShape);
			ShaderBindings.Add(lilReflectionCapturePropertiesParameter, ShaderElementData.ReflectionCaptureProperties);
			ShaderBindings.Add(lilReflectionCaptureOffsetParameter, ShaderElementData.ReflectionCaptureOffset);
			ShaderBindings.Add(lilReflectionCaptureBoxRow0Parameter, ShaderElementData.ReflectionCaptureBoxRow0);
			ShaderBindings.Add(lilReflectionCaptureBoxRow1Parameter, ShaderElementData.ReflectionCaptureBoxRow1);
			ShaderBindings.Add(lilReflectionCaptureBoxRow2Parameter, ShaderElementData.ReflectionCaptureBoxRow2);
		}
		// The black array has zero alpha, so an unused slot never hides the sky.
		if (lilReflectionCaptureCubemapParameter.IsBound()) ShaderBindings.Add(lilReflectionCaptureCubemapParameter,
			ShaderElementData.ReflectionCaptureCubemap ? ShaderElementData.ReflectionCaptureCubemap : GBlackCubeArrayTexture->TextureRHI.GetReference());
		ShaderBindings.Add(lilReferenceTargetControlsParameter, ShaderElementData.ReferenceTargetControls);
		ShaderBindings.Add(lilReferenceShadowControlsParameter, ShaderElementData.ReferenceShadowControls);
		ShaderBindings.Add(lilReferenceShadowMatrixParameter, ShaderElementData.ReferenceShadowMatrix);
		ShaderBindings.Add(lilReferenceShadowProjectionParameter, ShaderElementData.ReferenceShadowProjection);
		ShaderBindings.Add(lilUnityMainLightColorParameter, ShaderElementData.UnityMainLightColor);
		ShaderBindings.Add(lilUnityMainLightSHParameter, ShaderElementData.UnityMainLightSH);
		ShaderBindings.Add(lilUnityMainLightDirectionParameter, ShaderElementData.UnityMainLightDirection);
		if (lilReferenceShadowAtlasParameter.IsBound()) ShaderBindings.Add(lilReferenceShadowAtlasParameter, ShaderElementData.ReferenceShadowAtlasRHI ? ShaderElementData.ReferenceShadowAtlasRHI : GWhiteTexture->TextureRHI.GetReference());
		ShaderBindings.Add(lilUnityFogParameter, ShaderElementData.UnityFog);
		ShaderBindings.Add(lilSceneColorUVFromSvPositionParameter, ShaderElementData.SceneColorUVFromSvPosition);
		AddlilToonSceneColorBindings(
			ShaderBindings,
			lilSceneColorTextureParameter,
			lilSceneColorSamplerParameter,
			ShaderElementData);
		AddlilToonSceneShadowBindings(
			ShaderBindings,
			lilSceneShadowControlsParameter,
			lilSceneShadowBackendControlsParameter,
			lilSceneShadowUVFromViewportUVParameter,
			lilSceneDepthTextureParameter,
			lilSceneDepthSamplerParameter,
			lilSceneShadowRawTextureParameter,
			lilSceneShadowFilteredTextureParameter,
			lilSceneShadowEngineSpotTextureParameter,
			lilSceneShadowEngineCubeTextureParameter,
			lilSceneShadowSamplerParameter,
			lilRayTracingSceneParameter,
			ShaderElementData);
		ShaderBindings.Add(lilAlphaToCoverageParameter, ShaderElementData.AlphaToCoverage);
		AddlilToonPrimitiveTransformBindings(
			ShaderBindings,
			lilPrimitiveLocalToWorldParameter,
			lilPrimitiveDeterminantSignParameter,
			PrimitiveSceneProxy);
		if (lilPreControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilPreControlsParameter, ShaderElementData.DrawOverrides.PreControls);
		}
		if (lilMainLightColorParameter.IsBound())
		{
			ShaderBindings.Add(lilMainLightColorParameter, ShaderElementData.DrawOverrides.MainLightColor);
		}
		if (lilMainDirectLightColorParameter.IsBound())
		{
			ShaderBindings.Add(lilMainDirectLightColorParameter, ShaderElementData.DrawOverrides.MainDirectLightColor);
		}
		if (lilMainDirectSHLightColorParameter.IsBound())
		{
			ShaderBindings.Add(lilMainDirectSHLightColorParameter, ShaderElementData.DrawOverrides.MainDirectSHLightColor);
		}
		if (lilMainIndirectLightColorParameter.IsBound())
		{
			ShaderBindings.Add(lilMainIndirectLightColorParameter, ShaderElementData.DrawOverrides.MainIndirectLightColor);
		}
		if (lilMainLightDirectionAndCutoffParameter.IsBound())
		{
			ShaderBindings.Add(lilMainLightDirectionAndCutoffParameter, ShaderElementData.DrawOverrides.MainLightDirectionAndCutoff);
		}
		if (lilShadowMaskControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilShadowMaskControlsParameter, ShaderElementData.DrawOverrides.ShadowMaskControls);
		}
		if (lilReflectionControls2Parameter.IsBound())
		{
			ShaderBindings.Add(lilReflectionControls2Parameter, ShaderElementData.DrawOverrides.ReflectionControls2);
		}
		if (lilFurControls3Parameter.IsBound())
		{
			ShaderBindings.Add(lilFurControls3Parameter, ShaderElementData.DrawOverrides.FurControls3);
		}
		if (lilLightControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilLightControlsParameter, ShaderElementData.DrawOverrides.LightControls);
		}
		if (lilDebugControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilDebugControlsParameter, ShaderElementData.DrawOverrides.DebugControls);
		}
		if (lilMaterialFeatureMaskParameter.IsBound())
		{
			ShaderBindings.Add(lilMaterialFeatureMaskParameter, ShaderElementData.DrawOverrides.MaterialFeatureMask);
		}
		const FShaderUniformBufferParameter& AdditionalLightsParameter =
			GetUniformBufferParameter<FlilToonAdditionalLightRenderParameters>();
		if (AdditionalLightsParameter.IsBound())
		{
			check(ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer.IsValid());
			ShaderBindings.Add(
				AdditionalLightsParameter,
				ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer.GetReference());
		}
		AddlilToonTextureIfBound(ShaderBindings, lilMainTexParameter, lilMainTexSamplerParameter, MainTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMainGradationTexParameter, lilMainGradationTexSamplerParameter, MainGradationTexture, ElilToonSamplerSemantic::LinearClamp);
		AddlilToonTextureIfBound(ShaderBindings, lilMainColorAdjustMaskParameter, lilMainColorAdjustMaskSamplerParameter, MainColorAdjustMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilTriMaskParameter, lilTriMaskSamplerParameter, TriMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain2ndTexParameter, lilMain2ndTexSamplerParameter, Main2ndTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain3rdTexParameter, lilMain3rdTexSamplerParameter, Main3rdTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain2ndBlendMaskParameter, lilMain2ndBlendMaskSamplerParameter, Main2ndBlendMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain3rdBlendMaskParameter, lilMain3rdBlendMaskSamplerParameter, Main3rdBlendMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilShadowStrengthMaskParameter, lilShadowStrengthMaskSamplerParameter, ShadowStrengthMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilShadowBlurMaskParameter, lilShadowBlurMaskSamplerParameter, ShadowBlurMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilShadowBorderMaskParameter, lilShadowBorderMaskSamplerParameter, ShadowBorderMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilShadowColorTexParameter, lilShadowColorTexSamplerParameter, ShadowColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilShadow2ndColorTexParameter, lilShadow2ndColorTexSamplerParameter, Shadow2ndColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilShadow3rdColorTexParameter, lilShadow3rdColorTexSamplerParameter, Shadow3rdColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilNormalMapParameter, lilNormalMapSamplerParameter, NormalTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilNormalMap2ndParameter, lilNormalMap2ndSamplerParameter, Normal2ndTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilNormalMap2ndScaleMaskParameter, lilNormalMap2ndScaleMaskSamplerParameter, Normal2ndScaleMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilParallaxMapParameter, lilParallaxMapSamplerParameter, ParallaxTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMatCapTexParameter, lilMatCapTexSamplerParameter, MatCapTexture, ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonTextureIfBound(ShaderBindings, lilMatCapBlendMaskParameter, lilMatCapBlendMaskSamplerParameter, MatCapBlendMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMatCapBumpMapParameter, lilMatCapBumpMapSamplerParameter, MatCapBumpTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMatCap2ndTexParameter, lilMatCap2ndTexSamplerParameter, MatCap2ndTexture, ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonTextureIfBound(ShaderBindings, lilMatCap2ndBlendMaskParameter, lilMatCap2ndBlendMaskSamplerParameter, MatCap2ndBlendMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMatCap2ndBumpMapParameter, lilMatCap2ndBumpMapSamplerParameter, MatCap2ndBumpTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAnisotropyTangentMapParameter, lilAnisotropyTangentMapSamplerParameter, AnisotropyTangentTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAnisotropyScaleMaskParameter, lilAnisotropyScaleMaskSamplerParameter, AnisotropyScaleMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAnisotropyShiftNoiseMaskParameter, lilAnisotropyShiftNoiseMaskSamplerParameter, AnisotropyShiftNoiseTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilRimColorTexParameter, lilRimColorTexSamplerParameter, RimColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilRimShadeMaskParameter, lilRimShadeMaskSamplerParameter, RimShadeMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilBacklightColorTexParameter, lilBacklightColorTexSamplerParameter, BacklightColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilReflectionColorTexParameter, lilReflectionColorTexSamplerParameter, ReflectionColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilReflectionCubeTexParameter, lilReflectionCubeTexSamplerParameter, ReflectionCubeTexture, ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonTextureIfBound(ShaderBindings, lilSmoothnessTexParameter, lilSmoothnessTexSamplerParameter, SmoothnessTexture);
		if (lilRefractionBlurSmoothnessSamplerParameter.IsBound())
		{
			ShaderBindings.Add(lilRefractionBlurSmoothnessSamplerParameter,
				GetlilToonSamplerState(SmoothnessTexture, ElilToonSamplerSemantic::LinearRepeat));
		}
		AddlilToonTextureIfBound(ShaderBindings, lilMetallicGlossMapParameter, lilMetallicGlossMapSamplerParameter, MetallicGlossTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilGlitterColorTexParameter, lilGlitterColorTexSamplerParameter, GlitterColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilGlitterShapeTexParameter, lilGlitterShapeTexSamplerParameter, GlitterShapeTexture, ElilToonSamplerSemantic::LinearClamp);
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilFurNoiseMaskParameter,
			lilFurNoiseMaskSamplerParameter,
			FlilToonTextureBinding{ FurNoiseMaskTexture.TextureRHI, MainTexture.SamplerStateRHI });
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilFurMaskParameter,
			lilFurMaskSamplerParameter,
			FlilToonTextureBinding{ FurMaskTexture.TextureRHI, MainTexture.SamplerStateRHI });
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilFurLengthMaskParameter,
			lilFurLengthMaskSamplerParameter,
			FurLengthMaskTexture,
			ElilToonSamplerSemantic::LinearRepeat);
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilFurVectorTexParameter,
			lilFurVectorTexSamplerParameter,
			FurVectorTexture,
			ElilToonSamplerSemantic::LinearRepeat);
		AddlilToonTextureIfBound(ShaderBindings, lilDissolveMaskParameter, lilDissolveMaskSamplerParameter, DissolveMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilDissolveNoiseMaskParameter, lilDissolveNoiseMaskSamplerParameter, DissolveNoiseTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain2ndDissolveMaskParameter, lilMain2ndDissolveMaskSamplerParameter, Main2ndDissolveMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain2ndDissolveNoiseMaskParameter, lilMain2ndDissolveNoiseMaskSamplerParameter, Main2ndDissolveNoiseTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain3rdDissolveMaskParameter, lilMain3rdDissolveMaskSamplerParameter, Main3rdDissolveMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilMain3rdDissolveNoiseMaskParameter, lilMain3rdDissolveNoiseMaskSamplerParameter, Main3rdDissolveNoiseTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAlphaMaskParameter, lilAlphaMaskSamplerParameter, AlphaMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilDitherTexParameter, lilDitherTexSamplerParameter, DitherTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilEmissionTexParameter, lilEmissionTexSamplerParameter, EmissionTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilEmissionBlendMaskParameter, lilEmissionBlendMaskSamplerParameter, EmissionBlendMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilEmissionGradTexParameter, lilEmissionGradTexSamplerParameter, EmissionGradTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilEmission2ndTexParameter, lilEmission2ndTexSamplerParameter, Emission2ndTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilEmission2ndBlendMaskParameter, lilEmission2ndBlendMaskSamplerParameter, Emission2ndBlendMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilEmission2ndGradTexParameter, lilEmission2ndGradTexSamplerParameter, Emission2ndGradTexture);
		AddlilToonAudioLinkBindings(ShaderBindings, lilAudioLinkTextureParameter, lilAudioLinkTextureSamplerParameter, lilAudioLinkLocalMapParameter, lilAudioLinkLiveInputParameter, Scene, RenderParameters);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkMaskParameter, lilAudioLinkMaskSamplerParameter, AudioLinkMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkLocalMapParameter, lilAudioLinkLocalMapSamplerParameter, AudioLinkLocalMapTexture, ElilToonSamplerSemantic::TrilinearRepeat);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilPipelineControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightDirectionParameter);
	LAYOUT_FIELD(FShaderParameter, lilPipelineFilmSlopeParameter);
	LAYOUT_FIELD(FShaderParameter, lilPipelineFilmToeParameter);
	LAYOUT_FIELD(FShaderParameter, lilPipelineFilmShoulderParameter);
	LAYOUT_FIELD(FShaderParameter, lilPipelineFilmBlackClipParameter);
	LAYOUT_FIELD(FShaderParameter, lilPipelineFilmWhiteClipParameter);
	LAYOUT_FIELD(FShaderUniformBufferParameter, lilPipelineOutputUniformParameter);
	LAYOUT_FIELD(FShaderUniformBufferParameter, lilEnvironmentUniformParameter);
	LAYOUT_FIELD(FShaderParameter, lilEnvironmentControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilEnvironmentSHBoostParameter);
	LAYOUT_FIELD(FShaderUniformBufferParameter, AttenuationExportUniform);
	LAYOUT_FIELD(FShaderUniformBufferParameter, AttenuationOutputUniform);
	LAYOUT_FIELD(FShaderResourceParameter, TemporalVisibleDepth);
	LAYOUT_FIELD(FShaderResourceParameter, AttenuationExportDepth);
	LAYOUT_FIELD(FShaderResourceParameter, AttenuationExportSceneDepth);
	LAYOUT_FIELD(FShaderParameter, lilReceiverLightingChannelMaskParameter);
	LAYOUT_FIELD(FShaderParameter, lilPreControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilAlphaToCoverageParameter);
	LAYOUT_FIELD(FShaderParameter, lilPrimitiveLocalToWorldParameter);
	LAYOUT_FIELD(FShaderParameter, lilPrimitiveDeterminantSignParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainDirectLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainDirectSHLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainIndirectLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilShadowMapCasterControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilShadowMapLightPositionParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightDirectionAndCutoffParameter);
	LAYOUT_FIELD(FShaderParameter, lilShadowMaskControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionControls2Parameter);
	LAYOUT_FIELD(FShaderParameter, lilGemSkyLightParametersParameter);
	LAYOUT_FIELD(FShaderParameter, lilGemSkyLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilFurControls3Parameter);
	LAYOUT_FIELD(FShaderParameter, lilLightControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilDebugControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilMaterialFeatureMaskParameter);
	LAYOUT_FIELD(FShaderParameter, lilSceneDepthUVFromViewportUVParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityProbeControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityProbePositionParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityProbeMinParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityProbeMaxParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityProbeHDRParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilUnityProbeCube0Parameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilUnityProbeCube1Parameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCaptureControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCapturePositionHighAndRadiusParameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCapturePositionLowAndShapeParameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCapturePropertiesParameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCaptureOffsetParameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCaptureBoxRow0Parameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCaptureBoxRow1Parameter);
	LAYOUT_FIELD(FShaderParameter, lilReflectionCaptureBoxRow2Parameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilReflectionCaptureCubemapParameter);
	LAYOUT_FIELD(FShaderParameter, lilReferenceTargetControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilReferenceShadowControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilReferenceShadowMatrixParameter);
	LAYOUT_FIELD(FShaderParameter, lilReferenceShadowProjectionParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityMainLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityMainLightSHParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityMainLightDirectionParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilReferenceShadowAtlasParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityFogParameter);
	LAYOUT_FIELD(FShaderParameter, lilSceneColorUVFromSvPositionParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneColorTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneColorSamplerParameter);
	LAYOUT_FIELD(FShaderParameter, lilSceneShadowControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilSceneShadowBackendControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilSceneShadowUVFromViewportUVParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneDepthTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneDepthSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneShadowRawTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneShadowFilteredTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneShadowEngineSpotTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneShadowEngineCubeTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneShadowSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRayTracingSceneParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainGradationTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainGradationTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainColorAdjustMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainColorAdjustMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilTriMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilTriMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndBlendMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndBlendMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdBlendMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdBlendMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowStrengthMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowStrengthMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowBlurMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowBlurMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowBorderMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowBorderMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadow2ndColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadow2ndColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadow3rdColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadow3rdColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilNormalMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilNormalMapSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilNormalMap2ndParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilNormalMap2ndSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilNormalMap2ndScaleMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilNormalMap2ndScaleMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilParallaxMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilParallaxMapSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCapTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCapTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCapBlendMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCapBlendMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCapBumpMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCapBumpMapSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCap2ndTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCap2ndTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCap2ndBlendMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCap2ndBlendMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCap2ndBumpMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMatCap2ndBumpMapSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAnisotropyTangentMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAnisotropyTangentMapSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAnisotropyScaleMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAnisotropyScaleMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAnisotropyShiftNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAnisotropyShiftNoiseMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRimColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRimColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRimShadeMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRimShadeMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilBacklightColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilBacklightColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilReflectionColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilReflectionColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilReflectionCubeTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilReflectionCubeTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSmoothnessTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRefractionBlurSmoothnessSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilSmoothnessTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMetallicGlossMapParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMetallicGlossMapSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilGlitterColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilGlitterColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilGlitterShapeTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilGlitterShapeTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurNoiseMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurLengthMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurLengthMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurVectorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurVectorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveNoiseMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndDissolveMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndDissolveMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndDissolveNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain2ndDissolveNoiseMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdDissolveMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdDissolveMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdDissolveNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMain3rdDissolveNoiseMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAlphaMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAlphaMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDitherTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDitherTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmissionTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmissionTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmissionBlendMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmissionBlendMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmissionGradTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmissionGradTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmission2ndTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmission2ndTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmission2ndBlendMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmission2ndBlendMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmission2ndGradTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilEmission2ndGradTexSamplerParameter);
	LAYOUT_FIELD(FShaderParameter, lilAudioLinkLiveInputParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkTextureParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkTextureSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkLocalMapParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAudioLinkLocalMapSamplerParameter);
};
