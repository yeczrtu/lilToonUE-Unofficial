#include "lilToonTonemapperViewExtension.h"

#include "Engine/BlendableInterface.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HighResScreenshot.h"
#include "PixelShaderUtils.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "PostProcess/PostProcessTonemap.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "SceneManagement.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "lilToonRendererSettings.h"

DECLARE_GPU_STAT_NAMED(lilToonTonemapper, TEXT("lilToonTonemapper"));

namespace
{
TAutoConsoleVariable<int32> CVarTonemapperMode(
	TEXT("r.lilToon.Tonemapper.Mode"), -1,
	TEXT("Scene-wide SDR tonemapper. Negative: project setting; 0: UE Standard; "
		"1: Khronos PBR Neutral; 2: AgX; 3: GT7; 4: AllenWP. Invalid values use UE Standard."),
	ECVF_RenderThreadSafe);

struct FTonemapperFamilyData final : ISceneViewFamilyExtentionData
{
	inline static const TCHAR* GSubclassIdentifier = TEXT("lilToonTonemapperFamilyData");
	virtual const TCHAR* GetSubclassIdentifier() const override { return GSubclassIdentifier; }
	ElilToonTonemapperMode Mode = ElilToonTonemapperMode::UEStandard;
	ESceneCaptureSource OriginalSource = SCS_FinalColorLDR;
	// Initialized once on the render thread before any view builds its passes.
	FTonemapperOutputDeviceParameters OutputDeviceParameters;
};

bool SupportsFamily(const FSceneViewFamily& Family)
{
#if PLATFORM_WINDOWS
	const FEngineShowFlags& Flags = Family.EngineShowFlags;
	if (!Family.RenderTarget || Family.Views.IsEmpty() || Family.UseDebugViewPS() || !Flags.PostProcessing || !Flags.Tonemapper ||
		Flags.PathTracing || Flags.VisualizeMotionBlur || Flags.ShaderComplexity || Flags.Wireframe ||
		// Calibration views use device encoding without invoking Tonemap callbacks.
		Flags.VisualizeCalibrationColor || Flags.VisualizeCalibrationGrayscale || Flags.VisualizeCalibrationCustom ||
		Flags.VisualizeDistanceFieldAO || Flags.VisualizeShadingModels ||
		Flags.VisualizeVolumetricCloudConservativeDensity || Flags.VisualizeVolumetricCloudEmptySpaceSkipping ||
		Family.RenderTarget->GetSceneHDREnabled())
	{
		return false;
	}
	const EDisplayOutputFormat Format = Family.RenderTarget->GetDisplayOutputFormat();
	if (Format != EDisplayOutputFormat::SDR_sRGB && Format != EDisplayOutputFormat::SDR_Rec709 &&
		Format != EDisplayOutputFormat::SDR_ExplicitGammaMapping)
	{
		return false;
	}
	static const auto* DumpHDR = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.BufferVisualizationDumpFramesAsHDR"));
	if ((DumpHDR && DumpHDR->GetValueOnGameThread() != 0) || GetHighResScreenshotConfig().bCaptureHDR)
	{
		return false;
	}
	// Every lilToon mode is a tone curve, so only final color that includes one is
	// supported: SDR display output, and the linear HDR_LinearWithToneCurve output
	// of Movie Render Queue, Final Color (with tone curve) scene captures and a
	// Float RGBA back buffer. SCS_FinalColorHDR (MRQ Disable Tone Curve, Final
	// Color HDR captures) has no tone curve and stays with UE.
	if (Family.SceneCaptureSource != SCS_FinalColorLDR && Family.SceneCaptureSource != SCS_FinalToneCurveHDR)
	{
		return false;
	}
	for (const FSceneView* View : Family.Views)
	{
		if (!View || IsMobilePlatform(View->GetShaderPlatform()) || View->GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
			View->bIsReflectionCapture || View->bIsPlanarReflection || View->bIsSceneCaptureCube)
		{
			return false;
		}
		FBlendableEntry* Iterator = nullptr;
		while (const FPostProcessMaterialNode* Node =
			View->FinalPostProcessSettings.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Iterator))
		{
			if (Node->GetLocation() == BL_ReplacingTonemapper)
			{
				return false;
			}
		}
	}
	return true;
#else
	return false;
#endif
}
}

