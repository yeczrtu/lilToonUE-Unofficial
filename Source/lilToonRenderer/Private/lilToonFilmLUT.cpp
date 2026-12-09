#include "lilToonFilmLUT.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneManagement.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonCompositePass.h"
#include "lilToonPlatformSupport.h"

namespace
{
// Values of the engine shader's switches, from TonemapCommon.ush.
constexpr int32 TonemappingMethodFilmic = 0;  // TONEMAPPING_METHOD_Filmic
constexpr uint32 OutputDeviceLinearWithToneCurve = static_cast<uint32>(EDisplayOutputFormat::HDR_LinearWithToneCurve);
constexpr uint32 OutputGamutSRGB = static_cast<uint32>(EDisplayColorGamut::sRGB_D65);
}

/**
 * Runs the engine's own PostProcessCombineLUTs.usf. The plugin does not reproduce the
 * tone mapping chain; it only chooses the shader's inputs: the view's film curve and
 * tone stages, no color grading, and linear output with the tone curve applied.
 * The members are the loose parameters that shader reads in this permutation.
 */
class FlilToonFilmLUTCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonFilmLUTCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonFilmLUTCS, FGlobalShader);

	static constexpr int32 GroupSize = 4;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FWorkingColorSpaceShaderParameters, WorkingColorSpace)
		SHADER_PARAMETER(FVector4f, OverlayColor)
		SHADER_PARAMETER(FVector3f, ColorScale)
		SHADER_PARAMETER(FVector4f, ColorSaturation)
		SHADER_PARAMETER(FVector4f, ColorContrast)
		SHADER_PARAMETER(FVector4f, ColorGamma)
		SHADER_PARAMETER(FVector4f, ColorGain)
		SHADER_PARAMETER(FVector4f, ColorOffset)
		SHADER_PARAMETER(FVector4f, ColorSaturationShadows)
		SHADER_PARAMETER(FVector4f, ColorContrastShadows)
		SHADER_PARAMETER(FVector4f, ColorGammaShadows)
		SHADER_PARAMETER(FVector4f, ColorGainShadows)
		SHADER_PARAMETER(FVector4f, ColorOffsetShadows)
		SHADER_PARAMETER(FVector4f, ColorSaturationMidtones)
		SHADER_PARAMETER(FVector4f, ColorContrastMidtones)
		SHADER_PARAMETER(FVector4f, ColorGammaMidtones)
		SHADER_PARAMETER(FVector4f, ColorGainMidtones)
		SHADER_PARAMETER(FVector4f, ColorOffsetMidtones)
		SHADER_PARAMETER(FVector4f, ColorSaturationHighlights)
		SHADER_PARAMETER(FVector4f, ColorContrastHighlights)
		SHADER_PARAMETER(FVector4f, ColorGammaHighlights)
		SHADER_PARAMETER(FVector4f, ColorGainHighlights)
		SHADER_PARAMETER(FVector4f, ColorOffsetHighlights)
		SHADER_PARAMETER(float, ColorCorrectionShadowsMax)
		SHADER_PARAMETER(float, ColorCorrectionHighlightsMin)
		SHADER_PARAMETER(float, ColorCorrectionHighlightsMax)
		SHADER_PARAMETER(float, LUTInvMax)
		SHADER_PARAMETER(float, LUTSize)
		SHADER_PARAMETER(float, InnerLUTSize)
		SHADER_PARAMETER(float, WhiteTemp)
		SHADER_PARAMETER(float, WhiteTint)
		SHADER_PARAMETER(uint32, bIsTemperatureWhiteBalance)
		SHADER_PARAMETER(float, BlueCorrection)
		SHADER_PARAMETER(float, ExpandGamut)
		SHADER_PARAMETER(float, ToneCurveAmount)
		SHADER_PARAMETER(uint32, TonemappingSDRInvEOTF)
		SHADER_PARAMETER(float, FilmSlope)
		SHADER_PARAMETER(float, FilmToe)
		SHADER_PARAMETER(float, FilmShoulder)
		SHADER_PARAMETER(float, FilmBlackClip)
		SHADER_PARAMETER(float, FilmWhiteClip)
		SHADER_PARAMETER(FVector3f, MappingPolynomial)
		SHADER_PARAMETER(FVector3f, InverseGamma)
		SHADER_PARAMETER(uint32, OutputDevice)
		SHADER_PARAMETER(uint32, OutputGamut)
		SHADER_PARAMETER(float, OutputMaxLuminance)
		SHADER_PARAMETER(uint32, LUTShaper)
		SHADER_PARAMETER(float, InvLUTSizeMinusOne)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, RWOutputTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, InnerLUT)
		SHADER_PARAMETER_SAMPLER(SamplerState, InnerLUTSampler)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		// No LUT textures to blend, the film tone curve, and the generic (non-sRGB) output
		// device path, which honors OutputDevice.
		OutEnvironment.SetDefine(TEXT("BLENDCOUNT"), 1);
		OutEnvironment.SetDefine(TEXT("TONEMAPPING_METHOD"), TonemappingMethodFilmic);
		OutEnvironment.SetDefine(TEXT("OUTPUT_DEVICE_SRGB"), 0);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonFilmLUTCS, "/Engine/Private/PostProcessCombineLUTs.usf", "MainCS", SF_Compute);

