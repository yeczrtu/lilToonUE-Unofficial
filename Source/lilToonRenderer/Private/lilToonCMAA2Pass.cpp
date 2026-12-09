#include "lilToonCMAA2Pass.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"
#include "lilToonRendererSettingsSnapshot.h"

namespace
{
constexpr int32 CMAA2OutputKernelSizeX = 14;
constexpr int32 CMAA2OutputKernelSizeY = 14;
constexpr int32 CMAA2OutputPixelCoverageX = CMAA2OutputKernelSizeX * 2;
constexpr int32 CMAA2OutputPixelCoverageY = CMAA2OutputKernelSizeY * 2;
constexpr int32 CMAA2ProcessCandidatesThreadCount = 128;
constexpr int32 CMAA2DeferredApplyThreadCount = 32;

TAutoConsoleVariable<int32> CVarCMAA2DebugEdges(
	TEXT("r.lilToon.CMAA2.DebugEdges"),
	0,
	TEXT("Shows CMAA2 detected edge data in the lilToon composite output for debugging."),
	ECVF_RenderThreadSafe);

#define LILTOON_CMAA2_SHADER_PARAMETERS \
	SHADER_PARAMETER(float, g_lilToonCMAA2EdgeThresholdScale) \
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, g_inoutColorReadonly) \
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, g_inoutColorWriteonly) \
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, g_workingEdges) \
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, g_workingShapeCandidates) \
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, g_workingDeferredBlendLocationList) \
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, g_workingDeferredBlendItemList) \
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, g_workingDeferredBlendItemListHeads) \
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, g_workingControlBuffer) \
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, g_workingExecuteIndirectBuffer)

class FlilToonCMAA2EdgesCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCMAA2EdgesCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCMAA2EdgesCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		LILTOON_CMAA2_SHADER_PARAMETERS
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

class FlilToonCMAA2ComputeDispatchArgsCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCMAA2ComputeDispatchArgsCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCMAA2ComputeDispatchArgsCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		LILTOON_CMAA2_SHADER_PARAMETERS
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

class FlilToonCMAA2ProcessCandidatesCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCMAA2ProcessCandidatesCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCMAA2ProcessCandidatesCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		LILTOON_CMAA2_SHADER_PARAMETERS
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

class FlilToonCMAA2DeferredColorApplyCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCMAA2DeferredColorApplyCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCMAA2DeferredColorApplyCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		LILTOON_CMAA2_SHADER_PARAMETERS
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

class FlilToonCMAA2DebugDrawEdgesCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCMAA2DebugDrawEdgesCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCMAA2DebugDrawEdgesCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		LILTOON_CMAA2_SHADER_PARAMETERS
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonCMAA2EdgesCS, "/Plugin/lilToonUE/Private/lilToonCMAA2.usf", "EdgesColor2x2CS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonCMAA2ComputeDispatchArgsCS, "/Plugin/lilToonUE/Private/lilToonCMAA2.usf", "ComputeDispatchArgsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonCMAA2ProcessCandidatesCS, "/Plugin/lilToonUE/Private/lilToonCMAA2.usf", "ProcessCandidatesCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonCMAA2DeferredColorApplyCS, "/Plugin/lilToonUE/Private/lilToonCMAA2.usf", "DeferredColorApply2x2CS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonCMAA2DebugDrawEdgesCS, "/Plugin/lilToonUE/Private/lilToonCMAA2.usf", "DebugDrawEdgesCS", SF_Compute);

#undef LILTOON_CMAA2_SHADER_PARAMETERS

struct FlilToonCMAA2Resources
{
	FRDGTextureRef OutputTexture = nullptr;
	FRDGTextureUAVRef OutputUAV = nullptr;
	FRDGTextureUAVRef WorkingEdgesUAV = nullptr;
	FRDGBufferUAVRef WorkingShapeCandidatesUAV = nullptr;
	FRDGBufferUAVRef WorkingDeferredBlendLocationListUAV = nullptr;
	FRDGBufferUAVRef WorkingDeferredBlendItemListUAV = nullptr;
	FRDGTextureUAVRef WorkingDeferredBlendItemListHeadsUAV = nullptr;
	FRDGBufferUAVRef WorkingControlBufferUAV = nullptr;
	FRDGBufferUAVRef WorkingExecuteIndirectBufferUAV = nullptr;
	FRDGBufferRef WorkingExecuteIndirectBuffer = nullptr;
};

