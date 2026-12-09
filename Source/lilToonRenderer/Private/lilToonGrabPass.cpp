#include "lilToonGemCoverageResolve.h"
#include "lilToonPlatformSupport.h"
#include "GlobalShader.h"
#include "GenerateMips.h"
#include "HAL/IConsoleManager.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "lilToonRenderResources.h"
#include "lilToonCompositePass.h"
#include "lilToonFilmLUT.h"
#include "lilToonLookLUT.h"
#include "lilToonRendererSettingsSnapshot.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonGrabPass, Log, All);

static TAutoConsoleVariable<int32> CVar_lilToonGrabPassLogResources(
	TEXT("r.lilToon.GrabPass.LogResources"), 0,
	TEXT("Log each refraction/Gem background capture's dimensions, format, mip count and RHI allocation size."),
	ECVF_RenderThreadSafe);

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonGrabPassResourceParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Captured)
END_SHADER_PARAMETER_STRUCT()

// HDRP RefractionBlur in lil_common_functions.ush samples
// min(sqrt(PerceptualRoughness * rsqrt(ClipW) * 5), 10), with ClipW in metres for
// perspective and 1 for orthographic. Roughness is at most one and visible surfaces
// are not nearer than the near plane, so deeper mips are never sampled.
static uint8 GetlilToonGrabMipCount(const FViewInfo& View, const FIntPoint Extent)
{
	const int32 FullChain = FMath::FloorLog2(FMath::Max(Extent.X, Extent.Y)) + 1;
	const float MinClipW = View.IsPerspectiveProjection()
		? FMath::Max(View.NearClippingDistance * 0.01f, UE_KINDA_SMALL_NUMBER) : 1.0f;
	const float MaxLod = FMath::Min(FMath::Sqrt(5.0f * FMath::InvSqrt(MinClipW)), 10.0f);
	return static_cast<uint8>(FMath::Clamp(FMath::CeilToInt(MaxLod) + 1, 1, FullChain));
}

class FlilToonGrabPassPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonGrabPassPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonGrabPassPS, FGlobalShader);
	class FSampleCount : SHADER_PERMUTATION_SPARSE_INT("LIL_GEM_SAMPLES", 1, 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FSampleCount>;
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLilTonemapCompParameters, TonemapComp)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonLookWhiteParameters, LookWhite)
		SHADER_PARAMETER(float, FilmSlope)
		SHADER_PARAMETER(float, FilmToe)
		SHADER_PARAMETER(float, FilmShoulder)
		SHADER_PARAMETER(float, FilmBlackClip)
		SHADER_PARAMETER(float, FilmWhiteClip)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Scene)
		SHADER_PARAMETER_SAMPLER(SamplerState, SceneSampler)
		SHADER_PARAMETER(FVector4f, SceneUVFromPixel)
		SHADER_PARAMETER(FVector4f, SceneUVBounds)
		SHADER_PARAMETER(FVector4f, WorkingPixelBounds)
		SHADER_PARAMETER(uint32, SceneIntegrated)
		SHADER_PARAMETER(uint32, ReferenceTarget)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, WorkingColor)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, WorkingMask)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, WorkingColorMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, WorkingMaskMS)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}
};
IMPLEMENT_GLOBAL_SHADER(FlilToonGrabPassPS, "/Plugin/lilToonUE/Private/lilToonGrabPass.usf", "MainPS", SF_Pixel);

