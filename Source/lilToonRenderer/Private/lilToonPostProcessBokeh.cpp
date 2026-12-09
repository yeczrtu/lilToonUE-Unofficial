#include "lilToonPostProcessBokeh.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "PixelShaderUtils.h"
#include "PostProcess/DiaphragmDOF.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonPlatformSupport.h"
#include "lilToonPostProcessVolume.h"
#include "lilToonRenderResources.h"
#include "lilToonRendererSettingsSnapshot.h"

namespace
{
TAutoConsoleVariable<int32> CVarlilToonBokeh(
	TEXT("r.lilToon.PostProcess.Bokeh"),
	1,
	TEXT("Applies the bokeh of lilToon Post Process Volumes (Reference Color composite only).\n")
	TEXT(" 0: Off (no bokeh pass runs, as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

// Matches lilToonBokeh.usf.
constexpr int32 BokehTileSize = 8;
constexpr int32 BokehMaxRings = 32;
constexpr int32 BokehAreaTableSize = 64;
// The half resolution texel is 2 lilToon pixels: the spacing of the inner rings.
constexpr float BokehMinSpacing = 2.0f;
// Farther rings are spaced by this fraction of their distance, so a tap's texel is about as wide as its disc's edge.
constexpr float BokehRingSpacing = 0.3f;
// Translucent lilToon borrows the depth of lilToon that wrote one within about this fraction of the view width.
constexpr float BokehBorrowReach = 0.05f;

#define LILTOON_BOKEH_SHADER_CLASS_BODY(ClassName, Define) \
	DECLARE_GLOBAL_SHADER(ClassName); \
	SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) \
	{ \
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform); \
	} \
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment) \
	{ \
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment); \
		OutEnvironment.SetDefine(TEXT(Define), 1); \
	}

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonBokehModelParameters, )
	SHADER_PARAMETER(float, BokehInfinityRadius)
	SHADER_PARAMETER(float, BokehFocusDistance)
	SHADER_PARAMETER(float, BokehMinRadius)
	SHADER_PARAMETER(float, BokehMaxRadius)
	SHADER_PARAMETER(float, BokehCameraScale)
	SHADER_PARAMETER(float, BokehUniformRadius)
	SHADER_PARAMETER(float, BokehMaxTotalRadius)
	SHADER_PARAMETER(float, BokehViewWidth)
END_SHADER_PARAMETER_STRUCT()

class FlilToonBokehSetupPS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehSetupPS, "BOKEH_SETUP")

	class FDepthSamples : SHADER_PERMUTATION_SPARSE_INT("BOKEH_DEPTH_SAMPLES", 1, 2, 4, 8);
	class FSceneDepthMS : SHADER_PERMUTATION_BOOL("BOKEH_SCENE_DEPTH_MS");
	using FPermutationDomain = TShaderPermutationDomain<FDepthSamples, FSceneDepthMS>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, lilDepthTextureMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, SceneDepthTextureMS)
		SHADER_PARAMETER(FIntVector4, BokehLilViewRect)
		SHADER_PARAMETER(FScreenTransform, LilTexelToSceneDepthUV)
		SHADER_PARAMETER(FVector2f, SceneDepthTextureExtent)
		SHADER_PARAMETER(uint32, bBokehSceneDepth)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehSetupPS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "SetupPS", SF_Pixel);

class FlilToonBokehDownsamplePS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehDownsamplePS, "BOKEH_DOWNSAMPLE")

	class FPair : SHADER_PERMUTATION_BOOL("BOKEH_DOWNSAMPLE_PAIR");
	using FPermutationDomain = TShaderPermutationDomain<FPair>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, BokehInput0)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, BokehInput1)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehDownsamplePS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "DownsamplePS", SF_Pixel);

class FlilToonBokehResolvePS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehResolvePS, "BOKEH_RESOLVE")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OwnedTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, OwnedSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneWTexture)
		SHADER_PARAMETER(FVector2f, BokehInvExtent)
		SHADER_PARAMETER(uint32, BokehOwnedMips)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehResolvePS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "ResolvePS", SF_Pixel);