uint32 ClampResourceCount(uint64 Count)
{
	return static_cast<uint32>(FMath::Max<uint64>(1u, FMath::Min<uint64>(Count, TNumericLimits<uint32>::Max())));
}

int32 ClampDispatchItemCount(uint64 Count)
{
	return static_cast<int32>(FMath::Max<uint64>(1u, FMath::Min<uint64>(Count, TNumericLimits<int32>::Max())));
}

float GetCMAA2EdgeThresholdScale()
{
	return FMath::Clamp(
		GetlilToonRendererSettingsSnapshot_RenderThread().CMAA2EdgeThresholdScale,
		0.25f,
		1.0f);
}

FlilToonCMAA2Resources CreateCMAA2Resources(FRDGBuilder& GraphBuilder, const FSceneView& View, const FScreenPassTexture& Input)
{
	const FIntPoint Extent = Input.Texture->Desc.Extent;
	const uint64 PixelCount = static_cast<uint64>(FMath::Max(Extent.X, 1)) * static_cast<uint64>(FMath::Max(Extent.Y, 1));

	FlilToonCMAA2Resources Resources;

	FRDGTextureDesc OutputDesc = Input.Texture->Desc;
	OutputDesc.Format = PF_FloatRGBA;
	OutputDesc.Flags |= TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable;
	Resources.OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("lilToon.CMAA2.Output"));
	Resources.OutputUAV = GraphBuilder.CreateUAV(Resources.OutputTexture);
	AddDrawTexturePass(
		GraphBuilder,
		FScreenPassViewInfo(View),
		Input.Texture,
		Resources.OutputTexture,
		Input.ViewRect.Min,
		Input.ViewRect.Min,
		Input.ViewRect.Size());

	const FIntPoint EdgesExtent(FMath::Max(1, (Extent.X + 1) / 2), FMath::Max(1, Extent.Y));
	const FRDGTextureDesc EdgesDesc = FRDGTextureDesc::Create2D(
		EdgesExtent,
		PF_R32_UINT,
		FClearValueBinding::None,
		TexCreate_ShaderResource | TexCreate_UAV);
	FRDGTextureRef WorkingEdgesTexture = GraphBuilder.CreateTexture(EdgesDesc, TEXT("lilToon.CMAA2.WorkingEdges"));
	Resources.WorkingEdgesUAV = GraphBuilder.CreateUAV(WorkingEdgesTexture);
	AddClearUAVPass(GraphBuilder, Resources.WorkingEdgesUAV, 0u);

	const FIntPoint HeadsExtent(FMath::Max(1, (Extent.X + 1) / 2), FMath::Max(1, (Extent.Y + 1) / 2));
	const FRDGTextureDesc HeadsDesc = FRDGTextureDesc::Create2D(
		HeadsExtent,
		PF_R32_UINT,
		FClearValueBinding::None,
		TexCreate_ShaderResource | TexCreate_UAV);
	FRDGTextureRef WorkingDeferredBlendItemListHeadsTexture = GraphBuilder.CreateTexture(HeadsDesc, TEXT("lilToon.CMAA2.DeferredBlendItemListHeads"));
	Resources.WorkingDeferredBlendItemListHeadsUAV = GraphBuilder.CreateUAV(WorkingDeferredBlendItemListHeadsTexture);
	AddClearUAVPass(GraphBuilder, Resources.WorkingDeferredBlendItemListHeadsUAV, 0xFFFFFFFFu);

	FRDGBufferRef WorkingShapeCandidatesBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), ClampResourceCount(PixelCount)),
		TEXT("lilToon.CMAA2.ShapeCandidates"));
	Resources.WorkingShapeCandidatesUAV = GraphBuilder.CreateUAV(WorkingShapeCandidatesBuffer);

	FRDGBufferRef WorkingDeferredBlendLocationListBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), ClampResourceCount((PixelCount + 3u) / 4u)),
		TEXT("lilToon.CMAA2.DeferredBlendLocationList"));
	Resources.WorkingDeferredBlendLocationListUAV = GraphBuilder.CreateUAV(WorkingDeferredBlendLocationListBuffer);

	FRDGBufferRef WorkingDeferredBlendItemListBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32) * 2u, ClampResourceCount(PixelCount)),
		TEXT("lilToon.CMAA2.DeferredBlendItemList"));
	Resources.WorkingDeferredBlendItemListUAV = GraphBuilder.CreateUAV(WorkingDeferredBlendItemListBuffer);

	FRDGBufferRef WorkingControlBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32) * 16u),
		TEXT("lilToon.CMAA2.ControlBuffer"));
	Resources.WorkingControlBufferUAV = GraphBuilder.CreateUAV(WorkingControlBuffer);
	AddClearUAVPass(GraphBuilder, Resources.WorkingControlBufferUAV, 0u);

	Resources.WorkingExecuteIndirectBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateRawIndirectDesc(sizeof(FRHIDispatchIndirectParameters)),
		TEXT("lilToon.CMAA2.ExecuteIndirectBuffer"));
	Resources.WorkingExecuteIndirectBufferUAV = GraphBuilder.CreateUAV(Resources.WorkingExecuteIndirectBuffer);
	AddClearUAVPass(GraphBuilder, Resources.WorkingExecuteIndirectBufferUAV, 0u);

	return Resources;
}

