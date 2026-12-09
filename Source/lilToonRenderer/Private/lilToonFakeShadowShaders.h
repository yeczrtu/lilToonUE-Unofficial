#pragma once

#include "lilToonPlatformSupport.h"
#include "lilToonEngineShadow.h"
#include "lilToonMeshShaderBindings.h"

class FlilToonFakeShadowVS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonFakeShadowVS, MeshMaterial);

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			IslilToonShaderHostMaterial(Parameters.MaterialParameters) &&
			IslilToonSupportedVertexFactory(Parameters.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("LILTOON_FAKESHADOW_VS_BINDING_VERSION"), 5u);
		OutEnvironment.SetDefine(TEXT("MIN_MATERIAL_TEXCOORDS"), 4u);
		OutEnvironment.SetDefine(TEXT("LIL_UE_ANDROID_UV_ACCESS"), lilToon::Platform::IsAndroid(Parameters.Platform));
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonFakeShadowVS() = default;
	FlilToonFakeShadowVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilPipelineControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilPipelineControls"));
		lilHDRPDirectionalLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightColor"));
		lilHDRPDirectionalLightDirectionParameter.Bind(Initializer.ParameterMap, TEXT("lilHDRPDirectionalLightDirection"));
		lilEnvironmentUniformParameter.Bind(Initializer.ParameterMap, TEXT("lilToonEnvironment"));
		lilEnvironmentControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilEnvironmentControls"));
		lilEnvironmentSHBoostParameter.Bind(Initializer.ParameterMap, TEXT("lilEnvironmentSHBoost"));
		lilMainDirectLightColorParameter.Bind(Initializer.ParameterMap, TEXT("lilMainDirectLightColor"));
		lilMainLightDirectionAndCutoffParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightDirectionAndCutoff"));
		lilRenderStateControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls2"));
		lilRenderStateControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls3"));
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
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);

		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		ShaderBindings.Add(lilMainLightDirectionAndCutoffParameter, ShaderElementData.DrawOverrides.MainLightDirectionAndCutoff);
		ShaderBindings.Add(lilRenderStateControls2Parameter, ShaderElementData.DrawOverrides.RenderStateControls2);
		ShaderBindings.Add(lilRenderStateControls3Parameter, ShaderElementData.DrawOverrides.RenderStateControls3);
		AddlilToonSamplerIfBound(ShaderBindings, lilMainTexSamplerParameter, MainTexture);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilPipelineControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilHDRPDirectionalLightDirectionParameter);
	LAYOUT_FIELD(FShaderUniformBufferParameter, lilEnvironmentUniformParameter);
	LAYOUT_FIELD(FShaderParameter, lilEnvironmentControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilEnvironmentSHBoostParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainDirectLightColorParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightDirectionAndCutoffParameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls2Parameter);
	LAYOUT_FIELD(FShaderParameter, lilRenderStateControls3Parameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexSamplerParameter);
};

class FlilToonFakeShadowPS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonFakeShadowPS, MeshMaterial);
	class FAttenuationExport : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_EXPORT");
	class FAttenuationMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_MSAA");
	class FAttenuationSceneMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_SCENE_MSAA");
	using FPermutationDomain = TShaderPermutationDomain<FAttenuationExport, FAttenuationMSAA, FAttenuationSceneMSAA>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain Permutation(Parameters.PermutationId);
		const bool bExport = Permutation.Get<FAttenuationExport>();
		if (!bExport && (Permutation.Get<FAttenuationMSAA>() || Permutation.Get<FAttenuationSceneMSAA>())) return false;
		if (bExport && IsMobilePlatform(Parameters.Platform)) return false;
		return FlilToonFakeShadowVS::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("MIN_MATERIAL_TEXCOORDS"), 4u);
		OutEnvironment.SetDefine(TEXT("LIL_UE_ANDROID_UV_ACCESS"), lilToon::Platform::IsAndroid(Parameters.Platform));
		OutEnvironment.SetDefine(TEXT("LILTOON_FAKESHADOW_PS_BINDING_VERSION"), 5u);
		// Scene shadows look up the engine's virtual shadow maps where the platform has them.
		SetlilToonEngineVirtualShadowMapDefines(Parameters.Platform, OutEnvironment);
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonFakeShadowPS() = default;
	FlilToonFakeShadowPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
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
		ShadowAtlas.Bind(Initializer.ParameterMap, TEXT("lilSceneShadowRawTexture"));
		lilReferenceTargetControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilReferenceTargetControls"));
		lilMainTexParameter.Bind(Initializer.ParameterMap, TEXT("lilMainTex"));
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
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);

		if (AttenuationExportUniform.IsBound()) ShaderBindings.Add(AttenuationExportUniform, ShaderElementData.AttenuationExportUniform);
		if (AttenuationOutputUniform.IsBound()) ShaderBindings.Add(AttenuationOutputUniform, ShaderElementData.AttenuationOutputUniform);
		if (AttenuationExportDepth.IsBound()) ShaderBindings.Add(AttenuationExportDepth, ShaderElementData.AttenuationExportDepth);
		if (AttenuationExportSceneDepth.IsBound()) ShaderBindings.Add(AttenuationExportSceneDepth, ShaderElementData.AttenuationExportSceneDepth);
		if (ShadowAtlas.IsBound()) ShaderBindings.Add(ShadowAtlas, ShaderElementData.SceneShadowRawTextureRHI);
		if (GetUniformBufferParameter<FlilToonShadowMapUniform>().IsBound())
			ShaderBindings.Add(GetUniformBufferParameter<FlilToonShadowMapUniform>(), ShaderElementData.ShadowMapUniformBuffer);
		ShaderBindings.Add(lilReferenceTargetControlsParameter, ShaderElementData.ReferenceTargetControls);
		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		AddlilToonTextureIfBound(ShaderBindings, lilMainTexParameter, lilMainTexSamplerParameter, MainTexture);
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
	LAYOUT_FIELD(FShaderResourceParameter, ShadowAtlas);
	LAYOUT_FIELD(FShaderParameter, lilReferenceTargetControlsParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexParameter);
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
	LAYOUT_FIELD(FShaderResourceParameter, lilMainTexSamplerParameter);
};
