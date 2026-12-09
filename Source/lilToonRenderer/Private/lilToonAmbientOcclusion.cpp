#include "lilToonAmbientOcclusion.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "PixelShaderUtils.h"
#include "PrimitiveSceneProxy.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonCompositePass.h"
#include "lilToonGraphViewResources.h"
#include "lilToonPlatformSupport.h"
#include "lilToonPostProcessVolume.h"
#include "lilToonRayTracedAmbientOcclusion.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRenderResources.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonViewRenderContext.h"

using namespace lilToon::Renderer::Private;

namespace
{
TAutoConsoleVariable<int32> CVarlilToonAmbientOcclusion(
	TEXT("r.lilToon.PostProcess.AmbientOcclusion"),
	1,
	TEXT("Applies the ambient occlusion and the cavity of lilToon Post Process Volumes to lilToon pixels.\n")
	TEXT(" 0: Off (no ambient occlusion or cavity pass runs, as if no volume overrode them).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonAmbientOcclusionDebug(
	TEXT("r.lilToon.AO.Debug"),
	0,
	TEXT("Shows the ambient occlusion of lilToon Post Process Volumes by itself, in views where it is on.\n")
	TEXT(" 0: Off (default).\n")
	TEXT(" 1: The color of the lilToon pixels that receive ambient occlusion is replaced by their visibility (white: unoccluded),\n")
	TEXT("    taken towards white by the receive strength of their material."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonAmbientOcclusionWorkRect(
	TEXT("r.lilToon.AO.WorkRect"),
	1,
	TEXT("Limits the ambient occlusion passes of lilToon Post Process Volumes to the part of the view around the lilToon meshes.\n")
	TEXT(" 0: The passes cover the whole view.\n")
	TEXT(" 1: The passes cover the bounds of the view's lilToon meshes on screen, grown by the radius of the occlusion (default)."),
	ECVF_RenderThreadSafe);

// Unity's boundary between the opaque and the transparent render queues. lilToon's Transparent (2460) and FurCutout
// (2450) lie below it and receive ambient occlusion like opaque surfaces.
constexpr int32 LastOccludedRenderQueue = 2500;
// Mips of the prepared depth, the full resolution included.
constexpr int32 MaxDepthMips = 5;
// Intensities and cavity strengths up to this count as none.
constexpr float MinIntensity = 1.0e-6f;
// Taps on each side of a pixel that a denoise pass reads, a step apart.
constexpr int32 DenoiseReach = 2;

int32 GetlilToonAmbientOcclusionDepthMipCount(const FIntPoint& Size)
{
	return FMath::Clamp<int32>(FMath::FloorLog2(static_cast<uint32>(FMath::Min(Size.X, Size.Y))) + 1, 1, MaxDepthMips);
}

// Radius of the occlusion in texels of a lilToon view of this width, at depth 1 (perspective) or at any depth
// (orthographic).
float GetlilToonAmbientOcclusionRadiusTexels(const FViewInfo& View, const int32 ViewWidth, const float Radius)
{
	return Radius * 0.5f * static_cast<float>(ViewWidth) * static_cast<float>(View.ViewMatrices.GetViewToClip().M[0][0]);
}

// The texels of a lilToon view of this size that the occlusion passes have to work on: the bounds of the view's lilToon
// meshes on screen, grown by the radius of the occlusion there, so a receiver inside the bounds keeps every tap. A
// rectangle that is too small only leaves occlusion out. The whole view when a mesh has no bounded projection.
// Radius 0 gives the receivers alone, for a method that finds its occluders elsewhere than in the prepared depth.
FIntRect GetlilToonAmbientOcclusionWorkRect(
	const FViewInfo& View,
	const FlilToonViewRenderContext& Context,
	const FIntPoint& Size,
	const float Radius)
{
	const FIntRect SizeRect(FIntPoint::ZeroValue, Size);
	if (CVarlilToonAmbientOcclusionWorkRect.GetValueOnRenderThread() == 0)
	{
		return SizeRect;
	}
	const FMatrix& WorldToClip = View.ViewMatrices.GetWorldToClip();
	const FVector2D ViewSize(Size);
	FBox2D TexelBounds(ForceInit);
	double MinDepth = UE_BIG_NUMBER;
	for (const FlilToonResolvedViewMesh& Mesh : Context.ResolvedMeshes)
	{
		const FPrimitiveSceneProxy* Proxy = Mesh.Mesh.PrimitiveSceneProxy;
		if (!Proxy)
		{
			return SizeRect;
		}
		const FBoxSphereBounds& Bounds = Proxy->GetBounds();
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Offset(
				(Corner & 1) ? Bounds.BoxExtent.X : -Bounds.BoxExtent.X,
				(Corner & 2) ? Bounds.BoxExtent.Y : -Bounds.BoxExtent.Y,
				(Corner & 4) ? Bounds.BoxExtent.Z : -Bounds.BoxExtent.Z);
			const FVector4 Clip = WorldToClip.TransformFVector4(FVector4(Bounds.Origin + Offset, 1.0));
			if (Clip.W <= UE_KINDA_SMALL_NUMBER)
			{
				// The box crosses the camera plane and has no bounded projection.
				return SizeRect;
			}
			MinDepth = FMath::Min(MinDepth, Clip.W);
			TexelBounds += FVector2D(
				(0.5 + 0.5 * Clip.X / Clip.W) * ViewSize.X,
				(0.5 - 0.5 * Clip.Y / Clip.W) * ViewSize.Y);
		}
	}
	if (!TexelBounds.bIsValid)
	{
		return SizeRect;
	}
	// The widest reach of a tap: at the nearest depth of the bounds in a perspective view.
	const double RadiusTexels = GetlilToonAmbientOcclusionRadiusTexels(View, Size.X, Radius) / (View.IsPerspectiveProjection() ? MinDepth : 1.0);
	if (!(RadiusTexels < ViewSize.X + ViewSize.Y))
	{
		return SizeRect;
	}
	// Room for projection jitter and rounding.
	constexpr int32 Padding = 4;
	const int32 Reach = FMath::CeilToInt32(FMath::Max(RadiusTexels, 1.0)) + Padding;
	FIntRect Rect(
		FMath::FloorToInt32(FMath::Max(TexelBounds.Min.X, -ViewSize.X)) - Reach,
		FMath::FloorToInt32(FMath::Max(TexelBounds.Min.Y, -ViewSize.Y)) - Reach,
		FMath::CeilToInt32(FMath::Min(TexelBounds.Max.X, 2.0 * ViewSize.X)) + Reach,
		FMath::CeilToInt32(FMath::Min(TexelBounds.Max.Y, 2.0 * ViewSize.Y)) + Reach);
	Rect.Clip(SizeRect);
	return Rect;
}

// Rect grown by a number of texels on every side, within the view.
FIntRect GrowlilToonAmbientOcclusionRect(const FIntRect& Rect, const int32 Texels, const FIntPoint& Size)
{
	FIntRect Grown = Rect;
	Grown.InflateRect(Texels);
	Grown.Clip(FIntRect(FIntPoint::ZeroValue, Size));
	return Grown;
}

struct FlilToonAmbientOcclusionSampling
{
	/** Visibility Bitmask: slices per pixel and depth taps on each side of a slice. */
	int32 SliceCount;
	int32 StepCount;
	int32 DenoisePassCount;
	/** Ray Traced: rays per pixel. */
	int32 RayCount;
};

FlilToonAmbientOcclusionSampling GetlilToonAmbientOcclusionSampling(const ElilToonAmbientOcclusionQuality Quality)
{
	switch (Quality)
	{
	case ElilToonAmbientOcclusionQuality::Low:
		return {2, 4, 2, 1};
	case ElilToonAmbientOcclusionQuality::High:
		return {8, 8, 2, 4};
	case ElilToonAmbientOcclusionQuality::Medium:
	default:
		return {4, 6, 2, 2};
	}
}

#define LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(ClassName, Define) \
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

// The prepared depth and how a texel of it maps to view space; AO_VISIBILITY and AO_DENOISE of lilToonAmbientOcclusion.usf.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonAmbientOcclusionDepthParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AODepthTexture)
	SHADER_PARAMETER(FIntPoint, AOViewSize)
	SHADER_PARAMETER(FVector4f, AOTexelToViewRay)
	SHADER_PARAMETER(FVector2f, AOSceneRayOffset)
	SHADER_PARAMETER(float, AOPerspective)
END_SHADER_PARAMETER_STRUCT()

class FlilToonAmbientOcclusionPreparePS final : public FGlobalShader
{
public:
	LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(FlilToonAmbientOcclusionPreparePS, "AO_PREPARE")

	class FSamples : SHADER_PERMUTATION_SPARSE_INT("AO_SAMPLES", 1, 2, 4, 8);
	class FSceneDepthMS : SHADER_PERMUTATION_BOOL("AO_SCENE_DEPTH_MS");
	using FPermutationDomain = TShaderPermutationDomain<FSamples, FSceneDepthMS>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, lilColorTextureMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, lilDepthTextureMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, SceneDepthTextureMS)
		SHADER_PARAMETER(FIntPoint, AOLilViewMin)
		SHADER_PARAMETER(FScreenTransform, LilTexelToSceneDepthUV)
		SHADER_PARAMETER(FVector2f, SceneDepthTextureExtent)
		SHADER_PARAMETER(uint32, bAOSceneDepth)
		SHADER_PARAMETER(uint32, bAOReceiversWriteDepth)
		SHADER_PARAMETER(uint32, bAOSceneOccluders)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonAmbientOcclusionPreparePS, "/Plugin/lilToonUE/Private/lilToonAmbientOcclusion.usf", "PreparePS", SF_Pixel);

class FlilToonAmbientOcclusionDepthMipPS final : public FGlobalShader
{
public:
	LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(FlilToonAmbientOcclusionDepthMipPS, "AO_DEPTH_MIP")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, AODepthInput)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonAmbientOcclusionDepthMipPS, "/Plugin/lilToonUE/Private/lilToonAmbientOcclusion.usf", "DepthMipPS", SF_Pixel);

class FlilToonAmbientOcclusionVisibilityPS final : public FGlobalShader
{
public:
	LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(FlilToonAmbientOcclusionVisibilityPS, "AO_VISIBILITY")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonAmbientOcclusionDepthParameters, Depth)
		SHADER_PARAMETER(float, AORadiusPixels)
		SHADER_PARAMETER(float, AOThickness)
		SHADER_PARAMETER(uint32, AOSliceCount)
		SHADER_PARAMETER(uint32, AOStepCount)
		SHADER_PARAMETER(float, AOMaxMip)
		SHADER_PARAMETER(FVector2f, AOTapMin)
		SHADER_PARAMETER(FVector2f, AOTapMax)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonAmbientOcclusionVisibilityPS, "/Plugin/lilToonUE/Private/lilToonAmbientOcclusion.usf", "VisibilityPS", SF_Pixel);