FRDGTextureRef AddlilToonGrabPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FlilToonViewResources& Resources, ElilToonGrabPassKind Kind, FRDGTextureRef Target)
{
	const bool bAnonymous = Kind == ElilToonGrabPassKind::Anonymous;
	const bool bMipChain = Kind == ElilToonGrabPassKind::NamedMipChain;
	check(!Target || bAnonymous);
	FlilToonGrabPassPS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonGrabPassPS::FSampleCount>(Resources.lilColorMSAA.Target->Desc.NumSamples);
	TShaderMapRef<FlilToonGrabPassPS> Shader(View.ShaderMap, Permutation);
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonGrabPassPS::FParameters>();
	Parameters->Scene = Resources.GemSceneColor;
	Parameters->SceneSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	const FVector2f SceneExtent(Resources.GemSceneColor->Desc.Extent);
	const FVector2f Scale = FVector2f(Resources.SceneViewRect.Size()) / FVector2f(Resources.lilViewRect.Size()) / SceneExtent;
	const FVector2f Bias = FVector2f(Resources.SceneViewRect.Min) / SceneExtent - FVector2f(Resources.lilViewRect.Min) * Scale;
	Parameters->SceneUVFromPixel = FVector4f(Scale.X, Scale.Y, Bias.X, Bias.Y);
	// Bilinear clamp at the texture edge does not isolate a sub-view in a shared scene texture.
	const FVector2f UVMin = (FVector2f(Resources.SceneViewRect.Min) + FVector2f(0.5f)) / SceneExtent;
	const FVector2f UVMax = (FVector2f(Resources.SceneViewRect.Max) - FVector2f(0.5f)) / SceneExtent;
	Parameters->SceneUVBounds = FVector4f(UVMin.X, UVMin.Y, UVMax.X, UVMax.Y);
	Parameters->WorkingPixelBounds = FVector4f(Resources.lilViewRect.Min.X, Resources.lilViewRect.Min.Y,
		Resources.lilViewRect.Max.X - 1, Resources.lilViewRect.Max.Y - 1);
	Parameters->View = View.ViewUniformBuffer;
	// The scene background is always a pre-exposed scene texture, even when the
	// dedicated output will eventually be composited in Reference Color mode.
	SetlilToonTonemapCompParameters(Parameters->TonemapComp,
		GatherlilToonTonemapCompensationInputs(View, ElilToonCompositeLocation::SceneIntegrated));
	lilToon::Renderer::Private::SetlilToonFilmLUTParameters(GraphBuilder, View, Parameters->FilmLUT, true);
	lilToon::Renderer::Private::SetlilToonLookWhiteParameters(GraphBuilder, View, Parameters->LookWhite);
	Parameters->FilmSlope = View.FinalPostProcessSettings.FilmSlope;
	Parameters->FilmToe = View.FinalPostProcessSettings.FilmToe;
	Parameters->FilmShoulder = View.FinalPostProcessSettings.FilmShoulder;
	Parameters->FilmBlackClip = View.FinalPostProcessSettings.FilmBlackClip;
	Parameters->FilmWhiteClip = View.FinalPostProcessSettings.FilmWhiteClip;
	Parameters->SceneIntegrated = IslilToonSceneIntegratedCompositeLocation(
		GetlilToonRendererSettingsSnapshot_RenderThread().CompositeLocation) ? 1u : 0u;
	Parameters->ReferenceTarget = Resources.bReferenceTarget ? 1u : 0u;
	Parameters->WorkingColor = Resources.lilColorMSAA.Target;
	Parameters->WorkingColorMS = Resources.lilColorMSAA.Target;
	Parameters->WorkingMask = Resources.lilStencilMaskMSAA.Target;
	Parameters->WorkingMaskMS = Resources.lilStencilMaskMSAA.Target;
	EPixelFormat Format = Resources.lilColorMSAA.Target->Desc.Format;
	// BRP's vertical blur reads only non-negative RGB from its horizontal-pass snapshot.
	// Reference targets keep their full-precision source-space format.
	if (bAnonymous && !Resources.bReferenceTarget && UE::PixelFormat::HasCapabilities(PF_FloatR11G11B10,
		EPixelFormatCapabilities::RenderTarget | EPixelFormatCapabilities::TextureSample))
		Format = PF_FloatR11G11B10;
	auto Desc = FRDGTextureDesc::Create2D(Resources.lilTextureExtent, Format,
		FClearValueBinding::Transparent, TexCreate_RenderTargetable | TexCreate_ShaderResource);
	// Only a view with HDRP RefractionBlur needs the named capture's color pyramid.
	if (bMipChain)
		Desc.NumMips = GetlilToonGrabMipCount(View, Desc.Extent);
	FRDGTextureRef Captured = Target ? Target
		: GraphBuilder.CreateTexture(Desc, bAnonymous ? TEXT("lilToon.AnonymousGrabPass") : TEXT("lilToon.NamedGrabPass"));
	Parameters->RenderTargets[0] = FRenderTargetBinding(Captured, ERenderTargetLoadAction::ENoAction);
	ClearUnusedGraphResources(Shader, Parameters);
	FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap,
		RDG_EVENT_NAME("%s.Capture", bAnonymous ? TEXT("lilToon.AnonymousGrabPass") : TEXT("lilToon.NamedGrabPass")), Shader, Parameters,
		FIntRect(FIntPoint::ZeroValue, Resources.lilTextureExtent));
	if (bMipChain)
		FGenerateMips::Execute(GraphBuilder, View.GetFeatureLevel(), Captured,
			FGenerateMipsParams(), EGenerateMipsPass::Raster);
	if (CVar_lilToonGrabPassLogResources.GetValueOnRenderThread() != 0)
	{
		auto* Stats = GraphBuilder.AllocParameters<FlilToonGrabPassResourceParameters>();
		Stats->Captured = Captured;
		GraphBuilder.AddPass(RDG_EVENT_NAME("lilToon.GrabPassResourceInfo"), Stats, ERDGPassFlags::Readback,
			[Stats](FRHICommandListImmediate&)
		{
			const FRDGTextureRef Texture = Stats->Captured;
			bool bHasInfo = false;
			uint64 Bytes = 0ull;
			// Shipping RHIs may compile out resource info; the dimensions are still logged.
#if RHI_ENABLE_RESOURCE_INFO
			FRHIResourceInfo Info;
			bHasInfo = Texture->GetRHI()->GetResourceInfo(Info);
			if (bHasInfo) Bytes = Info.VRamAllocation.AllocationSize;
#endif
			UE_LOG(LoglilToonGrabPass, Display, TEXT("%s %dx%d mips=%d format=%s allocation_bytes=%llu available=%d"),
				Texture->Name, Texture->Desc.Extent.X, Texture->Desc.Extent.Y, Texture->Desc.NumMips,
				GPixelFormats[Texture->Desc.Format].Name, Bytes, bHasInfo);
		});
	}
	return Captured;
}
