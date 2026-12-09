#pragma once

#include "lilToonPlatformSupport.h"
#include "lilToonEngineShadow.h"
#include "lilToonMeshShaderBindings.h"
#include "RenderUtils.h"

class FlilToonFurVS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonFurVS, MeshMaterial);
	class FlilToonPrePassPermutation : SHADER_PERMUTATION_BOOL("LIL_FUR_PRE");
	using FPermutationDomain = TShaderPermutationDomain<FlilToonPrePassPermutation>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsGeometryRendering(Parameters.Platform) &&
			lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			IslilToonShaderHostMaterial(Parameters.MaterialParameters) &&
			IslilToonSupportedVertexFactory(Parameters.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("LILTOON_FUR_VS_BINDING_VERSION"), 4u);
		OutEnvironment.SetDefine(
			TEXT("MIN_MATERIAL_TEXCOORDS"),
			Get_lilToon_FurMaterialTexCoordCount(Parameters.VertexFactoryType));
		OutEnvironment.SetDefine(TEXT("LIL_FUR"), 1u);
		OutEnvironment.CompilerFlags.Add(CFLAG_VertexToGeometryShader);
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonFurVS() = default;
	FlilToonFurVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilPipelineControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPipelineControls"));
		lilHDRPDirectionalLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightColor"));
		lilHDRPDirectionalLightDirectionParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightDirection"));
		lilLightControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilLightControls"));
		lilFurVectorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilFurVectorTex"));
		lilFurVectorTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilFurVectorTexSampler"));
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
		const FlilToonTextureBinding FurVectorTexture = GetlilToonTextureResource(RenderParameters.Textures.FurVectorTex, GBlackTexture);
		ShaderBindings.Add(lilLightControlsParameter, ShaderElementData.DrawOverrides.LightControls);
		const FShaderUniformBufferParameter& FurTouchParameter =
			GetUniformBufferParameter<FlilToonFurTouchRenderParameters>();
		if (FurTouchParameter.IsBound())
		{
			check(ShaderElementData.DrawOverrides.FurTouchUniformBuffer.IsValid());
			ShaderBindings.Add(
				FurTouchParameter,
				ShaderElementData.DrawOverrides.FurTouchUniformBuffer.GetReference());
		}
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilFurVectorTexParameter,
			lilFurVectorTexSamplerParameter,
			FurVectorTexture,
			ElilToonSamplerSemantic::LinearRepeat);
		AddlilToonSamplerIfBound(ShaderBindings, lilMainTexSamplerParameter, MainTexture);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilPipelineControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightDirectionParameter);
	LAYOUT_FIELD(FShaderParameter, lilLightControlsParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurVectorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurVectorTexSamplerParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexSamplerParameter);
};

class FlilToonFurGS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonFurGS, MeshMaterial);
	class FlilToonPrePassPermutation : SHADER_PERMUTATION_BOOL("LIL_FUR_PRE");
	class FlilToonZClipPermutation : SHADER_PERMUTATION_BOOL("LIL_FUR_ZCLIP");
	using FPermutationDomain = TShaderPermutationDomain<
		FlilToonPrePassPermutation,
		FlilToonZClipPermutation>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		return FlilToonFurVS::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(
		const FMeshMaterialShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(
			TEXT("MIN_MATERIAL_TEXCOORDS"),
			Get_lilToon_FurMaterialTexCoordCount(Parameters.VertexFactoryType));
		OutEnvironment.SetDefine(TEXT("LIL_FUR"), 1u);
		OutEnvironment.SetCompileArgument(TEXT("PIPELINE_CONTAINS_GEOMETRYSHADER"), true);
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonFurGS() = default;
	FlilToonFurGS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilFurControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilFurControls3"));
		lilRenderStateControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls2"));
		lilFurLengthMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilFurLengthMask"));
		lilFurLengthMaskSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilFurLengthMaskSampler"));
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
		FMeshMaterialShader::GetShaderBindings(
			Scene,
			FeatureLevel,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			ShaderElementData,
			ShaderBindings);
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);
		const FlilToonMaterialRenderParameters& RenderParameters =
			ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding FurLengthMaskTexture =
			GetlilToonTextureResource(RenderParameters.Textures.FurLengthMask, GWhiteTexture);
		ShaderBindings.Add(lilFurControls3Parameter, ShaderElementData.DrawOverrides.FurControls3);
		ShaderBindings.Add(
			lilRenderStateControls2Parameter,
			ShaderElementData.DrawOverrides.RenderStateControls2);
		AddlilToonTextureIfBound(
			ShaderBindings,
			lilFurLengthMaskParameter,
			lilFurLengthMaskSamplerParameter,
			FurLengthMaskTexture,
			ElilToonSamplerSemantic::LinearRepeat);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilFurControls3Parameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls2Parameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurLengthMaskParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurLengthMaskSamplerParameter);
};