bool IslilToonPostTonemapOutputLinear(const FSceneViewFamily& Family)
{
	// While the lilToon tonemapper is active the family renders SCS_FinalColorHDR;
	// its saved device is what the tonemapped scene color is encoded for.
	EDisplayOutputFormat Format;
	if (const auto* Data = Family.GetExtentionData<FTonemapperFamilyData>())
	{
		Format = static_cast<EDisplayOutputFormat>(Data->OutputDeviceParameters.OutputDevice);
	}
	else if (Family.RenderTarget)
	{
		Format = static_cast<EDisplayOutputFormat>(GetTonemapperOutputDeviceParameters(Family).OutputDevice);
	}
	else
	{
		return Family.SceneCaptureSource == SCS_FinalColorHDR || Family.SceneCaptureSource == SCS_FinalToneCurveHDR;
	}
	// HDR_LinearEXR is PQ-encoded despite its name (PostProcessCombineLUTs.usf).
	return Format == EDisplayOutputFormat::HDR_LinearNoToneCurve ||
		Format == EDisplayOutputFormat::HDR_LinearWithToneCurve;
}

class FlilToonTonemapperPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonTonemapperPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonTonemapperPS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FScreenTransform, SvPositionToSourceUV)
		SHADER_PARAMETER(FVector2f, SourceUVMin)
		SHADER_PARAMETER(FVector2f, SourceUVMax)
		SHADER_PARAMETER(uint32, Mode)
		SHADER_PARAMETER(uint32, OutputDevice)
		SHADER_PARAMETER(uint32, OutputGamut)
		SHADER_PARAMETER(uint32, SDRInvEOTF)
		SHADER_PARAMETER(FVector3f, InverseGamma)
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_REF(FWorkingColorSpaceShaderParameters, WorkingColorSpace)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SourceColor)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonTonemapperPS,
	"/Plugin/lilToonUE/Private/lilToonTonemapper.usf", "MainPS", SF_Pixel);

FlilToonTonemapperViewExtension::FlilToonTonemapperViewExtension(const FAutoRegister& AutoRegister)
	: FSceneViewExtensionBase(AutoRegister)
{
}

void FlilToonTonemapperViewExtension::BeginRenderViewFamily(FSceneViewFamily& Family)
{
	check(IsInGameThread());
	const int32 Override = CVarTonemapperMode.GetValueOnGameThread();
	const auto Mode = Override < 0 ? NormalizelilToonTonemapperMode(static_cast<int32>(
		GetDefault<UlilToonRendererSettings>()->TonemapperMode)) : NormalizelilToonTonemapperMode(Override);
	if (Mode == ElilToonTonemapperMode::UEStandard || !SupportsFamily(Family)) return;

	PreparedFamilies.Add(&Family, {Mode, Family.SceneCaptureSource});
	// UE retains exposure, bloom and numerical grading and allocates an FP16 output.
	// Leave Film*, ToneCurveAmount and the original view settings intact for users
	// of those settings, including the existing inverse-tonemap composite.
	Family.SceneCaptureSource = SCS_FinalColorHDR;
}

void FlilToonTonemapperViewExtension::PostCreateSceneRenderer(const FSceneViewFamily& Family, ISceneRenderer* Renderer)
{
	check(IsInGameThread());
	FPreparedFamily Prepared;
	if (!PreparedFamilies.RemoveAndCopyValue(&Family, Prepared)) return;
	// Construction copied the intermediate-output choice into the renderer. Restore
	// the caller's family immediately; it may be reused for another frame/capture.
	const_cast<FSceneViewFamily&>(Family).SceneCaptureSource = Prepared.OriginalSource;
	FSceneViewFamily& RenderFamily = static_cast<FSceneRenderer*>(Renderer)->ViewFamily;
	auto* Data = RenderFamily.GetOrCreateExtentionData<FTonemapperFamilyData>();
	Data->Mode = Prepared.Mode;
	Data->OriginalSource = Prepared.OriginalSource;
}