class FlilToonAmbientOcclusionDenoisePS final : public FGlobalShader
{
public:
	LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(FlilToonAmbientOcclusionDenoisePS, "AO_DENOISE")

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonAmbientOcclusionDepthParameters, Depth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOVisibilityTexture)
		SHADER_PARAMETER(int32, AODenoiseStep)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonAmbientOcclusionDenoisePS, "/Plugin/lilToonUE/Private/lilToonAmbientOcclusion.usf", "DenoisePS", SF_Pixel);

// Intensity and color of the occlusion; AO_FACTOR and AO_APPLY of lilToonAmbientOcclusion.usf.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonAmbientOcclusionColorParameters, )
	SHADER_PARAMETER(FVector3f, AOColor)
	SHADER_PARAMETER(float, AOIntensity)
END_SHADER_PARAMETER_STRUCT()

class FlilToonAmbientOcclusionFactorPS final : public FGlobalShader
{
public:
	LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(FlilToonAmbientOcclusionFactorPS, "AO_FACTOR")

	class FSamples : SHADER_PERMUTATION_SPARSE_INT("AO_SAMPLES", 1, 2, 4, 8);
	// The factor of the occlusion; off when only the cavity runs.
	class FOcclusion : SHADER_PERMUTATION_BOOL("AO_FACTOR_OCCLUSION");
	// Valleys and ridges from the normals of the receiver prepass.
	class FCavity : SHADER_PERMUTATION_BOOL("AO_FACTOR_CAVITY");
	using FPermutationDomain = TShaderPermutationDomain<FSamples, FOcclusion, FCavity>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonAmbientOcclusionColorParameters, Color)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonAmbientOcclusionDepthParameters, Depth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOVisibilityTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, lilColorTextureMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOReceiverNormalTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, AOReceiverMaskTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOReceiverDepthTexture)
		SHADER_PARAMETER(FIntPoint, AOLilViewMin)
		SHADER_PARAMETER(float, AOBounce)
		SHADER_PARAMETER(float, AORemapStart)
		SHADER_PARAMETER(float, AOInvSoftness)
		SHADER_PARAMETER(float, AOCavityValley)
		SHADER_PARAMETER(float, AOCavityRidge)
		SHADER_PARAMETER(float, AOCavitySampleSlack)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonAmbientOcclusionFactorPS, "/Plugin/lilToonUE/Private/lilToonAmbientOcclusion.usf", "FactorPS", SF_Pixel);

