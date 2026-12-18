#pragma once

#include "lilToonPlatformSupport.h"
#include "lilToonEngineShadow.h"
#include "lilToonTessellationShaders.h"
#include "RenderUtils.h"

class FlilToonOutlineGS final : public FlilToonTessellationGS
{
public:
	DECLARE_SHADER_TYPE(FlilToonOutlineGS, MeshMaterial);
	class FlilToonDeleteMeshClipPermutation : SHADER_PERMUTATION_BOOL("LIL_OUTLINE_DELETE_MESH_CLIP");
	using FPermutationDomain = TShaderPermutationDomain<FlilToonDeleteMeshClipPermutation>;
	using Super = FlilToonTessellationGS;
	FlilToonOutlineGS() = default;
	FlilToonOutlineGS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: Super(Initializer)
	{
	}
};

class FlilToonOutlineVS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonOutlineVS, MeshMaterial);

	class FlilToonDeleteMeshClipPermutation : SHADER_PERMUTATION_BOOL("LIL_OUTLINE_DELETE_MESH_CLIP");
	class FlilToonShaderProfilePermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_PROFILE", 2);
	class FlilToonTessellationPermutation : SHADER_PERMUTATION_BOOL("LIL_UE_TESSELLATION");
	class FTemporal : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_OUTPUT");
	using FPermutationDomain = TShaderPermutationDomain<FTemporal,
		FlilToonDeleteMeshClipPermutation,
		FlilToonShaderProfilePermutation,
		FlilToonTessellationPermutation>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FTemporal>() && (IsMobilePlatform(Parameters.Platform) || PermutationVector.Get<FlilToonTessellationPermutation>())) return false;
		if (PermutationVector.Get<FlilToonTessellationPermutation>() &&
			!lilToon::Platform::SupportsGeometryRendering(Parameters.Platform))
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
		OutEnvironment.SetDefine(TEXT("LILTOON_OUTLINE_VS_BINDING_VERSION"), 7u);
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		OutEnvironment.SetDefine(
			TEXT("LIL_UE_SHADER_PROFILE"),
			PermutationVector.Get<FlilToonShaderProfilePermutation>());
		if (PermutationVector.Get<FlilToonTessellationPermutation>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_VertexToGeometryShader);
		}
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonOutlineVS() = default;
	FlilToonOutlineVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilPipelineControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPipelineControls"));
		lilHDRPDirectionalLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightColor"));
		lilHDRPDirectionalLightDirectionParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightDirection"));
		lilRenderStateControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls2"));
		lilRenderStateControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls3"));
		lilOutlineWidthMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineWidthMask"));
		lilOutlineWidthMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineWidthMaskSampler"));
		lilOutlineVectorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineVectorTex"));
		lilOutlineVectorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineVectorTexSampler"));
		lilAudioLinkTextureParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkTexture"));
		lilAudioLinkLiveInputParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLiveInput"));
		lilAudioLinkTextureSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkTextureSampler"));
		lilAudioLinkMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkMask"));
		lilAudioLinkMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkMaskSampler"));
		lilAudioLinkLocalMapParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLocalMap"));
		lilAudioLinkLocalMapSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAudioLinkLocalMapSampler"));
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

		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		const FlilToonTextureBinding OutlineWidthMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.OutlineWidthMask, GWhiteTexture);
		const FlilToonTextureBinding OutlineVectorTexture = GetlilToonTextureResource(RenderParameters.Textures.OutlineVectorTex, GBlackTexture);
		const FlilToonTextureBinding AudioLinkMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkMask, GWhiteTexture);
		const FlilToonTextureBinding AudioLinkLocalMapTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkLocalMap, GBlackTexture);
		ShaderBindings.Add(lilRenderStateControls2Parameter, ShaderElementData.DrawOverrides.RenderStateControls2);
		ShaderBindings.Add(lilRenderStateControls3Parameter, ShaderElementData.DrawOverrides.RenderStateControls3);
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilOutlineWidthMaskParameter,
			lilOutlineWidthMaskSamplerParameter,
			OutlineWidthMaskTexture,
			ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonTextureIfBound(ShaderBindings, lilOutlineVectorTexParameter, lilOutlineVectorTexSamplerParameter, OutlineVectorTexture);
		AddlilToonAudioLinkBindings(ShaderBindings, lilAudioLinkTextureParameter, lilAudioLinkTextureSamplerParameter, lilAudioLinkLocalMapParameter, lilAudioLinkLiveInputParameter, Scene, RenderParameters);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkMaskParameter, lilAudioLinkMaskSamplerParameter, AudioLinkMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkLocalMapParameter, lilAudioLinkLocalMapSamplerParameter, AudioLinkLocalMapTexture, ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonSamplerIfBound(ShaderBindings, lilMainTexSamplerParameter, MainTexture);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilPipelineControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightDirectionParameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls2Parameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls3Parameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineWidthMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineWidthMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineVectorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineVectorTexSamplerParameter);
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