namespace lilToon::Renderer::Private
{
namespace
{
struct FFilmLUTGraphCache
{
	struct FEntry
	{
		const FViewInfo* View = nullptr;
		bool bPerPixel = false;
		FRDGTextureRef LUT = nullptr;
	};
	TArray<FEntry, TInlineAllocator<4>> Entries;
};
}
}

RDG_REGISTER_BLACKBOARD_STRUCT(lilToon::Renderer::Private::FFilmLUTGraphCache);

namespace lilToon::Renderer::Private
{
namespace
{
// The tonemapper's LUT resolution, so the forward model interpolates on the same grid.
int32 GetlilToonFilmLUTSize()
{
	static const IConsoleVariable* LUTSize = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LUT.Size"));
	const int32 Size = LUTSize ? LUTSize->GetInt() : 32;
	return FMath::Clamp(Size, 8, 64);
}

void SetNeutralColorGrading(FlilToonFilmLUTCS::FParameters& Parameters)
{
	// Multipliers of one and offsets of zero make every color correction region the
	// identity, so the region weights only need to be well defined.
	const FVector4f One(1.0f, 1.0f, 1.0f, 1.0f);
	const FVector4f Zero(0.0f, 0.0f, 0.0f, 0.0f);
	Parameters.ColorSaturation = Parameters.ColorContrast = Parameters.ColorGamma = Parameters.ColorGain = One;
	Parameters.ColorSaturationShadows = Parameters.ColorContrastShadows = Parameters.ColorGammaShadows = Parameters.ColorGainShadows = One;
	Parameters.ColorSaturationMidtones = Parameters.ColorContrastMidtones = Parameters.ColorGammaMidtones = Parameters.ColorGainMidtones = One;
	Parameters.ColorSaturationHighlights = Parameters.ColorContrastHighlights = Parameters.ColorGammaHighlights = Parameters.ColorGainHighlights = One;
	Parameters.ColorOffset = Parameters.ColorOffsetShadows = Parameters.ColorOffsetMidtones = Parameters.ColorOffsetHighlights = Zero;
	Parameters.ColorCorrectionShadowsMax = 0.5f;
	Parameters.ColorCorrectionHighlightsMin = 0.5f;
	Parameters.ColorCorrectionHighlightsMax = 1.0f;
	// The white balance branch runs only away from 6500 K and zero tint.
	Parameters.WhiteTemp = 6500.0f;
	Parameters.WhiteTint = 0.0f;
	Parameters.bIsTemperatureWhiteBalance = 1;
	// No fade overlay, unit color scale, and y = x for the display remap polynomial.
	Parameters.OverlayColor = Zero;
	Parameters.ColorScale = FVector3f(1.0f, 1.0f, 1.0f);
	Parameters.MappingPolynomial = FVector3f(0.0f, 1.0f, 0.0f);
}
}

FRDGTextureRef GetlilToonFilmLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View, bool bPerPixel)
{
	FFilmLUTGraphCache& Cache = GraphBuilder.Blackboard.GetOrCreate<FFilmLUTGraphCache>();
	for (const FFilmLUTGraphCache::FEntry& Entry : Cache.Entries)
	{
		if (Entry.View == &View && Entry.bPerPixel == bPerPixel) return Entry.LUT;
	}

	const int32 Size = GetlilToonFilmLUTSize();
	FRDGTextureRef LUT = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create3D(FIntVector(Size, Size, Size), bPerPixel ? PF_FloatRGBA : PF_A32B32G32R32F, FClearValueBinding::None,
			TexCreate_ShaderResource | TexCreate_UAV),
		bPerPixel ? TEXT("lilToon.FilmLUT.PerPixel") : TEXT("lilToon.FilmLUT"));

	auto* Parameters = GraphBuilder.AllocParameters<FlilToonFilmLUTCS::FParameters>();
	FMemory::Memzero(*Parameters);
	Parameters->WorkingColorSpace = GDefaultWorkingColorSpaceUniformBuffer.GetUniformBufferRef();
	SetNeutralColorGrading(*Parameters);

	// The stages the compensation inverts: the view's film curve and its tone stages.
	const FPostProcessSettings& Settings = View.FinalPostProcessSettings;
	const FlilToonTonemapCompensationInputs Inputs =
		GatherlilToonTonemapCompensationInputs(View, ElilToonCompositeLocation::SceneIntegrated);
	Parameters->BlueCorrection = Inputs.BlueCorrection;
	Parameters->ExpandGamut = Inputs.ExpandGamut;
	Parameters->ToneCurveAmount = Inputs.ToneCurveAmount;
	Parameters->FilmSlope = Settings.FilmSlope;
	Parameters->FilmToe = Settings.FilmToe;
	Parameters->FilmShoulder = Settings.FilmShoulder;
	Parameters->FilmBlackClip = Settings.FilmBlackClip;
	Parameters->FilmWhiteClip = Settings.FilmWhiteClip;

	// Linear sRGB display color with the tone curve, before any display encoding, at the
	// SDR reference peak (100 nits), so the HDR remapping branch stays off. A unit gamma
	// leaves the film color as it is. The input keeps the default log shaper.
	Parameters->InverseGamma = FVector3f(1.0f, 1.0f, 1.0f);
	Parameters->OutputDevice = OutputDeviceLinearWithToneCurve;
	Parameters->OutputGamut = OutputGamutSRGB;
	Parameters->OutputMaxLuminance = 100.0f;
	Parameters->LUTShaper = 0;
	Parameters->TonemappingSDRInvEOTF = 0;

	// Float storage needs no headroom scale.
	Parameters->LUTInvMax = 1.0f;
	Parameters->LUTSize = static_cast<float>(Size);
	Parameters->InnerLUTSize = 1.0f;
	Parameters->InvLUTSizeMinusOne = 1.0f / static_cast<float>(Size - 1);
	Parameters->RWOutputTexture = GraphBuilder.CreateUAV(LUT);
	Parameters->InnerLUT = FRDGSystemTextures::Get(GraphBuilder).VolumetricBlack;
	Parameters->InnerLUTSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	TShaderMapRef<FlilToonFilmLUTCS> Shader(View.ShaderMap);
	const int32 Groups = FMath::DivideAndRoundUp(Size, FlilToonFilmLUTCS::GroupSize);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilToon FilmLUT %d", Size),
		Shader,
		Parameters,
		FIntVector(Groups, Groups, Groups));

	Cache.Entries.Add({&View, bPerPixel, LUT});
	return LUT;
}

void SetlilToonFilmLUTParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FlilToonFilmLUTParameters& OutParameters,
	bool bPerPixel)
{
	FRDGTextureRef LUT = GetlilToonFilmLUT(GraphBuilder, View, bPerPixel);
	OutParameters.TonemapCompFilmLUT = LUT;
	OutParameters.TonemapCompFilmLUTSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	OutParameters.TonemapCompFilmLUTSize = static_cast<float>(LUT->Desc.Depth);
}
}