template <typename TPassParameters>
void SetCMAA2PassParameters(
	TPassParameters* PassParameters,
	const FScreenPassTexture& Input,
	const FlilToonCMAA2Resources& Resources)
{
	PassParameters->g_lilToonCMAA2EdgeThresholdScale = GetCMAA2EdgeThresholdScale();
	PassParameters->g_inoutColorReadonly = Input.Texture;
	PassParameters->g_inoutColorWriteonly = Resources.OutputUAV;
	PassParameters->g_workingEdges = Resources.WorkingEdgesUAV;
	PassParameters->g_workingShapeCandidates = Resources.WorkingShapeCandidatesUAV;
	PassParameters->g_workingDeferredBlendLocationList = Resources.WorkingDeferredBlendLocationListUAV;
	PassParameters->g_workingDeferredBlendItemList = Resources.WorkingDeferredBlendItemListUAV;
	PassParameters->g_workingDeferredBlendItemListHeads = Resources.WorkingDeferredBlendItemListHeadsUAV;
	PassParameters->g_workingControlBuffer = Resources.WorkingControlBufferUAV;
	PassParameters->g_workingExecuteIndirectBuffer = Resources.WorkingExecuteIndirectBufferUAV;
}

FScreenPassTexture AddCMAA2OutputPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	FRDGTextureRef CMAA2Output,
	const FScreenPassTextureViewport& OutputViewport,
	const FScreenPassRenderTarget& OverrideOutput)
{
	const FIntRect CMAA2Rect(FIntPoint::ZeroValue, CMAA2Output->Desc.Extent);
	if (OverrideOutput.IsValid())
	{
		AddDrawTexturePass(
			GraphBuilder,
			FScreenPassViewInfo(View),
			CMAA2Output,
			OverrideOutput.Texture,
			CMAA2Rect.Min,
			OverrideOutput.ViewRect.Min,
			OverrideOutput.ViewRect.Size());
		return FScreenPassTexture(OverrideOutput);
	}

	if (OutputViewport.Extent == CMAA2Rect.Max && OutputViewport.Rect == CMAA2Rect)
	{
		return FScreenPassTexture(CMAA2Output, CMAA2Rect);
	}

	// Callers hand the result to passes that expect the view's own layout (the engine's
	// upscaler checks ViewRect == View.ViewRect), so place it back at OutputViewport.Rect.
	FRDGTextureDesc OutputDesc = CMAA2Output->Desc;
	OutputDesc.Extent = OutputViewport.Extent;
	EnumRemoveFlags(OutputDesc.Flags, TexCreate_UAV);
	FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("lilToon.CMAA2.ViewOutput"));
	AddDrawTexturePass(
		GraphBuilder,
		FScreenPassViewInfo(View),
		CMAA2Output,
		OutputTexture,
		CMAA2Rect.Min,
		OutputViewport.Rect.Min,
		CMAA2Rect.Size());
	return FScreenPassTexture(OutputTexture, OutputViewport.Rect);
}
}

