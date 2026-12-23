#include "lilToonCoreView.h"

#include "lilToonFilmLUT.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderResource.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"

namespace
{
TAutoConsoleVariable<float> CVarWhiteIntensity(
	TEXT("r.lilToon.Look.WhiteIntensity"), 3.5f,
	TEXT("Scene intensity that authored white is written with. Higher shows a whiter white and feeds more bloom."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarPunch(
	TEXT("r.lilToon.Look.Punch"), 0.5f,
	TEXT("How much dark and middle values follow the view's film curve, 0 to 1. Deepens darks; 0 keeps the authored tones."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarVibrance(
	TEXT("r.lilToon.Look.Vibrance"), 0.2f,
	TEXT("Raises the saturation of moderately saturated colors, 0 to 1."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarExposureFollow(
	TEXT("r.lilToon.Look.ExposureFollow"), 1.0f,
	TEXT("How much lilToon follows the camera exposure, 0 to 1. 1 brightens and darkens it with the scene; 0 shows the same colors at every exposure."), ECVF_RenderThreadSafe);

// Camera exposure for the cases UE resolves deterministically: a fixed EV100
// and manual exposure without a compensation curve. UE's helpers for these are
// private to the Renderer module, so this follows the photometric definitions
// behind the settings:
// - EV100 of a physical camera (ISO 2720): log2(N^2 / t * 100 / S) for the
//   f-number N, exposure time t and ISO speed S. UE stores the shutter speed 1 / t.
// - Saturation-based exposure (ISO 12232; Lagarde and de Rousiers 2014, "Moving
//   Frostbite to Physically Based Rendering", 3.3): the luminance that saturates
//   the sensor is Lmax = 78 / (S * q) * 2^EV100, which at S = 100 is
//   0.78 / q * 2^EV100 for the lens attenuation q (r.EyeAdaptation.LensAttenuation).
//   Unless r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange is 1, UE
//   uses 1 for the factor before 2^EV100.
// - The pre-tonemap exposure is 2^bias / Lmax.
float GetSaturationLuminanceFactor()
{
	static const auto* CVarExtendLuminanceRange =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
	if (!CVarExtendLuminanceRange || CVarExtendLuminanceRange->GetValueOnRenderThread() != 1)
	{
		return 1.0f;
	}
	static const auto* CVarLensAttenuation =
		IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.EyeAdaptation.LensAttenuation"));
	// q defaults to 0.78 (factor 1) and is kept away from zero.
	const float LensAttenuation = CVarLensAttenuation ? CVarLensAttenuation->GetValueOnRenderThread() : 0.78f;
	return 0.78f / FMath::Max(LensAttenuation, 0.01f);
}

float GetSaturationLuminance(float EV100)
{
	return GetSaturationLuminanceFactor() * FMath::Exp2(EV100);
}

float GetPhysicalCameraEV100(const FPostProcessSettings& Settings)
{
	// N^2 / t * 100 / S, with 1 / t as stored.
	return FMath::Log2(FMath::Square(Settings.DepthOfFieldFstop) * Settings.CameraShutterSpeed * 100.0f /
		FMath::Max(Settings.CameraISO, 1.0f));
}

float GetManualExposure(const FViewInfo& ViewInfo)
{
	const FPostProcessSettings& Settings = ViewInfo.FinalPostProcessSettings;
	// Without "Apply Physical Camera Exposure" the camera is at EV100 0.
	const float EV100 = Settings.AutoExposureApplyPhysicalCameraExposure ? GetPhysicalCameraEV100(Settings) : 0.0f;
	return FMath::Exp2(Settings.AutoExposureBias) / FMath::Max(GetSaturationLuminance(EV100), UE_SMALL_NUMBER);
}

float GetFixedExposure(const FViewInfo& ViewInfo)
{
	// The viewport's fixed EV100 has no bias.
	return 1.0f / FMath::Max(GetSaturationLuminance(ViewInfo.Family->ExposureSettings.FixedEV100), UE_SMALL_NUMBER);
}

/** Camera exposure of the frame that is drawn, as the tonemapper will apply it. */
float GetCameraExposure(const FViewInfo& ViewInfo)
{
	float GlobalExposure = static_cast<const FSceneView&>(ViewInfo).GetLastEyeAdaptationExposure();
	if (ViewInfo.Family)
	{
		// A view without an eye-adaptation view state (a SceneCapture without
		// bCaptureEveryFrame/bAlwaysPersistRenderingState) runs no eye-adaptation
		// pass, and its tonemapper reads UE's default eye-adaptation buffer (1.0).
		// UE then ignores manual bias, physical camera and fixed EV100 for it, so
		// these formulas would disagree with the exposure actually applied.
		if (ViewInfo.Family->EngineShowFlags.EyeAdaptation && !ViewInfo.HasEyeAdaptationViewState())
		{
			GlobalExposure = 1.0f;
		}
		// UE gives the viewport fixed-EV override priority over the eye-adaptation
		// show flag. A manual compensation curve is evaluated by eye adaptation,
		// so retain its actual readback instead of rebuilding a bias-only exposure.
		else if (ViewInfo.Family->ExposureSettings.bFixed)
		{
			GlobalExposure = GetFixedExposure(ViewInfo);
		}
		else if (!ViewInfo.Family->EngineShowFlags.EyeAdaptation)
		{
			GlobalExposure = 1.0f;
		}
		else if (ViewInfo.FinalPostProcessSettings.AutoExposureMethod == AEM_Manual &&
			ViewInfo.FinalPostProcessSettings.AutoExposureBiasCurve == nullptr)
		{
			GlobalExposure = GetManualExposure(ViewInfo);
		}
	}
	if (!FMath::IsFinite(GlobalExposure) || GlobalExposure <= 0.0f)
	{
		// PreExposure is a storage scale and can be disabled or overridden. It
		// must never substitute for the physical camera's exposure multiplier.
		GlobalExposure = 1.0f;
	}

	return FMath::Clamp(GlobalExposure, 1.0e-8f, 1.0e8f);
}

constexpr int32 TableSize = 32;
constexpr int32 GroupSize = 4;
constexpr float MaxSceneIntensity = 64.0f;

/** What the tables depend on. 4-byte members only: compared as memory. */
struct FFilmKey
{
	float Slope, Toe, Shoulder, BlackClip, WhiteClip, BlueCorrection, ExpandGamut, ToneCurveAmount;
	int32 FilmLUTSize;
	bool operator==(const FFilmKey& Other) const { return FMemory::Memcmp(this, &Other, sizeof(FFilmKey)) == 0; }
};

/** Tables of the film curves in use, kept across frames. Several entries, for viewports and scene captures. */
class FLookCache : public FRenderResource
{
public:
	struct FEntry
	{
		FFilmKey Film;
		FVector3f Look = FVector3f::ZeroVector;
		float Exposure = 0.0f;
		TRefCountPtr<IPooledRenderTarget> Response, Inverse, Target, Input;
		uint64 LastUsed = 0;
	};
	TArray<FEntry> Entries;

	FEntry& FindOrAdd(const FFilmKey& Film)
	{
		FEntry* Entry = Entries.FindByPredicate([&Film](const FEntry& Candidate) { return Candidate.Film == Film; });
		if (!Entry)
		{
			Entries.RemoveAll([](const FEntry& Candidate) { return Candidate.LastUsed + 120 < GFrameCounterRenderThread; });
			Entry = &Entries.AddDefaulted_GetRef();
			Entry->Film = Film;
		}
		Entry->LastUsed = GFrameCounterRenderThread;
		return *Entry;
	}

	virtual void ReleaseRHI() override { Entries.Empty(); }
};
TGlobalResource<FLookCache> GLookCache;
}

class FlilToonCoreLookCS : public FGlobalShader
{
public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER(FVector3f, LookParameters)
		SHADER_PARAMETER(FVector4f, LookExposures)
		SHADER_PARAMETER(uint32, LookLUTSize)
		SHADER_PARAMETER(float, LookLUTInvSizeMinusOne)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LookInverseLUT)
		SHADER_PARAMETER_SAMPLER(SamplerState, LookInverseLUTSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, LookTargetLUT)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, RWLookLUT)
	END_SHADER_PARAMETER_STRUCT()

	FlilToonCoreLookCS() = default;
	FlilToonCoreLookCS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsPCPlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
	}
};

#define LILTOON_LOOK_SHADER(Name) \
	class Name final : public FlilToonCoreLookCS \
	{ \
	public: \
		DECLARE_GLOBAL_SHADER(Name); \
		SHADER_USE_PARAMETER_STRUCT(Name, FlilToonCoreLookCS); \
	};
LILTOON_LOOK_SHADER(FlilToonCoreLookInverseCS)
LILTOON_LOOK_SHADER(FlilToonCoreLookTargetCS)
LILTOON_LOOK_SHADER(FlilToonCoreLookInputCS)
#undef LILTOON_LOOK_SHADER
IMPLEMENT_GLOBAL_SHADER(FlilToonCoreLookInverseCS, "/Plugin/lilToonUE/Private/lilToonLookLUT.usf", "InverseCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonCoreLookTargetCS, "/Plugin/lilToonUE/Private/lilToonLookLUT.usf", "TargetCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonCoreLookInputCS, "/Plugin/lilToonUE/Private/lilToonLookLUT.usf", "ComposeInputCS", SF_Compute);

namespace
{
template <typename ShaderType>
FRDGTextureRef Bake(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, const TCHAR* Name, const FVector3f& Look, const float Exposure,
	FRDGTextureRef Inverse, FRDGTextureRef Target)
{
	FRDGTextureRef Table = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create3D(FIntVector(TableSize), PF_FloatRGBA, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), Name);
	auto* Parameters = GraphBuilder.AllocParameters<typename ShaderType::FParameters>();
	lilToon::Renderer::Private::SetlilToonFilmLUTParameters(GraphBuilder, View, Parameters->FilmLUT);
	Parameters->LookParameters = Look;
	Parameters->LookExposures = FVector4f(Exposure, 1.0f, 1.0f, 1.0f);
	Parameters->LookLUTSize = TableSize;
	Parameters->LookLUTInvSizeMinusOne = 1.0f / (TableSize - 1);
	Parameters->LookInverseLUT = Inverse;
	Parameters->LookInverseLUTSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->LookTargetLUT = Target;
	Parameters->RWLookLUT = GraphBuilder.CreateUAV(Table);
	TShaderMapRef<ShaderType> Shader(View.ShaderMap);
	ClearUnusedGraphResources(Shader, Parameters);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s", Name), Shader, Parameters, FIntVector(FMath::DivideAndRoundUp(TableSize, GroupSize)));
	return Table;
}
}

lilToon::Core::FLook lilToon::Core::GetLook(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	const FPostProcessSettings& Settings = View.FinalPostProcessSettings;
	const float CameraExposure = GetCameraExposure(View);
	FLook Out;
	Out.ScaleBias = FVector4f(
		(TableSize - 1.0f) / TableSize, 0.5f / TableSize, MaxSceneIntensity,
		FMath::Clamp(View.PreExposure, 1.0e-8f, 1.0e8f) / CameraExposure);

	FFilmKey Film;
	Film.Slope = Settings.FilmSlope;
	Film.Toe = Settings.FilmToe;
	Film.Shoulder = Settings.FilmShoulder;
	Film.BlackClip = Settings.FilmBlackClip;
	Film.WhiteClip = Settings.FilmWhiteClip;
	Film.BlueCorrection = FMath::Clamp(Settings.BlueCorrection, 0.0f, 1.0f);
	Film.ExpandGamut = FMath::Max(Settings.ExpandGamut, 0.0f);
	Film.ToneCurveAmount = FMath::Clamp(Settings.ToneCurveAmount, 0.0f, 1.0f);
	Film.FilmLUTSize = lilToon::Renderer::Private::GetlilToonFilmLUTSize();
	const FVector3f Parameters(
		FMath::Clamp(CVarWhiteIntensity.GetValueOnRenderThread(), 1.0f, 16.0f),
		FMath::Clamp(CVarPunch.GetValueOnRenderThread(), 0.0f, 1.0f),
		FMath::Clamp(CVarVibrance.GetValueOnRenderThread(), 0.0f, 1.0f));
	const float Exposure = FMath::Pow(FMath::Clamp(CameraExposure, 1.0e-8f, 1.0e8f), FMath::Clamp(CVarExposureFollow.GetValueOnRenderThread(), 0.0f, 1.0f));

	FLookCache::FEntry& Entry = GLookCache.FindOrAdd(Film);
	FRDGTextureRef Target = nullptr;
	if (Entry.Response && Entry.Inverse && Entry.Target && Entry.Look == Parameters)
	{
		Out.Film = GraphBuilder.RegisterExternalTexture(Entry.Response, TEXT("lilToon.FilmLUT"));
		Out.Inverse = GraphBuilder.RegisterExternalTexture(Entry.Inverse, TEXT("lilToon.LookInverse"));
		if (Entry.Input && FMath::IsNearlyEqual(Entry.Exposure, Exposure, Exposure * 1.0e-3f))
		{
			Out.Input = GraphBuilder.RegisterExternalTexture(Entry.Input, TEXT("lilToon.Look"));
			return Out;
		}
		Target = GraphBuilder.RegisterExternalTexture(Entry.Target, TEXT("lilToon.LookTarget"));
	}
	else
	{
		Out.Film = lilToon::Renderer::Private::GetlilToonFilmLUT(GraphBuilder, View);
		Out.Inverse = Bake<FlilToonCoreLookInverseCS>(GraphBuilder, View, TEXT("lilToon.LookInverse"), Parameters, Exposure, nullptr, nullptr);
		Target = Bake<FlilToonCoreLookTargetCS>(GraphBuilder, View, TEXT("lilToon.LookTarget"), Parameters, Exposure, Out.Inverse, nullptr);
		// Pooled now, not when the graph ends: a second view of this graph may ask for the same curve.
		Entry.Response = GraphBuilder.ConvertToExternalTexture(Out.Film);
		Entry.Inverse = GraphBuilder.ConvertToExternalTexture(Out.Inverse);
		Entry.Target = GraphBuilder.ConvertToExternalTexture(Target);
		Entry.Look = Parameters;
	}
	Out.Input = Bake<FlilToonCoreLookInputCS>(GraphBuilder, View, TEXT("lilToon.Look"), Parameters, Exposure, Out.Inverse, Target);
	Entry.Input = GraphBuilder.ConvertToExternalTexture(Out.Input);
	Entry.Exposure = Exposure;
	return Out;
}