class FlilToonAmbientOcclusionApplyPS final : public FGlobalShader
{
public:
	LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY(FlilToonAmbientOcclusionApplyPS, "AO_APPLY")

	// The factor comes from the factor pass instead of straight from the visibility.
	class FFactor : SHADER_PERMUTATION_BOOL("AO_APPLY_FACTOR");
	// Sample count of the receive mask; 0 without one. With several samples the shader runs per sample.
	class FMaskSamples : SHADER_PERMUTATION_SPARSE_INT("AO_APPLY_MASK_SAMPLES", 0, 1, 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FFactor, FMaskSamples>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonAmbientOcclusionColorParameters, Color)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AODepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOVisibilityTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOFactorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOReceiveMaskTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, AOReceiveMaskTextureMS)
		SHADER_PARAMETER(FIntPoint, AOLilViewMin)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FlilToonAmbientOcclusionApplyPS, "/Plugin/lilToonUE/Private/lilToonAmbientOcclusion.usf", "ApplyPS", SF_Pixel);

#undef LILTOON_AMBIENT_OCCLUSION_SHADER_CLASS_BODY

// View depth of the lilToon view at its own size, with mips: positive for the lilToon that receives the occlusion,
// negative for every other texel. Only the texels of Rect are written, in every mip. Its first texel is a multiple of
// the coarsest mip's texel size, so each mip texel holds the depth of the first of the texels it covers.
// MipCount 1 leaves the mips out.
FRDGTextureRef AddlilToonAmbientOcclusionDepthPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	const FlilToonAmbientOcclusionSetup& Setup,
	const FIntRect& lilViewRect,
	const FIntRect& Rect,
	const int32 MipCount)
{
	const FIntPoint Size = lilViewRect.Size();
	FRDGTextureRef Depth = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Size, PF_R32_FLOAT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable, static_cast<uint8>(MipCount)),
		TEXT("lilToon.AmbientOcclusionDepth"));

	{
		FRDGTextureRef lilColor = Resources.lilColorMSAA.Target;
		FRDGTextureRef lilDepth = Resources.lilDepthMSAA.Target;
		FRDGTextureRef SceneDepth = Setup.bSceneDepthSeed ? Resources.SceneDepth : nullptr;
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonAmbientOcclusionPreparePS::FParameters>();
		Parameters->View = View.ViewUniformBuffer;
		const int32 Samples = FMath::Clamp<int32>(lilDepth->Desc.NumSamples, 1, 8);
		if (Samples > 1)
		{
			Parameters->lilColorTextureMS = lilColor;
			Parameters->lilDepthTextureMS = lilDepth;
		}
		else
		{
			Parameters->lilColorTexture = lilColor;
			Parameters->lilDepthTexture = lilDepth;
		}
		const bool bSceneDepthMS = SceneDepth && SceneDepth->Desc.NumSamples > 1;
		if (SceneDepth)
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
		Parameters->AOLilViewMin = lilViewRect.Min;
		Parameters->bAOSceneDepth = SceneDepth ? 1u : 0u;
		Parameters->bAOReceiversWriteDepth = Setup.bSeedHoldslilToonDepth ? 0u : 1u;
		Parameters->bAOSceneOccluders = Setup.bSceneOccluders ? 1u : 0u;
		Parameters->RenderTargets[0] = FRenderTargetBinding(Depth, ERenderTargetLoadAction::ENoAction, 0);
		FlilToonAmbientOcclusionPreparePS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonAmbientOcclusionPreparePS::FSamples>(Samples);
		Permutation.Set<FlilToonAmbientOcclusionPreparePS::FSceneDepthMS>(bSceneDepthMS);
		TShaderMapRef<FlilToonAmbientOcclusionPreparePS> Shader(View.ShaderMap, Permutation);
		ClearUnusedGraphResources(Shader, Parameters);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonAmbientOcclusionPrepare %dx%d", Rect.Width(), Rect.Height()), Shader, Parameters,
			Rect);
	}

	TShaderMapRef<FlilToonAmbientOcclusionDepthMipPS> MipShader(View.ShaderMap);
	for (int32 Mip = 1; Mip < MipCount; ++Mip)
	{
		const FIntPoint MipSize(FMath::Max(1, Size.X >> Mip), FMath::Max(1, Size.Y >> Mip));
		// Every texel of this mip that a texel of Rect falls into.
		FIntRect MipRect(
			Rect.Min.X >> Mip, Rect.Min.Y >> Mip,
			FMath::DivideAndRoundUp(Rect.Max.X, 1 << Mip), FMath::DivideAndRoundUp(Rect.Max.Y, 1 << Mip));
		MipRect.Clip(FIntRect(FIntPoint::ZeroValue, MipSize));
		if (MipRect.Area() <= 0)
		{
			continue;
		}
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonAmbientOcclusionDepthMipPS::FParameters>();
		Parameters->AODepthInput = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Depth, Mip - 1));
		Parameters->RenderTargets[0] = FRenderTargetBinding(Depth, ERenderTargetLoadAction::ENoAction, static_cast<uint8>(Mip));
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonAmbientOcclusionDepthMip %dx%d", MipRect.Width(), MipRect.Height()), MipShader, Parameters,
			MipRect);
	}
	return Depth;
}