void FlilToonTonemapperViewExtension::PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& Family)
{
	if (auto* Data = Family.GetExtentionData<FTonemapperFamilyData>())
	{
		// UE's output CVars must be read on the render thread. Save the original
		// device, gamut and gamma once for all views, then retain HDR intermediate
		// output for the native tonemap pass for the rest of this family.
		TGuardValue<ESceneCaptureSource> RestoreSource(Family.SceneCaptureSource, Data->OriginalSource);
		Data->OutputDeviceParameters = GetTonemapperOutputDeviceParameters(Family);
	}
}

void FlilToonTonemapperViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View,
	FPostProcessingPassDelegateArray& Callbacks, bool bIsPassEnabled)
{
	if (PassId == EPostProcessingPass::Tonemap && bIsPassEnabled && View.Family &&
		View.Family->GetExtentionData<FTonemapperFamilyData>())
	{
		Callbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FlilToonTonemapperViewExtension::Tonemap_RenderThread));
	}
}

FScreenPassTexture FlilToonTonemapperViewExtension::Tonemap_RenderThread(FRDGBuilder& GraphBuilder,
	const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
	const auto* Data = View.Family->GetExtentionData<FTonemapperFamilyData>();
	const FScreenPassTexture Source = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	if (!Data || !Source.IsValid()) return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);

	const FTonemapperOutputDeviceParameters& Device = Data->OutputDeviceParameters;
	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Source, View.GetOverwriteLoadAction(), TEXT("lilToonTonemapper"));
	}
	const FScreenPassTextureViewport SourceViewport(Source);
	const FScreenPassTextureViewport OutputViewport(Output);
	const auto SourceViewportParameters = GetScreenPassTextureViewportParameters(SourceViewport);
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonTonemapperPS::FParameters>();
	Parameters->SvPositionToSourceUV =
		FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(SourceViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	Parameters->SourceUVMin = SourceViewportParameters.UVViewportBilinearMin;
	Parameters->SourceUVMax = SourceViewportParameters.UVViewportBilinearMax;
	Parameters->Mode = static_cast<uint32>(Data->Mode);
	Parameters->OutputDevice = Device.OutputDevice;
	Parameters->OutputGamut = Device.OutputGamut;
	Parameters->InverseGamma = Device.InverseGamma;
	static const auto* EOTF = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.LUT.TonemappingSDRInvEOTF"));
	static const auto* ColorGrading = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Color.Grading"));
	const int32 EOTFOverride = EOTF ? EOTF->GetValueOnRenderThread() : -1;
	// Use the same effective settings as UE when grading is disabled.
	const FPostProcessSettings& Settings = View.Family->EngineShowFlags.ColorGrading &&
		(!ColorGrading || ColorGrading->GetValueOnRenderThread() != 0) ?
		View.FinalPostProcessSettings : FPostProcessSettings::GetDefault();
	Parameters->SDRInvEOTF = EOTFOverride < 0 ?
		static_cast<uint32>(Settings.TonemappingMethod == ETonemappingMethod::StandardACES) :
		static_cast<uint32>(EOTFOverride);
	Parameters->View = View.ViewUniformBuffer;
	Parameters->WorkingColorSpace = GDefaultWorkingColorSpaceUniformBuffer.GetUniformBufferRef();
	Parameters->SourceColor = Source.Texture;
	Parameters->SourceSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	TShaderMapRef<FlilToonTonemapperPS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
	RDG_EVENT_SCOPE_STAT(GraphBuilder, lilToonTonemapper, "lilToonTonemapper");
	FPixelShaderUtils::AddFullscreenPass(GraphBuilder, GetGlobalShaderMap(View.GetFeatureLevel()),
		RDG_EVENT_NAME("lilToonTonemapper Mode=%u %dx%d", Parameters->Mode, Output.ViewRect.Width(), Output.ViewRect.Height()),
		Shader, Parameters, Output.ViewRect);
	return Output;
}