class FlilToonBokehTilePS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehTilePS, "BOKEH_TILE")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonBokehModelParameters, Model)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, ColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, DepthTexture)
		SHADER_PARAMETER(FIntPoint, BokehLevelSize)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehTilePS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "TilePS", SF_Pixel);

class FlilToonBokehDilatePS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehDilatePS, "BOKEH_DILATE")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TileTexture)
		SHADER_PARAMETER(FIntPoint, BokehTileCount)
		SHADER_PARAMETER(FIntPoint, BokehDilateAxis)
		SHADER_PARAMETER(float, BokehTilePixels)
		SHADER_PARAMETER(int32, BokehDilateReach)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehDilatePS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "DilatePS", SF_Pixel);

class FlilToonBokehGatherPS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehGatherPS, "BOKEH_GATHER")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonBokehModelParameters, Model)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, BokehSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TileTexture)
		SHADER_PARAMETER(FVector2f, BokehInvExtent)
		SHADER_PARAMETER(FVector4f, BokehUVClamp)
		SHADER_PARAMETER_ARRAY(FVector4f, BokehRings, [BokehMaxRings])
		SHADER_PARAMETER(uint32, BokehRingCount)
		SHADER_PARAMETER(float, BokehCenterCell)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, BokehAreaTable)
		SHADER_PARAMETER(float, BokehAreaTableRadius)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehGatherPS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "GatherPS", SF_Pixel);

class FlilToonBokehRecombinePS final : public FGlobalShader
{
public:
	LILTOON_BOKEH_SHADER_CLASS_BODY(FlilToonBokehRecombinePS, "BOKEH_RECOMBINE")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FrontTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BlurredTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RadiusTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, BokehSampler)
		SHADER_PARAMETER(FScreenTransform, LilTexelToGatherUV)
		SHADER_PARAMETER(FVector4f, BokehGatherUVClamp)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBokehRecombinePS, "/Plugin/lilToonUE/Private/lilToonBokeh.usf", "RecombinePS", SF_Pixel);

#undef LILTOON_BOKEH_SHADER_CLASS_BODY

// The camera's blur circle radius at infinite depth, in view widths, by the thin-lens equation, or 0 while UE's
// depth of field is off for the view. Squeeze, depth blur and the other lens effects of UE's depth of field are not used.
float GetlilToonCameraInfinityRadius(const FViewInfo& View)
{
	static const TConsoleVariableData<int32>* CVarQuality = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DepthOfFieldQuality"));
	const FFinalPostProcessSettings& Settings = View.FinalPostProcessSettings;
	const bool bEnabled =
		DiaphragmDOF::IsSupported(View.GetShaderPlatform()) &&
		View.Family && View.Family->EngineShowFlags.DepthOfField && !View.Family->EngineShowFlags.PathTracing &&
		CVarQuality && CVarQuality->GetValueOnRenderThread() > 0 &&
		Settings.DepthOfFieldEnabled &&
		Settings.DepthOfFieldFocalDistance > 0.0f && Settings.DepthOfFieldFstop > 0.0f && Settings.DepthOfFieldSensorWidth > 0.0f;
	if (!bEnabled)
	{
		return 0.0f;
	}
	// Focal length (mm) of a lens that images the sensor width onto the view's horizontal field of view.
	const float SensorWidth = Settings.DepthOfFieldSensorWidth;
	const float FocalLength = 0.5f * SensorWidth * static_cast<float>(View.ViewMatrices.GetViewToClip().M[0][0]);
	const float FocusDistance = Settings.DepthOfFieldFocalDistance * 10.0f;
	if (!(FocalLength > 0.0f) || !(FocusDistance > FocalLength))
	{
		return 0.0f;
	}
	// Diameter of the blur circle on the sensor of a point at infinity: f^2 / (N (S - f)).
	const float Diameter = FMath::Square(FocalLength) / (Settings.DepthOfFieldFstop * (FocusDistance - FocalLength));
	return 0.5f * Diameter / SensorWidth;
}