// How a texel of the prepared depth maps to view space. The lilToon passes may draw without UE's temporal jitter while
// the scene depth copied into lilDepth keeps it, so the scene's texels get the offset of the view's own projection.
FlilToonAmbientOcclusionDepthParameters MakelilToonAmbientOcclusionDepthParameters(
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	FRDGTextureRef Depth,
	const FIntPoint& Size)
{
	const FMatrix& Projection = View.ViewMatrices.GetViewToClip();
	const bool bPerspective = View.IsPerspectiveProjection();
	// Clip x = view x * M[0][0] + Offset.X * (view depth for a perspective projection, 1 for an orthographic one).
	const int32 OffsetRow = bPerspective ? 2 : 3;
	const FVector2D SceneOffset(Projection.M[OffsetRow][0], Projection.M[OffsetRow][1]);
	const FVector2D lilOffset = ShouldRemovelilToonProjectionJitter(View, Resources.bTemporalIntegration)
		? SceneOffset - View.ViewMatrices.GetTemporalAAJitter()
		: SceneOffset;
	const double ScaleX = Projection.M[0][0];
	const double ScaleY = Projection.M[1][1];

	FlilToonAmbientOcclusionDepthParameters Parameters;
	Parameters.AODepthTexture = Depth;
	Parameters.AOViewSize = Size;
	// Texel position p -> clip position (2 p.x / width - 1, 1 - 2 p.y / height), then out of the projection.
	Parameters.AOTexelToViewRay = FVector4f(
		static_cast<float>(2.0 / (Size.X * ScaleX)),
		static_cast<float>(-2.0 / (Size.Y * ScaleY)),
		static_cast<float>((-1.0 - lilOffset.X) / ScaleX),
		static_cast<float>((1.0 - lilOffset.Y) / ScaleY));
	Parameters.AOSceneRayOffset = FVector2f(
		static_cast<float>((-1.0 - SceneOffset.X) / ScaleX),
		static_cast<float>((1.0 - SceneOffset.Y) / ScaleY));
	Parameters.AOPerspective = bPerspective ? 1.0f : 0.0f;
	return Parameters;
}