class FlilToonOutlinePS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonOutlinePS, MeshMaterial);

	class FlilToonInlineRayTracingSceneShadowPermutation : SHADER_PERMUTATION_BOOL("LIL_INLINE_RT_SHADOW");
	class FlilToonOpaqueCoveragePermutation : SHADER_PERMUTATION_BOOL("LIL_OPAQUE_COVERAGE");
	class FlilToonShaderProfilePermutation : SHADER_PERMUTATION_INT("LIL_UE_SHADER_PROFILE", 2);
	class FAttenuationExport : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_EXPORT");
	class FAttenuationMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_MSAA");
	class FAttenuationSceneMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_SCENE_MSAA");
	class FTemporal : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_OUTPUT");
	class FTemporalNoSurfaceDepth : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_NO_SURFACE_DEPTH");
	class FTemporalVelocity2D : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_VELOCITY_2D");
	class FTemporalDepthMode : SHADER_PERMUTATION_INT("LIL_TEMPORAL_DEPTH_MODE", 3);
	/**
	 * Discards what the color pass discards and outputs nothing: the draw into the early scene depth candidate.
	 * Only the outline of an Opaque material joins the candidate, so it is compiled with Opaque Coverage alone.
	 */
	class FDepthOnly : SHADER_PERMUTATION_BOOL("LIL_OUTLINE_DEPTH_ONLY");
	using FPermutationDomain = TShaderPermutationDomain<FTemporal,
		FlilToonInlineRayTracingSceneShadowPermutation,
		FlilToonOpaqueCoveragePermutation,
		FlilToonShaderProfilePermutation, FAttenuationExport, FAttenuationMSAA, FAttenuationSceneMSAA, FTemporalNoSurfaceDepth, FTemporalVelocity2D, FTemporalDepthMode,
		FDepthOnly>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (!PermutationVector.Get<FTemporal>() &&
			(PermutationVector.Get<FTemporalNoSurfaceDepth>() || PermutationVector.Get<FTemporalVelocity2D>() || PermutationVector.Get<FTemporalDepthMode>() != 0)) return false;
		if (PermutationVector.Get<FTemporalDepthMode>() != 0 && !PermutationVector.Get<FTemporalNoSurfaceDepth>()) return false;
		if (PermutationVector.Get<FTemporal>() && (IsMobilePlatform(Parameters.Platform) || PermutationVector.Get<FAttenuationExport>() || PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>())) return false;
		if ((PermutationVector.Get<FAttenuationMSAA>() || PermutationVector.Get<FAttenuationSceneMSAA>()) && !PermutationVector.Get<FAttenuationExport>()) return false;
		if (PermutationVector.Get<FAttenuationExport>() && IsMobilePlatform(Parameters.Platform)) return false;
		if (PermutationVector.Get<FAttenuationExport>() && PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>()) return false;
		if (PermutationVector.Get<FDepthOnly>() &&
			(!lilToon::Platform::AllowsEarlySceneDepth(Parameters.Platform) || PermutationVector.Get<FTemporal>() ||
			 PermutationVector.Get<FAttenuationExport>() || PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>() ||
			 !PermutationVector.Get<FlilToonOpaqueCoveragePermutation>())) return false;

		if (PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>() &&
			!Is_lilToon_InlineRayTracingSceneShadowPermutationSupported(Parameters.Platform))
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
		// Prevent cached shaders from deserializing an older C++ resource-binding layout.
		OutEnvironment.SetDefine(TEXT("LILTOON_OUTLINE_PS_BINDING_VERSION"), 10u);
		OutEnvironment.SetDefine(TEXT("LIL_ENVIRONMENT_SUPPORTS_GI_VOLUME"), DoesPlatformSupportLumenGI(Parameters.Platform));
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		OutEnvironment.SetDefine(
			TEXT("LIL_UE_SHADER_PROFILE"),
			PermutationVector.Get<FlilToonShaderProfilePermutation>());
		if (PermutationVector.Get<FlilToonInlineRayTracingSceneShadowPermutation>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);
			OutEnvironment.CompilerFlags.Add(CFLAG_ForceBindful);
		}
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

	FlilToonOutlinePS() = default;
	FlilToonOutlinePS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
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
		lilMainDirectLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainDirectLightColor"));
		AttenuationExportUniform.Bind(Initializer.ParameterMap, TEXT("lilAttenuationExport"));
		AttenuationOutputUniform.Bind(Initializer.ParameterMap, TEXT("lilAttenuationOutput"));
		TemporalVisibleDepth.Bind(Initializer.ParameterMap, TEXT("lilTemporalVisibleDepth"));
		AttenuationExportDepth.Bind(Initializer.ParameterMap, TEXT("lilAttenuationDepth"));
		AttenuationExportSceneDepth.Bind(Initializer.ParameterMap, TEXT("lilAttenuationSceneDepth"));
		lilMainLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightColor"));
		lilMainLightDirectionAndCutoffParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightDirectionAndCutoff"));
		lilOutlineControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineControls2"));
		lilLightControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilLightControls"));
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
		lilAlphaToCoverageParameter.Bind(Initializer.ParameterMap, TEXT("lilAlphaToCoverage"));
		lilReferenceTargetControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceTargetControls"));
		lilMainTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTex"));
		lilMainTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTexSampler"));
		lilOutlineWidthMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineWidthMask"));
		lilOutlineWidthMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineWidthMaskSampler"));
		lilOutlineColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineColorTex"));
		lilOutlineColorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilOutlineColorTexSampler"));
		lilDissolveMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveMask"));
		lilDissolveMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveMaskSampler"));
		lilDissolveNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveNoiseMask"));
		lilDissolveNoiseMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilDissolveNoiseMaskSampler"));
		lilAlphaMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilAlphaMask"));
		lilAlphaMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilAlphaMaskSampler"));
		lilDitherTexParameter.Bind(Initializer.ParameterMap, TEXT("lilDitherTex"));
		lilDitherTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilDitherTexSampler"));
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
		if (lilMainDirectLightColorParameter.IsBound())
		{
			ShaderBindings.Add(lilMainDirectLightColorParameter, ShaderElementData.DrawOverrides.MainDirectLightColor);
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

		ShaderBindings.Add(lilAlphaToCoverageParameter, ShaderElementData.AlphaToCoverage);
		ShaderBindings.Add(lilReferenceTargetControlsParameter, ShaderElementData.ReferenceTargetControls);
		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		const FlilToonTextureBinding OutlineWidthMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.OutlineWidthMask, GWhiteTexture);
		const FlilToonTextureBinding OutlineColorTexture = GetlilToonTextureResource(RenderParameters.Textures.OutlineColorTex, GWhiteTexture);
		const FlilToonTextureBinding DissolveMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.DissolveMask, GWhiteTexture);
		const FlilToonTextureBinding DissolveNoiseTexture = GetlilToonTextureResource(RenderParameters.Textures.DissolveNoiseMask, GWhiteTexture);
		const FlilToonTextureBinding AlphaMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AlphaMask, GWhiteTexture);
		const FlilToonTextureBinding DitherTexture = GetlilToonTextureResource(RenderParameters.Textures.DitherTex, GWhiteTexture);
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
		if (lilMainLightColorParameter.IsBound())
		{
			ShaderBindings.Add(lilMainLightColorParameter, ShaderElementData.DrawOverrides.MainLightColor);
		}
		if (lilMainLightDirectionAndCutoffParameter.IsBound())
		{
			ShaderBindings.Add(lilMainLightDirectionAndCutoffParameter, ShaderElementData.DrawOverrides.MainLightDirectionAndCutoff);
		}
		if (lilOutlineControls2Parameter.IsBound())
		{
			ShaderBindings.Add(lilOutlineControls2Parameter, ShaderElementData.DrawOverrides.OutlineControls2);
		}
		if (lilLightControlsParameter.IsBound())
		{
			ShaderBindings.Add(lilLightControlsParameter, ShaderElementData.DrawOverrides.LightControls);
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
		AddlilToonTextureIfBound(ShaderBindings, lilOutlineWidthMaskParameter, lilOutlineWidthMaskSamplerParameter, OutlineWidthMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilOutlineColorTexParameter, lilOutlineColorTexSamplerParameter, OutlineColorTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilDissolveMaskParameter, lilDissolveMaskSamplerParameter, DissolveMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilDissolveNoiseMaskParameter, lilDissolveNoiseMaskSamplerParameter, DissolveNoiseTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAlphaMaskParameter, lilAlphaMaskSamplerParameter, AlphaMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilDitherTexParameter, lilDitherTexSamplerParameter, DitherTexture);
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
	LAYOUT_FIELD(FShaderParameter, lilMainDirectLightColorParameter);
	LAYOUT_FIELD(FShaderUniformBufferParameter, AttenuationExportUniform);
	LAYOUT_FIELD(FShaderUniformBufferParameter, AttenuationOutputUniform);
	LAYOUT_FIELD(FShaderResourceParameter, TemporalVisibleDepth);
	LAYOUT_FIELD(FShaderResourceParameter, AttenuationExportDepth);
	LAYOUT_FIELD(FShaderResourceParameter, AttenuationExportSceneDepth);
	LAYOUT_FIELD(FShaderParameter, lilAlphaToCoverageParameter);
	LAYOUT_FIELD(FShaderParameter, lilReferenceTargetControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightDirectionAndCutoffParameter);
	LAYOUT_FIELD(FShaderParameter, lilOutlineControls2Parameter);
	LAYOUT_FIELD(FShaderParameter, lilLightControlsParameter);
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
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineWidthMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineWidthMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilOutlineColorTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDissolveNoiseMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAlphaMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilAlphaMaskSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDitherTexParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilDitherTexSamplerParameter);
};
