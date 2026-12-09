#include "lilToonShadowMap.h"
#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonRasterizerDrawListContext.h"

namespace
{
bool SupportsStandardShadowVF(const FVertexFactoryType* Type)
{
	return IslilToonSupportedVertexFactory(Type) ||
		(Type && FCString::Strcmp(Type->GetName(), TEXT("FInstancedStaticMeshVertexFactory")) == 0);
}
}

class FlilToonStandardShadowVS : public FMeshMaterialShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonStandardShadowVS, MeshMaterial);
	FlilToonStandardShadowVS() = default;
	FlilToonStandardShadowVS(const ShaderMetaType::CompiledShaderInitializerType& Init) : FMeshMaterialShader(Init) {}
	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& P)
	{
		return lilToon::Platform::SupportsDedicatedRendering(P.Platform) && P.MaterialParameters.MaterialDomain == MD_Surface &&
			!IsTranslucentBlendMode(P.MaterialParameters.BlendMode) && SupportsStandardShadowVF(P.VertexFactoryType) &&
			FMeshMaterialShader::ShouldCompilePermutation(P);
	}
	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& P, FShaderCompilerEnvironment& E)
	{
		FMeshMaterialShader::ModifyCompilationEnvironment(P,E);
		E.SetDefine(TEXT("SHADOW_DEPTH_SHADER"), 1);
	}
};
class FlilToonStandardShadowPS : public FlilToonStandardShadowVS
{
public:
	DECLARE_SHADER_TYPE(FlilToonStandardShadowPS, MeshMaterial);
	FlilToonStandardShadowPS() = default;
	FlilToonStandardShadowPS(const ShaderMetaType::CompiledShaderInitializerType& Init) : FlilToonStandardShadowVS(Init) {}
};
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonStandardShadowVS, TEXT("/Plugin/lilToonUE/Private/lilToonStandardShadow.usf"), TEXT("Main"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonStandardShadowPS, TEXT("/Plugin/lilToonUE/Private/lilToonStandardShadow.usf"), TEXT("Main"), SF_Pixel);

class FStandardShadowProcessor : public FMeshPassProcessor
{
public:
	FStandardShadowProcessor(const FScene* Scene, const FViewInfo& View, FMeshPassDrawListContext* Context,
		float InSlopeBias, float InConstantBias)
		: FMeshPassProcessor(TEXT("lilToonStandardShadow"), Scene, View.GetFeatureLevel(), &View, Context)
		, SlopeBias(InSlopeBias)
		, ConstantBias(InConstantBias) {}
	void AddMeshBatch(const FMeshBatch& Mesh, uint64 Mask, const FPrimitiveSceneProxy* Proxy, int32 Id = -1) override
	{
		if (!Mesh.CastShadow || !Mesh.VertexFactory || !Mesh.MaterialRenderProxy || !SupportsStandardShadowVF(Mesh.VertexFactory->GetType())) return;
		const FMaterialRenderProxy* Fallback = nullptr;
		const FMaterial& Material = Mesh.MaterialRenderProxy->GetMaterialWithFallback(FeatureLevel, Fallback);
		if (Material.GetMaterialDomain() != MD_Surface || IsTranslucentBlendMode(Material.GetBlendMode())) return;
		const FMaterialRenderProxy* MaterialProxy = Fallback ? Fallback : Mesh.MaterialRenderProxy;
		FMaterialShaderTypes Types;
		Types.AddShaderType<FlilToonStandardShadowVS>(); Types.AddShaderType<FlilToonStandardShadowPS>();
		FMaterialShaders MaterialShaders;
		if (!Material.TryGetShaders(Types, Mesh.VertexFactory->GetType(), MaterialShaders)) return;
		TMeshProcessorShaders<FlilToonStandardShadowVS, FlilToonStandardShadowPS> Shaders;
		MaterialShaders.TryGetVertexShader(Shaders.VertexShader); MaterialShaders.TryGetPixelShader(Shaders.PixelShader);
		FMeshMaterialShaderElementData Element;
		Element.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, Proxy, Mesh, Id, false);
		FMeshPassProcessorRenderState State;
		State.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
		State.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
		const auto Overrides = ComputeMeshOverrideSettings(Mesh);
		const auto Fill = ComputeMeshFillMode(Material, Overrides);
		const auto Cull = Proxy && Proxy->CastsShadowAsTwoSided() ? CM_None : ComputeMeshCullMode(Material, Overrides);
		FlilToonRasterizerDrawListContext Biased(*DrawListContext, SlopeBias, ConstantBias, true);
		TGuardValue<FMeshPassDrawListContext*> Guard(DrawListContext, &Biased);
		BuildMeshDrawCommands(Mesh, Mask, Proxy, *MaterialProxy, Material, State, Shaders, Fill, Cull,
			CalculateMeshStaticSortKey(Shaders.VertexShader, Shaders.PixelShader), EMeshPassFeatures::Default, Element);
	}
private:
	float SlopeBias;
	float ConstantBias;
};

void AddlilToonStandardShadowMesh(FMeshPassDrawListContext* Context, const FScene* Scene,
	const FViewInfo& View, const FMeshBatch& Mesh, const FPrimitiveSceneProxy* Proxy, int32 Id,
	float SlopeBias, float ConstantBias)
{
	FStandardShadowProcessor Processor(Scene, View, Context, SlopeBias, ConstantBias);
	Processor.AddMeshBatch(Mesh, ~0ull, Proxy, Id);
}