// Visibility of every receiver of Rect by the visibility bitmask of the prepared depth around it, which DepthRect
// holds; 1 for the other texels of Rect.
FRDGTextureRef AddlilToonAmbientOcclusionVisibilityBitmaskPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonAmbientOcclusionSetup& Setup,
	const FlilToonAmbientOcclusionSampling& Sampling,
	const FlilToonAmbientOcclusionDepthParameters& DepthParameters,
	const FRDGTextureDesc& VisibilityDesc,
	const FIntRect& Rect,
	const FIntRect& DepthRect)
{
	const FIntPoint Size = VisibilityDesc.Extent;
	FRDGTextureRef Visibility = GraphBuilder.CreateTexture(VisibilityDesc, TEXT("lilToon.AmbientOcclusionVisibility"));
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonAmbientOcclusionVisibilityPS::FParameters>();
	Parameters->Depth = DepthParameters;
	Parameters->AORadiusPixels = GetlilToonAmbientOcclusionRadiusTexels(View, Size.X, Setup.Radius);
	Parameters->AOThickness = Setup.Thickness;
	Parameters->AOSliceCount = static_cast<uint32>(Sampling.SliceCount);
	Parameters->AOStepCount = static_cast<uint32>(Sampling.StepCount);
	Parameters->AOMaxMip = static_cast<float>(DepthParameters.AODepthTexture->Desc.NumMips - 1);
	Parameters->AOTapMin = FVector2f(DepthRect.Min);
	Parameters->AOTapMax = FVector2f(DepthRect.Max);
	Parameters->RenderTargets[0] = FRenderTargetBinding(Visibility, ERenderTargetLoadAction::ENoAction);
	TShaderMapRef<FlilToonAmbientOcclusionVisibilityPS> Shader(View.ShaderMap);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder, View.ShaderMap,
		RDG_EVENT_NAME("lilToonAmbientOcclusionVisibilityBitmask %dx%d (%d slices, %d steps)", Rect.Width(), Rect.Height(), Sampling.SliceCount, Sampling.StepCount),
		Shader, Parameters, Rect);
	return Visibility;
}
}

bool IslilToonAmbientOcclusionAllowed()
{
	return CVarlilToonAmbientOcclusion.GetValueOnAnyThread() != 0;
}

bool HaslilToonAmbientOcclusion(const FSceneView& View)
{
	return AlilToonPostProcessVolume::GetViewData(View).AmbientOcclusionIntensity > MinIntensity;
}

bool UseslilToonAmbientOcclusionCavity(const FSceneView& View)
{
	if (!IslilToonAmbientOcclusionAllowed() ||
		GetlilToonRendererSettingsSnapshot_RenderThread().GetDebugViewValue() != static_cast<uint32>(ElilToonDebugView::None))
	{
		return false;
	}
	const FlilToonPostProcessViewData Data = AlilToonPostProcessVolume::GetViewData(View);
	return Data.CavityValley > MinIntensity || Data.CavityRidge > MinIntensity;
}

bool IslilToonAmbientOcclusionReceiverQueue(const int32 RenderQueue)
{
	return RenderQueue <= LastOccludedRenderQueue;
}

bool UseslilToonAmbientOcclusionReceiveMask(const FlilToonResolvedViewMesh& Mesh)
{
	return Mesh.RenderQueue <= LastOccludedRenderQueue && Mesh.Mesh.RenderParameters->AmbientOcclusionReceive < 1.0f;
}

