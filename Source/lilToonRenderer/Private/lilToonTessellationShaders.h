#pragma once

#include "lilToonPlatformSupport.h"
#include "lilToonMeshShaderBindings.h"

class FlilToonTessellationGS : public FMeshMaterialShader
{
public:
	DECLARE_INLINE_TYPE_LAYOUT(FlilToonTessellationGS, NonVirtual);

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsGeometryRendering(Parameters.Platform) &&
			lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			IslilToonShaderHostMaterial(Parameters.MaterialParameters) &&
			IslilToonSupportedVertexFactory(Parameters.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(
		const FMaterialShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("MIN_MATERIAL_TEXCOORDS"), 4u);
		OutEnvironment.SetDefine(TEXT("LIL_UE_TESSELLATION"), 1u);
		OutEnvironment.SetCompileArgument(TEXT("PIPELINE_CONTAINS_GEOMETRYSHADER"), true);
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	FlilToonTessellationGS() = default;
	explicit FlilToonTessellationGS(
		const FMeshMaterialShaderType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		lilUnityObjectAxesParameter.Bind(Initializer.ParameterMap, TEXT("lilUnityObjectAxes"));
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
	}
private:
	LAYOUT_FIELD(FShaderParameter, lilUnityObjectAxesParameter);
};