FScreenPassTexture AddlilToonCMAA2Pass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FScreenPassTexture& Input,
	const FScreenPassTextureViewport& OutputViewport,
	const FScreenPassRenderTarget& OverrideOutput)
{
	if (!Input.IsValid())
	{
		return Input;
	}

	// The shaders run over the whole texture and read past its border; texels outside
	// ViewRect would be uninitialized or belong to another view.
	check(Input.ViewRect == FIntRect(FIntPoint::ZeroValue, Input.Texture->Desc.Extent));
	check(OutputViewport.Rect.Size() == Input.ViewRect.Size());

	const FIntPoint Extent = Input.Texture->Desc.Extent;
	const uint64 PixelCount = static_cast<uint64>(FMath::Max(Extent.X, 1)) * static_cast<uint64>(FMath::Max(Extent.Y, 1));
	if (Extent.X <= 0 || Extent.Y <= 0)
	{
		return Input;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "lilToon CMAA2 %dx%d", Extent.X, Extent.Y);

	const FlilToonCMAA2Resources Resources = CreateCMAA2Resources(GraphBuilder, View, Input);
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetFeatureLevel());

	{
		FlilToonCMAA2EdgesCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCMAA2EdgesCS::FParameters>();
		SetCMAA2PassParameters(PassParameters, Input, Resources);

		TShaderMapRef<FlilToonCMAA2EdgesCS> ComputeShader(ShaderMap);
		const FIntVector GroupCount(
			FMath::DivideAndRoundUp(Extent.X, CMAA2OutputPixelCoverageX),
			FMath::DivideAndRoundUp(Extent.Y, CMAA2OutputPixelCoverageY),
			1);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon CMAA2 EdgesColor2x2CS"),
			ComputeShader,
			PassParameters,
			GroupCount);
	}

	if (CVarCMAA2DebugEdges.GetValueOnRenderThread() != 0)
	{
		FlilToonCMAA2DebugDrawEdgesCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCMAA2DebugDrawEdgesCS::FParameters>();
		SetCMAA2PassParameters(PassParameters, Input, Resources);

		TShaderMapRef<FlilToonCMAA2DebugDrawEdgesCS> ComputeShader(ShaderMap);
		const FIntVector GroupCount(
			FMath::DivideAndRoundUp(Extent.X, 16),
			FMath::DivideAndRoundUp(Extent.Y, 16),
			1);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon CMAA2 DebugDrawEdgesCS"),
			ComputeShader,
			PassParameters,
			GroupCount);

		return AddCMAA2OutputPass(GraphBuilder, View, Resources.OutputTexture, OutputViewport, OverrideOutput);
	}

	{
		FlilToonCMAA2ComputeDispatchArgsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCMAA2ComputeDispatchArgsCS::FParameters>();
		SetCMAA2PassParameters(PassParameters, Input, Resources);

		TShaderMapRef<FlilToonCMAA2ComputeDispatchArgsCS> ComputeShader(ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon CMAA2 ComputeDispatchArgsCS(ProcessCandidates)"),
			ComputeShader,
			PassParameters,
			FIntVector(2, 1, 1));
	}

	{
		FlilToonCMAA2ProcessCandidatesCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCMAA2ProcessCandidatesCS::FParameters>();
		SetCMAA2PassParameters(PassParameters, Input, Resources);

		TShaderMapRef<FlilToonCMAA2ProcessCandidatesCS> ComputeShader(ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon CMAA2 ProcessCandidatesCS"),
			ComputeShader,
			PassParameters,
			FIntVector(
				FMath::DivideAndRoundUp(ClampDispatchItemCount(PixelCount), CMAA2ProcessCandidatesThreadCount),
				1,
				1));
	}

	{
		FlilToonCMAA2ComputeDispatchArgsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCMAA2ComputeDispatchArgsCS::FParameters>();
		SetCMAA2PassParameters(PassParameters, Input, Resources);

		TShaderMapRef<FlilToonCMAA2ComputeDispatchArgsCS> ComputeShader(ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon CMAA2 ComputeDispatchArgsCS(DeferredColorApply)"),
			ComputeShader,
			PassParameters,
			FIntVector(1, 2, 1));
	}

	{
		FlilToonCMAA2DeferredColorApplyCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCMAA2DeferredColorApplyCS::FParameters>();
		SetCMAA2PassParameters(PassParameters, Input, Resources);

		TShaderMapRef<FlilToonCMAA2DeferredColorApplyCS> ComputeShader(ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon CMAA2 DeferredColorApply2x2CS"),
			ComputeShader,
			PassParameters,
			FIntVector(
				1,
				FMath::DivideAndRoundUp(ClampDispatchItemCount((PixelCount + 3u) / 4u), CMAA2DeferredApplyThreadCount),
				1));
	}

	return AddCMAA2OutputPass(GraphBuilder, View, Resources.OutputTexture, OutputViewport, OverrideOutput);
}