FlilToonAmbientOcclusionSetup ResolvelilToonAmbientOcclusion(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	const FlilToonViewRenderContext& Context)
{
	FlilToonAmbientOcclusionSetup Setup;
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	if (CVarlilToonAmbientOcclusion.GetValueOnRenderThread() == 0 ||
		Settings.GetDebugViewValue() != static_cast<uint32>(ElilToonDebugView::None) ||
		Resources.bReferenceTarget ||
		View.GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
		!Resources.lilColorMSAA.IsValid() ||
		!Resources.lilDepthMSAA.IsValid() ||
		Resources.lilDepthMSAA.Target->Desc.Extent != Resources.lilColorMSAA.Target->Desc.Extent ||
		Resources.lilDepthMSAA.Target->Desc.NumSamples != Resources.lilColorMSAA.Target->Desc.NumSamples ||
		Get_lilToonPassViewRect(View, Resources).Area() <= 0)
	{
		return Setup;
	}
	const FlilToonPostProcessViewData Data = AlilToonPostProcessVolume::GetViewData(View);
	const bool bOcclusion = HaslilToonAmbientOcclusion(View);
	// The cavity reads the normals that the receiver prepass draws for it (lilToonViewRenderContext.cpp).
	const bool bCavity = UseslilToonAmbientOcclusionCavity(View) &&
		Context.HasBucket(ElilToonViewPassBucket::AmbientOcclusionNormal) &&
		Resources.lilShadowReceiverDepth && Resources.lilShadowReceiverNormal && Resources.lilShadowReceiverMask;
	// The debug view shows the visibility of the occlusion and nothing of the cavity.
	const bool bShowVisibility = CVarlilToonAmbientOcclusionDebug.GetValueOnRenderThread() == 1;
	if (!bOcclusion && (!bCavity || bShowVisibility))
	{
		return Setup;
	}
	// The groups are in drawing order, by render queue first.
	const TArray<lilToon::Renderer::Internal::FlilToonForwardPassGroup>& Groups = Context.ForwardPassSchedule.Groups;
	int32 GroupIndex = Groups.IndexOfByPredicate([](const lilToon::Renderer::Internal::FlilToonForwardPassGroup& Group)
	{
		return Group.RenderQueue > LastOccludedRenderQueue;
	});
	if (GroupIndex == INDEX_NONE)
	{
		GroupIndex = Groups.Num();
	}
	if (GroupIndex <= 0)
	{
		// Nothing is drawn before the boundary.
		return Setup;
	}

	Setup.GroupIndex = GroupIndex;
	Setup.Intensity = Data.AmbientOcclusionIntensity;
	Setup.Radius = Data.AmbientOcclusionRadius;
	Setup.Thickness = Data.AmbientOcclusionThickness;
	Setup.Color = Data.AmbientOcclusionColor;
	Setup.Bounce = Data.AmbientOcclusionBounce;
	Setup.Threshold = Data.AmbientOcclusionThreshold;
	Setup.Softness = Data.AmbientOcclusionSoftness;
	Setup.bOcclusion = bOcclusion;
	Setup.CavityValley = bCavity ? Data.CavityValley : 0.0f;
	Setup.CavityRidge = bCavity ? Data.CavityRidge : 0.0f;
	Setup.Quality = Settings.AmbientOcclusionQuality;
	Setup.bSceneDepthSeed = Settings.bCopySceneDepthTolilDepth && Resources.SceneDepth != nullptr;
	const FlilToonGraphViewResources* GraphResources = GraphBuilder.Blackboard.Get<FlilToonGraphViewResources>();
	Setup.bSeedHoldslilToonDepth = Setup.bSceneDepthSeed &&
		Settings.EarlySceneDepthMode == ElilToonEarlySceneDepthMode::NoRestore &&
		GraphResources && GraphResources->EarlySceneDepthInstalledViews.Contains(&View);
	Setup.bSceneOccluders = Setup.bSceneDepthSeed && Settings.bAmbientOcclusionSceneOccluders;
	Setup.bShowVisibility = bShowVisibility;
	Setup.bReceiveMask = Context.ResolvedMeshes.ContainsByPredicate(UseslilToonAmbientOcclusionReceiveMask);
	if (bOcclusion && Settings.AmbientOcclusionMethod == ElilToonAmbientOcclusionMethod::RayTraced)
	{
		// The family asked for the ray tracing scene before its views were set up. A view that still cannot trace gets
		// the screen-space method, with everything below decided for that method.
		if (IslilToonRayTracedAmbientOcclusionSupported(View))
		{
			Setup.Method = ElilToonAmbientOcclusionMethod::RayTraced;
		}
		else
		{
			Setup.bRayTracedFallback = true;
		}
	}
	// Rays find their occluders in the ray tracing scene, and the cavity has none, so their rect only has to hold the
	// receivers.
	Setup.WorkRect = GetlilToonAmbientOcclusionWorkRect(
		View, Context, Get_lilToonPassViewRect(View, Resources).Size(),
		!bOcclusion || Setup.Method == ElilToonAmbientOcclusionMethod::RayTraced ? 0.0f : Setup.Radius);
	if (Setup.WorkRect.Area() <= 0)
	{
		// No lilToon mesh reaches the view.
		return FlilToonAmbientOcclusionSetup();
	}
	return Setup;
}

void AddlilToonAmbientOcclusionPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	const FlilToonAmbientOcclusionSetup& Setup,
	FRDGTextureRef ReceiveMask)
{
	check(Setup.IsEnabled());
	RDG_EVENT_SCOPE(GraphBuilder, "lilToonAmbientOcclusion");
	const FIntRect lilViewRect = Get_lilToonPassViewRect(View, Resources);
	const FIntPoint Size = lilViewRect.Size();
	const FlilToonAmbientOcclusionSampling Sampling = GetlilToonAmbientOcclusionSampling(Setup.Quality);

	// Each pass works on the texels the next one reads: a denoise pass reads the visibility around its texels, and the
	// visibility reads the depth next to a receiver for its normal. The depth rect starts on a texel of its coarsest mip,
	// so every mip texel that a tap reads inside it is one that was written.
	const FIntRect WorkRect = Setup.WorkRect;
	// The rays of a pixel are few and nothing accumulates them over time, so their second denoise pass spreads its taps
	// to average over more pixels. The visibility bitmask is smooth enough for the dense filter twice.
	const bool bRayTraced = Setup.Method == ElilToonAmbientOcclusionMethod::RayTraced;
	// Without the occlusion there is no visibility to denoise: the cavity alone runs Prepare, Factor and Apply.
	const int32 DenoisePassCount = Setup.bOcclusion ? Sampling.DenoisePassCount : 0;
	const bool bCavity = Setup.CavityValley > 0.0f || Setup.CavityRidge > 0.0f;
	const auto GetDenoiseStep = [bRayTraced](const int32 Pass) { return bRayTraced ? 1 << Pass : 1; };
	// Texels around the work rect that the denoise passes from this one on read.
	const auto GetDenoiseReachFrom = [DenoisePassCount, &GetDenoiseStep](const int32 FirstPass)
	{
		int32 Reach = 0;
		for (int32 Pass = FirstPass; Pass < DenoisePassCount; ++Pass)
		{
			Reach += DenoiseReach * GetDenoiseStep(Pass);
		}
		return Reach;
	};
	const FIntRect VisibilityRect = GrowlilToonAmbientOcclusionRect(WorkRect, GetDenoiseReachFrom(0), Size);
	FIntRect DepthRect = GrowlilToonAmbientOcclusionRect(VisibilityRect, 1, Size);
	// Only the depth taps of the visibility bitmask read the mips.
	const int32 DepthMipCount = bRayTraced || !Setup.bOcclusion ? 1 : GetlilToonAmbientOcclusionDepthMipCount(Size);
	const int32 CoarsestMipTexel = 1 << (DepthMipCount - 1);
	DepthRect.Min.X -= DepthRect.Min.X % CoarsestMipTexel;
	DepthRect.Min.Y -= DepthRect.Min.Y % CoarsestMipTexel;

	FRDGTextureRef Depth = AddlilToonAmbientOcclusionDepthPasses(GraphBuilder, View, Resources, Setup, lilViewRect, DepthRect, DepthMipCount);
	const FlilToonAmbientOcclusionDepthParameters DepthParameters = MakelilToonAmbientOcclusionDepthParameters(View, Resources, Depth, Size);

	// One visibility per pixel, whatever method finds the occluders.
	const FRDGTextureDesc VisibilityDesc = FRDGTextureDesc::Create2D(
		Size, PF_R8, FClearValueBinding::White, TexCreate_ShaderResource | TexCreate_RenderTargetable);
	FRDGTextureRef Visibility = nullptr;
	if (bRayTraced)
	{
		FlilToonRayTracedAmbientOcclusionInputs Inputs;
		Inputs.Depth = Depth;
		Inputs.ViewSize = Size;
		Inputs.TexelToViewRay = DepthParameters.AOTexelToViewRay;
		Inputs.SceneRayOffset = DepthParameters.AOSceneRayOffset;
		Inputs.bPerspective = DepthParameters.AOPerspective != 0.0f;
		Inputs.ViewUniformBuffer = MakelilToonPassViewShaderParameters(View, Resources).View.GetUniformBufferRef();
		Inputs.Rect = VisibilityRect;
		Inputs.Radius = Setup.Radius;
		Inputs.RayCount = Sampling.RayCount;
		Visibility = AddlilToonRayTracedAmbientOcclusionPass(GraphBuilder, View, Inputs);
		if (!ensureMsgf(Visibility, TEXT("The view lost its ray tracing scene after the ambient occlusion method was resolved.")))
		{
			return;
		}
	}
	else if (Setup.bOcclusion)
	{
		Visibility = AddlilToonAmbientOcclusionVisibilityBitmaskPass(
			GraphBuilder, View, Setup, Sampling, DepthParameters, VisibilityDesc, VisibilityRect, DepthRect);
	}

	TShaderMapRef<FlilToonAmbientOcclusionDenoisePS> DenoiseShader(View.ShaderMap);
	for (int32 Pass = 0; Pass < DenoisePassCount; ++Pass)
	{
		FRDGTextureRef Denoised = GraphBuilder.CreateTexture(VisibilityDesc, TEXT("lilToon.AmbientOcclusionDenoised"));
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonAmbientOcclusionDenoisePS::FParameters>();
		Parameters->Depth = DepthParameters;
		Parameters->AOVisibilityTexture = Visibility;
		Parameters->RenderTargets[0] = FRenderTargetBinding(Denoised, ERenderTargetLoadAction::ENoAction);
		Parameters->AODenoiseStep = GetDenoiseStep(Pass);
		const FIntRect DenoiseRect = GrowlilToonAmbientOcclusionRect(WorkRect, GetDenoiseReachFrom(Pass + 1), Size);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonAmbientOcclusionDenoise %dx%d", DenoiseRect.Width(), DenoiseRect.Height()),
			DenoiseShader, Parameters, DenoiseRect);
		Visibility = Denoised;
	}

	FlilToonAmbientOcclusionColorParameters ColorParameters;
	ColorParameters.AOColor = Setup.bShowVisibility ? FVector3f::ZeroVector : FVector3f(Setup.Color.R, Setup.Color.G, Setup.Color.B);
	ColorParameters.AOIntensity = Setup.bShowVisibility ? 1.0f : Setup.Intensity;

	// Factor: what the multi-bounce fill-in and the remap make of the visibility, per color channel, and the cavity.
	// Without a fill-in, a remap or cavity (or in the debug view), Apply takes the factor from the visibility itself.
	const bool bRemap = Setup.Softness < 1.0f;
	FRDGTextureRef Factor = nullptr;
	if (!Setup.bShowVisibility && (bCavity || Setup.Bounce > 0.0f || bRemap))
	{
		// A ridge takes the factor above 1.
		Factor = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(Size, bCavity ? PF_FloatRGBA : PF_R8G8B8A8, FClearValueBinding::White, TexCreate_ShaderResource | TexCreate_RenderTargetable),
			TEXT("lilToon.AmbientOcclusionFactor"));
		FRDGTextureRef lilColor = Resources.lilColorMSAA.Target;
		// Only the occlusion reads the lilToon color.
		const int32 Samples = Setup.bOcclusion ? FMath::Clamp<int32>(lilColor->Desc.NumSamples, 1, 8) : 1;
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonAmbientOcclusionFactorPS::FParameters>();
		Parameters->View = View.ViewUniformBuffer;
		Parameters->Color = ColorParameters;
		Parameters->Depth = DepthParameters;
		if (Setup.bOcclusion)
		{
			Parameters->AOVisibilityTexture = Visibility;
			if (Samples > 1)
			{
				Parameters->lilColorTextureMS = lilColor;
			}
			else
			{
				Parameters->lilColorTexture = lilColor;
			}
		}
		if (bCavity)
		{
			// The targets of the receiver prepass, laid out like the lilToon targets.
			Parameters->AOReceiverNormalTexture = Resources.lilShadowReceiverNormal;
			Parameters->AOReceiverMaskTexture = Resources.lilShadowReceiverMask;
			Parameters->AOReceiverDepthTexture = Resources.lilShadowReceiverDepth;
		}
		Parameters->AOCavityValley = Setup.CavityValley;
		Parameters->AOCavityRidge = Setup.CavityRidge;
		// The receiver prepass has one sample per pixel; the prepared depth is the nearest of the lilToon samples.
		Parameters->AOCavitySampleSlack = lilColor->Desc.NumSamples > 1 ? 0.5f : 0.0f;
		Parameters->AOLilViewMin = lilViewRect.Min;
		Parameters->AOBounce = Setup.Bounce;
		// The occlusion from Threshold x (1 - Softness) on, over a range as wide as Softness, becomes 0 to 1: continuous in
		// both values, the occlusion itself at Softness 1 and a step at the threshold towards Softness 0.
		const float Softness = FMath::Clamp(Setup.Softness, lilToon::PostProcess::MinAmbientOcclusionSoftness, 1.0f);
		Parameters->AORemapStart = bRemap ? Setup.Threshold * (1.0f - Softness) : 0.0f;
		Parameters->AOInvSoftness = bRemap ? 1.0f / Softness : 1.0f;
		Parameters->RenderTargets[0] = FRenderTargetBinding(Factor, ERenderTargetLoadAction::ENoAction);
		FlilToonAmbientOcclusionFactorPS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonAmbientOcclusionFactorPS::FSamples>(Samples);
		Permutation.Set<FlilToonAmbientOcclusionFactorPS::FOcclusion>(Setup.bOcclusion);
		Permutation.Set<FlilToonAmbientOcclusionFactorPS::FCavity>(bCavity);
		TShaderMapRef<FlilToonAmbientOcclusionFactorPS> Shader(View.ShaderMap, Permutation);
		ClearUnusedGraphResources(Shader, Parameters);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonAmbientOcclusionFactor %dx%d", WorkRect.Width(), WorkRect.Height()), Shader, Parameters,
			WorkRect);
	}

	// Apply: the color target takes source color x destination color. The debug view writes the visibility instead,
	// times the coverage in the target's alpha, as the lilToon color is premultiplied.
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonAmbientOcclusionApplyPS::FParameters>();
		Parameters->Color = ColorParameters;
		Parameters->AODepthTexture = Depth;
		if (Factor)
		{
			Parameters->AOFactorTexture = Factor;
		}
		else
		{
			Parameters->AOVisibilityTexture = Visibility;
		}
		// The mask has the layout and the sample count of the lilToon targets.
		const int32 MaskSamples = ReceiveMask ? FMath::Clamp<int32>(ReceiveMask->Desc.NumSamples, 1, 8) : 0;
		if (MaskSamples > 1)
		{
			Parameters->AOReceiveMaskTextureMS = ReceiveMask;
		}
		else if (MaskSamples == 1)
		{
			Parameters->AOReceiveMaskTexture = ReceiveMask;
		}
		Parameters->AOLilViewMin = lilViewRect.Min;
		Parameters->RenderTargets[0] = Make_lilToonRenderTargetBinding(Resources.lilColorMSAA, ERenderTargetLoadAction::ELoad);
		FRHIBlendState* BlendState = Setup.bShowVisibility
			? TStaticBlendState<CW_RGB, BO_Add, BF_DestAlpha, BF_Zero>::GetRHI()
			: TStaticBlendState<CW_RGB, BO_Add, BF_Zero, BF_SourceColor>::GetRHI();
		FlilToonAmbientOcclusionApplyPS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonAmbientOcclusionApplyPS::FFactor>(Factor != nullptr);
		Permutation.Set<FlilToonAmbientOcclusionApplyPS::FMaskSamples>(MaskSamples);
		TShaderMapRef<FlilToonAmbientOcclusionApplyPS> Shader(View.ShaderMap, Permutation);
		ClearUnusedGraphResources(Shader, Parameters);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("lilToonAmbientOcclusionApply %dx%d", WorkRect.Width(), WorkRect.Height()), Shader, Parameters,
			WorkRect + lilViewRect.Min, BlendState);
	}
}
