#pragma once

#include "lilToonPlatformSupport.h"
#include "lilToonTessellationShaders.h"

class FlilToonDepthGS final : public FlilToonTessellationGS
{
public:
	DECLARE_SHADER_TYPE(FlilToonDepthGS, MeshMaterial);
	using Super = FlilToonTessellationGS;
	FlilToonDepthGS() = default;
	FlilToonDepthGS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: Super(Initializer)
	{
		ShadowMapCasterControls.Bind(Initializer.ParameterMap, TEXT("lilShadowMapCasterControls"));
	}
	void GetShaderBindings(const FScene* Scene, ERHIFeatureLevel::Type FeatureLevel,
		const FPrimitiveSceneProxy* Proxy, const FMaterialRenderProxy& MaterialProxy,
		const FMaterial& Material, const FlilToonMeshShaderElementData& Element,
		FMeshDrawSingleShaderBindings& ShaderBindings) const
	{
		Super::GetShaderBindings(Scene, FeatureLevel, Proxy, MaterialProxy, Material, Element, ShaderBindings);
		ShaderBindings.Add(ShadowMapCasterControls, Element.ShadowMapCasterControls);
	}
private:
	LAYOUT_FIELD(FShaderParameter, ShadowMapCasterControls);
};

/**
 * Writes the material's ambient occlusion receive strength (lilToonPassAmbientOcclusionReceive.usf). It reads no
 * interpolant, so it pairs with the vertex stages of the Depth, the Outline and the Fur pass.
 */
class FlilToonAmbientOcclusionReceivePS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonAmbientOcclusionReceivePS, MeshMaterial);

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			IslilToonShaderHostMaterial(Parameters.MaterialParameters) &&
			IslilToonSupportedVertexFactory(Parameters.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(Parameters);
	}

	FlilToonAmbientOcclusionReceivePS() = default;
	FlilToonAmbientOcclusionReceivePS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilAmbientOcclusionReceiveParameter.Bind(Initializer.ParameterMap, TEXT("lilAmbientOcclusionReceive"));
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
		ShaderBindings.Add(lilAmbientOcclusionReceiveParameter, ShaderElementData.GetRenderParameters().AmbientOcclusionReceive);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilAmbientOcclusionReceiveParameter);
};

class FlilToonDepthVS final : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonDepthVS, MeshMaterial);
	class FlilToonTessellationPermutation : SHADER_PERMUTATION_BOOL("LIL_UE_TESSELLATION");
	class FlilToonSceneShadowCasterPermutation : SHADER_PERMUTATION_BOOL("LIL_SCENE_SHADOW_CASTER");
	using FPermutationDomain = TShaderPermutationDomain<
		FlilToonTessellationPermutation,
		FlilToonSceneShadowCasterPermutation>;

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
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
		OutEnvironment.SetDefine(TEXT("LILTOON_DEPTH_VS_BINDING_VERSION"), 2u);
		OutEnvironment.SetDefine(TEXT("MIN_MATERIAL_TEXCOORDS"), 4u);
		OutEnvironment.SetDefine(TEXT("LIL_UE_ANDROID_UV_ACCESS"), lilToon::Platform::IsAndroid(Parameters.Platform));
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FlilToonTessellationPermutation>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_VertexToGeometryShader);
		}
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonDepthVS() = default;
	FlilToonDepthVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
		lilShadowMapCasterControlsParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowMapCasterControls"));
		lilShadowMapLightPositionParameter.Bind(Initializer.ParameterMap, TEXT("lilShadowMapLightPosition"));
		lilMainLightDirectionAndCutoffParameter.Bind(Initializer.ParameterMap, TEXT("lilMainLightDirectionAndCutoff"));
		lilRenderStateControls2Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls2"));
		lilRenderStateControls3Parameter.Bind(Initializer.ParameterMap, TEXT("lilRenderStateControls3"));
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
		AddlilToonMaterialUniformBuffer(
			ShaderBindings,
			GetUniformBufferParameter<FlilToonMaterialShaderParameters>(),
			ShaderElementData);
		AddlilToonUnityObjectAxes(ShaderBindings, lilUnityObjectAxesParameter, ShaderElementData);
		ShaderBindings.Add(lilShadowMapCasterControlsParameter, ShaderElementData.ShadowMapCasterControls);
		ShaderBindings.Add(lilShadowMapLightPositionParameter, ShaderElementData.ShadowMapLightPosition);
		const FlilToonMaterialRenderParameters& RenderParameters = ShaderElementData.GetRenderParameters();
		const FlilToonTextureBinding MainTexture = GetlilToonMainTextureResource(RenderParameters.Textures.MainTex);
		const FlilToonTextureBinding AudioLinkMaskTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkMask, GWhiteTexture);
		const FlilToonTextureBinding AudioLinkLocalMapTexture = GetlilToonTextureResource(RenderParameters.Textures.AudioLinkLocalMap, GBlackTexture);
		if (lilMainLightDirectionAndCutoffParameter.IsBound())
		{
			ShaderBindings.Add(
				lilMainLightDirectionAndCutoffParameter,
				ShaderElementData.DrawOverrides.MainLightDirectionAndCutoff);
		}
		ShaderBindings.Add(lilRenderStateControls2Parameter, ShaderElementData.DrawOverrides.RenderStateControls2);
		ShaderBindings.Add(lilRenderStateControls3Parameter, ShaderElementData.DrawOverrides.RenderStateControls3);
		AddlilToonAudioLinkBindings(ShaderBindings, lilAudioLinkTextureParameter, lilAudioLinkTextureSamplerParameter, lilAudioLinkLocalMapParameter, lilAudioLinkLiveInputParameter, Scene, RenderParameters);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkMaskParameter, lilAudioLinkMaskSamplerParameter, AudioLinkMaskTexture);
		AddlilToonTextureIfBound(ShaderBindings, lilAudioLinkLocalMapParameter, lilAudioLinkLocalMapSamplerParameter, AudioLinkLocalMapTexture, ElilToonSamplerSemantic::TrilinearRepeat);
		AddlilToonSamplerIfBound(ShaderBindings, lilMainTexSamplerParameter, MainTexture);
	}

private:
	LAYOUT_FIELD(FShaderParameter, lilShadowMapCasterControlsParameter);
	LAYOUT_FIELD(FShaderParameter, lilShadowMapLightPositionParameter);
	LAYOUT_FIELD(FShaderParameter, lilMainLightDirectionAndCutoffParameter);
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