float GetlilToonCVarFloat(const TConsoleVariableData<float>* CVar, const float Default)
{
	return CVar ? CVar->GetValueOnRenderThread() : Default;
}

struct FlilToonBokehLayout
{
	TArray<FVector4f, TInlineAllocator<BokehMaxRings>> Rings;
	float CenterCell = PI;
	float AreaTable[BokehAreaTableSize] = {};
	float AreaTableRadius = 1.0f;
	float WidestSpacing = BokehMinSpacing;
};

float CoverlilToonBokeh(const float Radius, const float Distance, const float Spacing)
{
	return FMath::Clamp((Radius - Distance) / Spacing + 0.5f, 0.0f, 1.0f);
}

// Rings out to MaxRadius pixels: 2 pixels apart near the center, then BokehRingSpacing of their distance. Each tap
// stands for an equal share of its ring's annulus. The area table makes a field of one radius sum to exactly one.
FlilToonBokehLayout MakelilToonBokehLayout(const float MaxRadius)
{
	FlilToonBokehLayout Layout;
	TArray<float, TInlineAllocator<BokehMaxRings + 1>> Distances;
	TArray<float, TInlineAllocator<BokehMaxRings + 1>> Spacings;
	float Distance = BokehMinSpacing;
	while (Distances.Num() < BokehMaxRings)
	{
		const float Spacing = FMath::Max(BokehMinSpacing, BokehRingSpacing * Distance);
		Distances.Add(Distance);
		Spacings.Add(Spacing);
		if (Distance - 0.5f * Spacing > MaxRadius)
		{
			break;
		}
		Distance += Spacing;
	}
	Layout.CenterCell = PI * FMath::Square(0.5f * Distances[0]);
	for (int32 Ring = 0; Ring < Distances.Num(); ++Ring)
	{
		const float Inner = 0.5f * ((Ring > 0 ? Distances[Ring - 1] : 0.0f) + Distances[Ring]);
		const float Outer = Ring + 1 < Distances.Num() ? 0.5f * (Distances[Ring] + Distances[Ring + 1]) : Distances[Ring] + 0.5f * Spacings[Ring];
		const float TapCount = static_cast<float>(FMath::Max(6, FMath::CeilToInt(2.0f * PI * Distances[Ring] / Spacings[Ring])));
		const float Cell = PI * (FMath::Square(Outer) - FMath::Square(Inner)) / TapCount;
		Layout.Rings.Add(FVector4f(Distances[Ring], Spacings[Ring], TapCount, Cell));
		Layout.WidestSpacing = FMath::Max(Layout.WidestSpacing, Spacings[Ring]);
	}
	Layout.AreaTableRadius = FMath::Max(MaxRadius, 1.0f);
	for (int32 Index = 0; Index < BokehAreaTableSize; ++Index)
	{
		const float Radius = FMath::Square(static_cast<float>(Index) / static_cast<float>(BokehAreaTableSize - 1)) * Layout.AreaTableRadius;
		float Area = Layout.CenterCell * CoverlilToonBokeh(Radius, 0.0f, BokehMinSpacing);
		for (const FVector4f& Ring : Layout.Rings)
		{
			Area += Ring.Z * Ring.W * CoverlilToonBokeh(Radius, Ring.X, Ring.Y);
		}
		Layout.AreaTable[Index] = Area;
	}
	return Layout;
}

FIntPoint GetlilToonBokehMipSize(const FIntPoint& Extent, const int32 Mip)
{
	return FIntPoint(FMath::Max(1, Extent.X >> Mip), FMath::Max(1, Extent.Y >> Mip));
}

void AddlilToonBokehDownsamplePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef Texture0,
	FRDGTextureRef Texture1,
	const int32 Mip)
{
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehDownsamplePS::FParameters>();
	Parameters->BokehInput0 = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Texture0, Mip - 1));
	Parameters->RenderTargets[0] = FRenderTargetBinding(Texture0, ERenderTargetLoadAction::ENoAction, static_cast<uint8>(Mip));
	if (Texture1)
	{
		Parameters->BokehInput1 = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Texture1, Mip - 1));
		Parameters->RenderTargets[1] = FRenderTargetBinding(Texture1, ERenderTargetLoadAction::ENoAction, static_cast<uint8>(Mip));
	}
	FlilToonBokehDownsamplePS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonBokehDownsamplePS::FPair>(Texture1 != nullptr);
	TShaderMapRef<FlilToonBokehDownsamplePS> Shader(View.ShaderMap, Permutation);
	const FIntPoint Size = GetlilToonBokehMipSize(Texture0->Desc.Extent, Mip);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("lilToonBokehDownsample %dx%d", Size.X, Size.Y),
		Shader,
		Parameters,
		FIntRect(FIntPoint::ZeroValue, Size));
}
}

FRDGTextureRef AddlilToonBokehPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	FRDGTextureRef lilColor,
	const FIntRect& lilViewRect)
{
	using namespace lilToon::PostProcess;
	FRDGTextureRef lilDepth = Resources.lilDepthMSAA.Target;
	if (CVarlilToonBokeh.GetValueOnRenderThread() == 0 || !lilColor || !lilDepth || lilViewRect.Area() <= 0 ||
		lilDepth->Desc.Extent != lilColor->Desc.Extent)
	{
		return nullptr;
	}
	const FlilToonPostProcessViewData Data = AlilToonPostProcessVolume::GetViewData(View);
	const float InfinityRadius = Data.BokehCameraScale > 1.0e-6f ? GetlilToonCameraInfinityRadius(View) : 0.0f;
	const float CameraScale = InfinityRadius > 0.0f ? Data.BokehCameraScale : 0.0f;
	const float UniformRadius = Data.BokehUniformSize * 0.01f;
	// UE's own limits of its depth of field, in view widths.
	static const TConsoleVariableData<float>* CVarMaxForegroundRadius = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.DOF.Kernel.MaxForegroundRadius"));
	static const TConsoleVariableData<float>* CVarMaxBackgroundRadius = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.DOF.Kernel.MaxBackgroundRadius"));
	const float MaxForegroundRadius = FMath::Max(GetlilToonCVarFloat(CVarMaxForegroundRadius, 0.025f), 0.0f);
	const float MaxBackgroundRadius = FMath::Max(GetlilToonCVarFloat(CVarMaxBackgroundRadius, 0.025f), 0.0f);
	const float MaxTotalRadius = MaxBokehRadius * 0.01f;
	const float ViewWidth = static_cast<float>(lilViewRect.Width());
	const float MaxRadius = FMath::Min(CameraScale * FMath::Max(MaxForegroundRadius, MaxBackgroundRadius) + UniformRadius, MaxTotalRadius) * ViewWidth;
	if (!(MaxRadius >= 0.5f))
	{
		return nullptr;
	}
	RDG_EVENT_SCOPE(GraphBuilder, "lilToonBokeh");

	FlilToonBokehModelParameters Model;
	Model.BokehInfinityRadius = InfinityRadius;
	// Meters, like the shader's inverse depths.
	Model.BokehFocusDistance = View.FinalPostProcessSettings.DepthOfFieldFocalDistance * 0.01f;
	Model.BokehMinRadius = -MaxForegroundRadius;
	Model.BokehMaxRadius = MaxBackgroundRadius;
	Model.BokehCameraScale = CameraScale;
	Model.BokehUniformRadius = UniformRadius;
	Model.BokehMaxTotalRadius = MaxTotalRadius;
	Model.BokehViewWidth = ViewWidth;
	const FlilToonBokehLayout Layout = MakelilToonBokehLayout(MaxRadius);

	// Half resolution, padded to whole 2x2 blocks down to the last mip.
	const FIntPoint Size(FMath::DivideAndRoundUp(lilViewRect.Width(), 2), FMath::DivideAndRoundUp(lilViewRect.Height(), 2));
	// The color and depth mips go down to the texel of the widest ring spacing.
	const int32 ColorMips = FMath::Clamp(FMath::RoundToInt(FMath::Log2(Layout.WidestSpacing / BokehMinSpacing)) + 1, 1, 12);
	// The coarsest owned depth mip averages BokehBorrowReach of the view width.
	const int32 OwnedMips = FMath::Clamp(FMath::CeilToInt(FMath::Log2(FMath::Max(BokehBorrowReach * static_cast<float>(Size.X), 1.0f))) + 1, 1, 12);
	const int32 Block = 1 << (FMath::Max(ColorMips, OwnedMips) - 1);
	const FIntPoint Extent(FMath::DivideAndRoundUp(Size.X, Block) * Block, FMath::DivideAndRoundUp(Size.Y, Block) * Block);
	const ETextureCreateFlags Flags = TexCreate_ShaderResource | TexCreate_RenderTargetable;
	FRDGTextureRef ColorTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, PF_FloatRGBA, FClearValueBinding::Transparent, Flags, static_cast<uint8>(ColorMips)), TEXT("lilToon.BokehColor"));
	FRDGTextureRef DepthTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, PF_G16R16F, FClearValueBinding::Black, Flags, static_cast<uint8>(ColorMips)), TEXT("lilToon.BokehDepth"));
	FRDGTextureRef OwnedTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, PF_FloatRGBA, FClearValueBinding::Black, Flags, static_cast<uint8>(OwnedMips)), TEXT("lilToon.BokehOwnedDepth"));
	FRDGTextureRef SceneWTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, PF_R16F, FClearValueBinding::Black, Flags), TEXT("lilToon.BokehSceneDepth"));
	const FIntRect ExtentRect(FIntPoint::ZeroValue, Extent);
	const FVector2f InvExtent(1.0f / static_cast<float>(Extent.X), 1.0f / static_cast<float>(Extent.Y));

	// Setup.
	{
		const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
		FRDGTextureRef SceneDepth = Resources.SceneDepth;
		const bool bSceneDepth = Settings.bCopySceneDepthTolilDepth && SceneDepth != nullptr;
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehSetupPS::FParameters>();
		Parameters->View = View.ViewUniformBuffer;
		Parameters->lilColorTexture = lilColor;
		const int32 DepthSamples = FMath::Clamp<int32>(lilDepth->Desc.NumSamples, 1, 8);
		if (DepthSamples > 1)
		{
			Parameters->lilDepthTextureMS = lilDepth;
		}
		else
		{
			Parameters->lilDepthTexture = lilDepth;
		}
		const bool bSceneDepthMS = bSceneDepth && SceneDepth->Desc.NumSamples > 1;
		if (bSceneDepth)
		{
			// The mapping of the depth copy (AddlilToonSceneDepthAtLilResolutionPass), so a copied value compares equal.
			const FIntRect SceneRect = Resources.SceneViewRect.Area() > 0 ? Resources.SceneViewRect : View.ViewRect;
			Parameters->LilTexelToSceneDepthUV =
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(lilDepth, lilViewRect), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(SceneDepth, SceneRect), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
			Parameters->SceneDepthTextureExtent = FVector2f(SceneDepth->Desc.Extent);
			if (bSceneDepthMS)
			{
				Parameters->SceneDepthTextureMS = SceneDepth;
			}
			else
			{
				Parameters->SceneDepthTexture = SceneDepth;
			}
		}
		else
		{
			Parameters->LilTexelToSceneDepthUV = FScreenTransform::Identity;
			Parameters->SceneDepthTextureExtent = FVector2f(1.0f, 1.0f);
			Parameters->SceneDepthTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
		}
		Parameters->BokehLilViewRect = FIntVector4(lilViewRect.Min.X, lilViewRect.Min.Y, lilViewRect.Max.X, lilViewRect.Max.Y);
		Parameters->bBokehSceneDepth = bSceneDepth ? 1u : 0u;
		Parameters->RenderTargets[0] = FRenderTargetBinding(ColorTexture, ERenderTargetLoadAction::ENoAction, 0);
		Parameters->RenderTargets[1] = FRenderTargetBinding(OwnedTexture, ERenderTargetLoadAction::ENoAction, 0);
		Parameters->RenderTargets[2] = FRenderTargetBinding(SceneWTexture, ERenderTargetLoadAction::ENoAction);
		FlilToonBokehSetupPS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonBokehSetupPS::FDepthSamples>(DepthSamples);
		Permutation.Set<FlilToonBokehSetupPS::FSceneDepthMS>(bSceneDepthMS);
		TShaderMapRef<FlilToonBokehSetupPS> Shader(View.ShaderMap, Permutation);
		ClearUnusedGraphResources(Shader, Parameters);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonBokehSetup %dx%d", Extent.X, Extent.Y), Shader, Parameters, ExtentRect);
	}

	// The depth of lilToon that wrote one, averaged over wider and wider areas.
	for (int32 Mip = 1; Mip < OwnedMips; ++Mip)
	{
		AddlilToonBokehDownsamplePass(GraphBuilder, View, OwnedTexture, nullptr, Mip);
	}

	// Resolve.
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehResolvePS::FParameters>();
		Parameters->OwnedTexture = OwnedTexture;
		Parameters->OwnedSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters->SceneWTexture = SceneWTexture;
		Parameters->BokehInvExtent = InvExtent;
		Parameters->BokehOwnedMips = static_cast<uint32>(OwnedMips);
		Parameters->RenderTargets[0] = FRenderTargetBinding(DepthTexture, ERenderTargetLoadAction::ENoAction, 0);
		TShaderMapRef<FlilToonBokehResolvePS> Shader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonBokehResolveDepth %dx%d", Extent.X, Extent.Y), Shader, Parameters, ExtentRect);
	}

	for (int32 Mip = 1; Mip < ColorMips; ++Mip)
	{
		AddlilToonBokehDownsamplePass(GraphBuilder, View, ColorTexture, DepthTexture, Mip);
	}

	// Tile radius bound, dilated over the tiles each blur reaches.
	const FIntPoint TileCount(FMath::DivideAndRoundUp(Size.X, BokehTileSize), FMath::DivideAndRoundUp(Size.Y, BokehTileSize));
	const FRDGTextureDesc TileDesc = FRDGTextureDesc::Create2D(TileCount, PF_R32_FLOAT, FClearValueBinding::Black, Flags);
	FRDGTextureRef Tiles = GraphBuilder.CreateTexture(TileDesc, TEXT("lilToon.BokehTiles"));
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehTilePS::FParameters>();
		Parameters->Model = Model;
		Parameters->ColorTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(ColorTexture, 0));
		Parameters->DepthTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(DepthTexture, 0));
		Parameters->BokehLevelSize = Size;
		Parameters->RenderTargets[0] = FRenderTargetBinding(Tiles, ERenderTargetLoadAction::ENoAction);
		TShaderMapRef<FlilToonBokehTilePS> Shader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonBokehTiles %dx%d", TileCount.X, TileCount.Y), Shader, Parameters,
			FIntRect(FIntPoint::ZeroValue, TileCount));
	}
	const float TilePixels = 2.0f * static_cast<float>(BokehTileSize);
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		FRDGTextureRef Dilated = GraphBuilder.CreateTexture(TileDesc, TEXT("lilToon.BokehTilesDilated"));
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehDilatePS::FParameters>();
		Parameters->TileTexture = Tiles;
		Parameters->BokehTileCount = TileCount;
		Parameters->BokehDilateAxis = Axis == 0 ? FIntPoint(1, 0) : FIntPoint(0, 1);
		Parameters->BokehTilePixels = TilePixels;
		Parameters->BokehDilateReach = FMath::CeilToInt(MaxRadius / TilePixels) + 1;
		Parameters->RenderTargets[0] = FRenderTargetBinding(Dilated, ERenderTargetLoadAction::ENoAction);
		TShaderMapRef<FlilToonBokehDilatePS> Shader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonBokehDilate%s %dx%d", Axis == 0 ? TEXT("X") : TEXT("Y"), TileCount.X, TileCount.Y),
			Shader, Parameters, FIntRect(FIntPoint::ZeroValue, TileCount));
		Tiles = Dilated;
	}

	// Gather.
	const ETextureCreateFlags GatherFlags = TexCreate_ShaderResource | TexCreate_RenderTargetable;
	FRDGTextureRef FrontTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Size, PF_FloatRGBA, FClearValueBinding::Transparent, GatherFlags), TEXT("lilToon.BokehFront"));
	FRDGTextureRef BlurredTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Size, PF_FloatRGBA, FClearValueBinding::Transparent, GatherFlags), TEXT("lilToon.BokehBlurred"));
	FRDGTextureRef RadiusTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Size, PF_R16F, FClearValueBinding::Black, GatherFlags), TEXT("lilToon.BokehRadius"));
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehGatherPS::FParameters>();
		Parameters->Model = Model;
		Parameters->ColorTexture = ColorTexture;
		Parameters->DepthTexture = DepthTexture;
		Parameters->BokehSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters->TileTexture = Tiles;
		Parameters->BokehInvExtent = InvExtent;
		Parameters->BokehUVClamp = FVector4f(0.5f * InvExtent.X, 0.5f * InvExtent.Y,
			(static_cast<float>(Size.X) - 0.5f) * InvExtent.X, (static_cast<float>(Size.Y) - 0.5f) * InvExtent.Y);
		for (int32 Ring = 0; Ring < BokehMaxRings; ++Ring)
		{
			Parameters->BokehRings[Ring] = Ring < Layout.Rings.Num() ? Layout.Rings[Ring] : FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		}
		Parameters->BokehRingCount = static_cast<uint32>(Layout.Rings.Num());
		Parameters->BokehCenterCell = Layout.CenterCell;
		Parameters->BokehAreaTable = GraphBuilder.CreateSRV(CreateStructuredBuffer(
			GraphBuilder, TEXT("lilToon.BokehAreaTable"), sizeof(float), BokehAreaTableSize, Layout.AreaTable, sizeof(Layout.AreaTable)));
		Parameters->BokehAreaTableRadius = Layout.AreaTableRadius;
		Parameters->RenderTargets[0] = FRenderTargetBinding(FrontTexture, ERenderTargetLoadAction::ENoAction);
		Parameters->RenderTargets[1] = FRenderTargetBinding(BlurredTexture, ERenderTargetLoadAction::ENoAction);
		Parameters->RenderTargets[2] = FRenderTargetBinding(RadiusTexture, ERenderTargetLoadAction::ENoAction);
		TShaderMapRef<FlilToonBokehGatherPS> Shader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonBokehGather %dx%d", Size.X, Size.Y), Shader, Parameters,
			FIntRect(FIntPoint::ZeroValue, Size));
	}

	// Recombine into lilColor's layout and format (half precision, which the shader rounds to); outside the view it
	// stays transparent.
	FRDGTextureRef Output = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(lilColor->Desc.Extent, PF_FloatRGBA, FClearValueBinding::Transparent, Flags), TEXT("lilToon.ColorBokeh"));
	{
		const FVector2f InvSize(1.0f / static_cast<float>(Size.X), 1.0f / static_cast<float>(Size.Y));
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonBokehRecombinePS::FParameters>();
		Parameters->lilColorTexture = lilColor;
		Parameters->FrontTexture = FrontTexture;
		Parameters->BlurredTexture = BlurredTexture;
		Parameters->RadiusTexture = RadiusTexture;
		Parameters->BokehSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		// A half resolution texel covers the 2x2 lilToon texels from lilViewRect.Min.
		Parameters->LilTexelToGatherUV = FScreenTransform(0.5f * InvSize, -0.5f * FVector2f(lilViewRect.Min) * InvSize);
		Parameters->BokehGatherUVClamp = FVector4f(0.5f * InvSize.X, 0.5f * InvSize.Y,
			(static_cast<float>(Size.X) - 0.5f) * InvSize.X, (static_cast<float>(Size.Y) - 0.5f) * InvSize.Y);
		Parameters->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::EClear);
		TShaderMapRef<FlilToonBokehRecombinePS> Shader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonBokehRecombine %dx%d", lilViewRect.Width(), lilViewRect.Height()), Shader, Parameters,
			lilViewRect);
	}
	return Output;
}