class FlilToonFurPS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonFurPS, MeshMaterial);
	class FlilToonPrePassPermutation : SHADER_PERMUTATION_BOOL("LIL_FUR_PRE");
	class FAttenuationExport : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_EXPORT");
	class FAttenuationMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_MSAA");
	class FAttenuationSceneMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_SCENE_MSAA");
	using FPermutationDomain = TShaderPermutationDomain<FlilToonPrePassPermutation, FAttenuationExport, FAttenuationMSAA, FAttenuationSceneMSAA>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if ((PermutationVector.Get<FAttenuationMSAA>() || PermutationVector.Get<FAttenuationSceneMSAA>()) && !PermutationVector.Get<FAttenuationExport>()) return false;
		if (PermutationVector.Get<FAttenuationExport>() && IsMobilePlatform(Parameters.Platform)) return false;
		return FlilToonFurVS::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(
			TEXT("MIN_MATERIAL_TEXCOORDS"),
			Get_lilToon_FurMaterialTexCoordCount(Parameters.VertexFactoryType));
		OutEnvironment.SetDefine(TEXT("LILTOON_FUR_PS_BINDING_VERSION"), 13u);
		OutEnvironment.SetDefine(TEXT("LIL_ENVIRONMENT_SUPPORTS_GI_VOLUME"), DoesPlatformSupportLumenGI(Parameters.Platform));
		OutEnvironment.SetDefine(TEXT("LIL_FUR"), 1u);
		// Scene shadows look up the engine's virtual shadow maps where the platform has them.
		SetlilToonEngineVirtualShadowMapDefines(Parameters.Platform, OutEnvironment);
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonFurPS() = default;
	FlilToonFurPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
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
		AttenuationExportDepth.Bind(Initializer.ParameterMap, TEXT("lilAttenuationDepth"));
		AttenuationExportSceneDepth.Bind(Initializer.ParameterMap, TEXT("lilAttenuationSceneDepth"));
		lilMainDirectLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainDirectLightColor"));
		lilMainDirectSHLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainDirectSHLightColor"));
		lilMainLightDirectionAndCutoffParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightDirectionAndCutoff"));
		lilFurControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilFurControls3"));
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
		// lil_common_input.ush shares scene-shadow sampling with the scene-color sampler.
		lilSceneColorSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilSceneColorSampler"));
		lilRayTracingSceneParameter.Bind(Initializer.ParameterMap, TEXT("lilRayTracingScene"));
		lilReferenceTargetControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceTargetControls"));
		lilMainTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTex"));
		lilMainTexSamplerParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTexSampler"));
		lilFurNoiseMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilFurNoiseMask"));
		lilFurMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilFurMask"));
		lilRimShadeMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilRimShadeMask"));
		lilShadowStrengthMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowStrengthMask"));
		lilShadowBlurMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowBlurMask"));
		lilShadowBorderMaskParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowBorderMask"));
		lilShadowColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowColorTex"));
		lilShadow2ndColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilShadow2ndColorTex"));
		lilShadow3rdColorTexParameter.Bind(Initializer.ParameterMap, TEXT("lilShadow3rdColorTex"));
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
		if (AttenuationExportUniform.IsBound()) ShaderBindings.Add(AttenuationExportUniform, ShaderElementData.AttenuationExportUniform);
		if (AttenuationOutputUniform.IsBound()) ShaderBindings.Add(AttenuationOutputUniform, ShaderElementData.AttenuationOutputUniform);
		if (AttenuationExportDepth.IsBound()) ShaderBindings.Add(AttenuationExportDepth, ShaderElementData.AttenuationExportDepth);
		if (AttenuationExportSceneDepth.IsBound()) ShaderBindings.Add(AttenuationExportSceneDepth, ShaderElementData.AttenuationExportSceneDepth);
		if (GetUniformBufferParameter<FlilToonShadowMapUniform>().IsBound() && ShaderElementData.ShadowMapUniformBuffer.IsValid())
			ShaderBindings.Add(GetUniformBufferParameter<FlilToonShadowMapUniform>(), ShaderElementData.ShadowMapUniformBuffer);
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);

		ShaderBindings.Add(lilReferenceTargetControlsParameter, ShaderElementData.ReferenceTargetControls);
		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		const FlilToonTextureBinding FurNoiseMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.FurNoiseMask, GWhiteTexture);
		const FlilToonTextureBinding FurMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.FurMask, GWhiteTexture);
		const FlilToonTextureBinding RimShadeMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.RimShadeMask, GWhiteTexture);
		ShaderBindings.Add(lilMainDirectLightColorParameter, ShaderElementData.DrawOverrides.MainDirectLightColor);
		ShaderBindings.Add(lilMainDirectSHLightColorParameter, ShaderElementData.DrawOverrides.MainDirectSHLightColor);
		ShaderBindings.Add(lilMainLightDirectionAndCutoffParameter, ShaderElementData.DrawOverrides.MainLightDirectionAndCutoff);
		ShaderBindings.Add(lilFurControls3Parameter, ShaderElementData.DrawOverrides.FurControls3);
		ShaderBindings.Add(lilLightControlsParameter, ShaderElementData.DrawOverrides.LightControls);
		const FShaderUniformBufferParameter& AdditionalLightsParameter =
			GetUniformBufferParameter<FlilToonAdditionalLightRenderParameters>();
		if (AdditionalLightsParameter.IsBound())
		{
			check(ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer.IsValid());
			ShaderBindings.Add(
				AdditionalLightsParameter,
				ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer.GetReference());
		}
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
			lilSceneColorSamplerParameter,
			lilRayTracingSceneParameter,
			ShaderElementData);
		AddlilToonTextureIfBound(ShaderBindings, lilMainTexParameter, lilMainTexSamplerParameter, MainTexture);
		if (FurNoiseMaskTexture.TextureRHI && lilFurNoiseMaskParameter.IsBound())
		{
			ShaderBindings.Add(lilFurNoiseMaskParameter, FurNoiseMaskTexture.TextureRHI);
		}
		if (FurMaskTexture.TextureRHI && lilFurMaskParameter.IsBound())
		{
			ShaderBindings.Add(lilFurMaskParameter, FurMaskTexture.TextureRHI);
		}
		if (RimShadeMaskTexture.TextureRHI && lilRimShadeMaskParameter.IsBound())
		{
			ShaderBindings.Add(lilRimShadeMaskParameter, RimShadeMaskTexture.TextureRHI);
		}
		// Fur uses the same material shadow ramp as Full, sharing MainTex's sampler.
		AddlilToonTextureIfBound(ShaderBindings, lilShadowStrengthMaskParameter, lilMainTexSamplerParameter,
			GetlilToonTextureResource(RenderParameters.Textures.ShadowStrengthMask, GWhiteTexture));
		AddlilToonTextureIfBound(ShaderBindings, lilShadowBlurMaskParameter, lilMainTexSamplerParameter,
			GetlilToonTextureResource(RenderParameters.Textures.ShadowBlurMask, GWhiteTexture));
		AddlilToonTextureIfBound(ShaderBindings, lilShadowBorderMaskParameter, lilMainTexSamplerParameter,
			GetlilToonTextureResource(RenderParameters.Textures.ShadowBorderMask, GWhiteTexture));
		AddlilToonTextureIfBound(ShaderBindings, lilShadowColorTexParameter, lilMainTexSamplerParameter,
			GetlilToonTextureResource(RenderParameters.Textures.ShadowColorTex, GWhiteTexture));
		AddlilToonTextureIfBound(ShaderBindings, lilShadow2ndColorTexParameter, lilMainTexSamplerParameter,
			GetlilToonTextureResource(RenderParameters.Textures.Shadow2ndColorTex, GWhiteTexture));
		AddlilToonTextureIfBound(ShaderBindings, lilShadow3rdColorTexParameter, lilMainTexSamplerParameter,
			GetlilToonTextureResource(RenderParameters.Textures.Shadow3rdColorTex, GWhiteTexture));
		AddlilToonSamplerIfBound(ShaderBindings, lilMainTexSamplerParameter, MainTexture);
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
	LAYOUT_FIELD(FShaderResourceParameter, AttenuationExportDepth);
	LAYOUT_FIELD(FShaderResourceParameter, AttenuationExportSceneDepth);
	LAYOUT_FIELD(FShaderParameter, lilReferenceTargetControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainDirectLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainDirectSHLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightDirectionAndCutoffParameter);
	LAYOUT_FIELD(FShaderParameter, lilFurControls3Parameter);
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
	LAYOUT_FIELD(FShaderResourceParameter, lilSceneColorSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRayTracingSceneParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexSamplerParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurNoiseMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilFurMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilRimShadeMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowStrengthMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowBlurMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowBorderMaskParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadowColorTexParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadow2ndColorTexParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilShadow3rdColorTexParameter);
};
