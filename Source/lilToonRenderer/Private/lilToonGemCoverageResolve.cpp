#include "lilToonGemCoverageResolve.h"
#include "lilToonPlatformSupport.h"

#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "lilToonRenderResources.h"

class FlilToonGemCoverageResolvePS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonGemCoverageResolvePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonGemCoverageResolvePS, FGlobalShader);
	class FSampleCount : SHADER_PERMUTATION_SPARSE_INT("LIL_GEM_SAMPLES", 1, 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FSampleCount>;
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GemColor)
		SHADER_PARAMETER(uint32, PreserveAlpha)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GemMask)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, GemColorMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, GemMaskMS)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonGemCoverageResolvePS,
	"/Plugin/lilToonUE/Private/lilToonGemCoverageResolve.usf", "MainPS", SF_Pixel);

void AddlilToonGemCoverageResolvePass(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, FlilToonViewResources& Resources)
{
	check(Resources.lilStencilMaskMSAA.IsValid());
	const uint8 Samples = Resources.lilColorMSAA.Target->Desc.NumSamples;
	FlilToonGemCoverageResolvePS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonGemCoverageResolvePS::FSampleCount>(Samples);
	TShaderMapRef<FlilToonGemCoverageResolvePS> Shader(View.ShaderMap, Permutation);
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonGemCoverageResolvePS::FParameters>();
	Parameters->GemColor = Resources.lilColorMSAA.Target;
	Parameters->PreserveAlpha = Resources.bReferenceTarget ? 1u : 0u;
	Parameters->GemMask = Resources.lilStencilMaskMSAA.Target;
	Parameters->GemColorMS = Resources.lilColorMSAA.Target;
	Parameters->GemMaskMS = Resources.lilStencilMaskMSAA.Target;
	FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Resources.lilTextureExtent,
		Resources.lilColorMSAA.Target->Desc.Format, FClearValueBinding::Transparent, TexCreate_RenderTargetable | TexCreate_ShaderResource);
	FRDGTextureRef Resolved = GraphBuilder.CreateTexture(Desc, TEXT("lilToon.GemCompositeCoverage"));
	Parameters->RenderTargets[0] = FRenderTargetBinding(Resolved, ERenderTargetLoadAction::ENoAction);
	ClearUnusedGraphResources(Shader, Parameters);
	FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap,
		RDG_EVENT_NAME("lilToon.GemCoverageResolve %dx", Samples), Shader, Parameters,
		FIntRect(FIntPoint::ZeroValue, Resources.lilTextureExtent));
	Resources.lilColor = Resolved;
}

class FlilToonGemColorSpacePS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonGemColorSpacePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonGemColorSpacePS, FGlobalShader);
	class FSampleCount : SHADER_PERMUTATION_SPARSE_INT("LIL_GEM_SAMPLES", 1, 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FSampleCount>;
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GemColor)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, GemColorMS)
		SHADER_PARAMETER(uint32, ToGamma)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}
};
IMPLEMENT_GLOBAL_SHADER(FlilToonGemColorSpacePS,
	"/Plugin/lilToonUE/Private/lilToonGemColorSpace.usf", "MainPS", SF_Pixel);

void AddlilToonGemColorSpacePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FlilToonViewResources& Resources, const bool bToGamma, const bool bResolved)
{
	FRDGTextureRef Color = bResolved ? Resources.lilColor : Resources.lilColorMSAA.Target;
	FlilToonGemColorSpacePS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonGemColorSpacePS::FSampleCount>(Color->Desc.NumSamples);
	TShaderMapRef<FlilToonGemColorSpacePS> Shader(View.ShaderMap, Permutation);
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonGemColorSpacePS::FParameters>();
	Parameters->GemColor = Color;
	Parameters->GemColorMS = Color;
	Parameters->ToGamma = (bToGamma ? 1u : 0u) | (Resources.bReferenceTarget ? 2u : 0u);
	FRDGTextureRef Converted = GraphBuilder.CreateTexture(Color->Desc, TEXT("lilToon.GemColorSpace"));
	Parameters->RenderTargets[0] = FRenderTargetBinding(Converted, ERenderTargetLoadAction::ENoAction);
	ClearUnusedGraphResources(Shader, Parameters);
	FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap,
		RDG_EVENT_NAME("lilToon.GemColorSpace %s", bToGamma ? TEXT("Gamma") : TEXT("Linear")),
		Shader, Parameters, FIntRect(FIntPoint::ZeroValue, Color->Desc.Extent));
	// Keep the existing render-target identity used by subsequent mesh passes and resolves.
	AddCopyTexturePass(GraphBuilder, Converted, Color);
}
