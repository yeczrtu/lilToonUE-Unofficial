#include "lilToonRenderPasses.h"
#include "lilToonPlatformSupport.h"
#include "lilToonRenderPassesInternal.h"
#include "MeshPassProcessor.inl"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "LightSceneInfo.h"
#include "LightSceneProxy.h"
#include "RHI.h"
#include "RenderGraphBuilder.h"
#include "RenderResource.h"
#include "RenderUtils.h"
#include "RayTracingDefinitions.h"
#include "PixelShaderUtils.h"
#include "SceneManagement.h"
#include "SceneProxies/SkyLightSceneProxy.h"
#include "SceneCore.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonEngineShadow.h"
#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonRenderResources.h"
#include "lilToonRayTracedShadowPass.h"
#include "lilToonRendererSettingsSnapshot.h"

#include "lilToonRenderPassBindings.h"
#include "lilToonPipelineOutput.h"

using namespace lilToon::Renderer::Private;

namespace lilToon::Renderer::Private
{
// Keep physical HDR values until the material's exposure/clamp stage.
constexpr float GlilToonLightSanityMax = 1.0e20f;

class FlilToonEmptyAdditionalLightsUniformBuffer : public FRenderResource
{
public:
	void InitRHI(FRHICommandListBase&) override
	{
		const FlilToonAdditionalLightRenderParameters EmptyParameters;
		UniformBuffer =
			TUniformBufferRef<FlilToonAdditionalLightRenderParameters>::CreateUniformBufferImmediate(
				EmptyParameters,
				UniformBuffer_MultiFrame);
	}

	void ReleaseRHI() override
	{
		UniformBuffer.SafeRelease();
	}

	const TUniformBufferRef<FlilToonAdditionalLightRenderParameters>& GetUniformBuffer() const
	{
		check(UniformBuffer.IsValid());
		return UniformBuffer;
	}

private:
	TUniformBufferRef<FlilToonAdditionalLightRenderParameters> UniformBuffer;
};

TGlobalResource<FlilToonEmptyAdditionalLightsUniformBuffer> GEmptyAdditionalLightsUniformBuffer;

constexpr float GlilToonPhysicalLocalLightToUnityScale = 1.0f / (100.0f * 100.0f);

bool IslilToonSceneLightVisibleForView(
	const FViewInfo& View,
	const FLightSceneProxy& Proxy)
{
	if (!View.Family ||
		(Proxy.GetViewLightingChannelMask() & View.ViewLightingChannelMask) == 0u)
	{
		return false;
	}

	const FEngineShowFlags& ShowFlags = View.Family->EngineShowFlags;
	switch (Proxy.GetLightType())
	{
	case LightType_Directional:
		return ShowFlags.DirectionalLights;
	case LightType_Point:
		return ShowFlags.PointLights;
	case LightType_Spot:
		return ShowFlags.SpotLights;
	case LightType_Rect:
		return ShowFlags.RectLights;
	default:
		return false;
	}
}

bool IslilToonDirectionalLightVisibleForView(
	const FViewInfo& View,
	const FLightSceneProxy& Proxy)
{
	return IslilToonSceneLightVisibleForView(View, Proxy) &&
		!Proxy.GetColor().IsAlmostBlack();
}

bool DoeslilToonDirectionalLightRequestRayTracedShadows(
	const FViewInfo& View,
	const FLightSceneProxy& Proxy)
{
#if RHI_RAYTRACING
	if (!View.Family ||
		!View.Family->EngineShowFlags.DynamicShadows ||
		!Proxy.CastsDynamicShadow())
	{
		return false;
	}
	static const auto* DirectionalEnabled = IConsoleManager::Get().FindTConsoleVariableDataInt(
		TEXT("r.RayTracing.Shadows.Lights.Directional"));
	if (DirectionalEnabled && DirectionalEnabled->GetValueOnRenderThread() <= 0)
	{
		return false;
	}
	return lilToon::Renderer::Internal::DoesCastRayTracedShadowSettingAllowlilToonRayTracing(
		Proxy.CastsRaytracedShadow());
#else
	return false;
#endif
}

bool ShouldUse_lilToon_InlineRayTracingSceneShadow(const FViewInfo& View)
{
#if RHI_RAYTRACING
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	return lilToon::Platform::AllowsRayTracing(View.GetShaderPlatform()) && Settings.bReceiveSceneShadows &&
		Settings.SceneShadowMode == ElilToonSceneShadowMode::InlineRayTracing &&
		Settings.SceneShadowStrength > 0.0f &&
		GRHISupportsInlineRayTracing &&
		View.HasRayTracingScene();
#else
	return false;
#endif
}

// Per-light gate of the ScreenSpace and InlineRayTracing scene shadows. ShadowMap
// (EligibleLight) and RayTracedSoft (DoeslilToonDirectionalLightRequestRayTracedShadows)
// apply the same Cast Shadows / Cast Dynamic Shadows rule while selecting their
// lights; the inline ray query also honors an explicit Cast Ray Traced Shadows
// Disabled, as RayTracedSoft does.
bool DoeslilToonLightCastSceneShadow(
	const FViewInfo& View,
	const FLightSceneProxy& Proxy,
	const bool bInlineRayTracing)
{
	if (!View.Family ||
		!View.Family->EngineShowFlags.DynamicShadows ||
		!Proxy.CastsDynamicShadow())
	{
		return false;
	}
	return !bInlineRayTracing ||
		lilToon::Renderer::Internal::DoesCastRayTracedShadowSettingAllowlilToonRayTracing(
			Proxy.CastsRaytracedShadow());
}

FVector3f TolilToonLightColor(const FLinearColor& Color, float UnitScale)
{
	const auto Sanitize = [UnitScale](float Component)
	{
		const float Scaled = Component * UnitScale;
		return FMath::IsFinite(Scaled) ? FMath::Clamp(Scaled, 0.0f, GlilToonLightSanityMax) : 0.0f;
	};
	return FVector3f(
		Sanitize(Color.R), Sanitize(Color.G), Sanitize(Color.B));
}

FVector3f TolilToonLightColor(const FVector3f& Color, float UnitScale)
{
	return TolilToonLightColor(FLinearColor(Color.X, Color.Y, Color.Z, 1.0f), UnitScale);
}

FLinearColor GetlilToonDirectionalIlluminance(const FLightSceneProxy& Proxy)
{
	// This receiver uses the engine's ground-level sun transmittance. It does
	// not bind another per-pixel atmosphere LUT into the full material.
	return Proxy.IsUsedAsAtmosphereSunLight()
		? Proxy.GetColor() * Proxy.GetAtmosphereTransmittanceTowardSun()
		: Proxy.GetColor();
}

float GetlilToonMainDirectionalLightIntensityScale()
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	return FMath::Max(Settings.MainDirectionalLightIntensityScale, 0.0f);
}

float GetlilToonAdditionalLightIntensityScale()
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	return FMath::Max(Settings.AdditionalLightIntensityScale, 0.0f);
}

FVector3f GetlilToonSurfaceToLightDirection(const FLightRenderParameters& LightParameters)
{
	return LightParameters.Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector3f(0.0f, 0.0f, 1.0f));
}

DEFINE_LOG_CATEGORY_STATIC(LoglilToonLights, Log, All);
TAutoConsoleVariable<int32> CVarAdditionalLightLog(TEXT("r.lilToon.AdditionalLights.Log"), 0,
	TEXT("1: log, per view and frame, how many scene lights were visible, how many reach a lilToon mesh and which were kept (scene order index)."),
	ECVF_RenderThreadSafe);

// Lights chosen for a primary view last frame, so a full budget does not swap lights every frame.
struct FlilToonAdditionalLightHistory { TArray<FLightComponentId> Lights; uint32 Frame = 0; };
TMap<uint32, FlilToonAdditionalLightHistory> GlilToonAdditionalLightHistory;

// How brightly a local light can light the nearest mesh it reaches. Negative when it reaches none,
// or when its packed colour is black: such a light must not take a place in the budget.
float ScorelilToonLocalLightForReceivers(
	const FLightSceneProxy& Proxy,
	const TConstArrayView<FBoxSphereBounds> Receivers,
	const float AdditionalLightIntensityScale)
{
	FLightRenderParameters LightParameters;
	Proxy.GetLightShaderParameters(LightParameters);
	// The scale the packing below applies to the light's shader colour.
	const float PackedColor = FMath::Max3(LightParameters.Color.R, LightParameters.Color.G, LightParameters.Color.B) *
		AdditionalLightIntensityScale *
		(Proxy.GetLightType() == LightType_Rect ? 0.5f : (Proxy.IsInverseSquared() ? GlilToonPhysicalLocalLightToUnityScale : 1.0f));
	if (!(PackedColor > UE_SMALL_NUMBER))
	{
		return -1.0f;
	}
	if (Receivers.IsEmpty())
	{
		// A view that only exports the main light attenuation: nothing to test against.
		return 0.0f;
	}
	const float InvRadius = 1.0f / FMath::Max(Proxy.GetRadius(), 1.0f);
	const FVector Origin = Proxy.GetOrigin();
	float Attenuation = -1.0f;
	for (const FBoxSphereBounds& Receiver : Receivers)
	{
		if (!Proxy.AffectsBounds(Receiver))
		{
			continue;
		}
		// Measured to the mesh's bounding sphere, but never nearer than a metre: a light inside the
		// sphere of a large mesh is ranked by its intensity, not by an inverse-square singularity.
		const float Distance = FMath::Max(static_cast<float>(FVector::Dist(Origin, Receiver.Origin) - Receiver.SphereRadius), 100.0f);
		Attenuation = FMath::Max(Attenuation, lilToon::Renderer::Internal::EvaluatelilToonLocalLightAttenuation(
			FMath::Square(Distance), InvRadius, Proxy.IsInverseSquared(), LightParameters.FalloffExponent));
	}
	return Attenuation < 0.0f ? -1.0f : Attenuation * PackedColor;
}

FlilToonViewLightParameters BuildlilToonViewLightParameters(
	const FViewInfo& View,
	const TConstArrayView<FBoxSphereBounds> Receivers,
	const uint32 HistoryKey)
{
	FlilToonViewLightParameters Result;
	Result.ReferenceEnvironment = AlilToonReferenceEnvironment::GetForScene(View.Family->Scene);
	Result.AdditionalLightsUniformBuffer =
		GEmptyAdditionalLightsUniformBuffer.GetUniformBuffer();
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	Result.DebugView = GetlilToonDebugViewValue();
	Result.RenderPipeline = Settings.RenderPipeline;
	// A lilToon Post Process Volume shifts the Built-in/URP reference per view. The pipeline output buffer
	// carries the matching 2^-offset shading exposure; exp2(0) keeps the project value bit-exact.
	const float ProjectReferenceIlluminanceLux = FMath::IsFinite(Settings.ReferenceIlluminanceLux) && Settings.ReferenceIlluminanceLux > 0.0f
		? FMath::Max(Settings.ReferenceIlluminanceLux, 0.0001f) : 3.14f;
	Result.ReferenceIlluminanceLux = ProjectReferenceIlluminanceLux * FMath::Exp2(GetlilToonReferenceIlluminanceOffsetEV(View));
	Result.CameraExposure = GetlilToonCameraExposureScale(View);
	Result.PipelineOutputUniformBuffer = CreatelilToonPipelineOutputUniformBuffer(View);
	Result.PipelineFilmShape = FVector4f(View.FinalPostProcessSettings.FilmSlope, View.FinalPostProcessSettings.FilmToe,
		View.FinalPostProcessSettings.FilmShoulder, View.FinalPostProcessSettings.FilmBlackClip);
	Result.PipelineFilmWhiteClip = View.FinalPostProcessSettings.FilmWhiteClip;
	Result.bWriteDebugOutputs = Settings.ShouldWriteDebugOutputs(View.GetFeatureLevel());
	Result.EnvironmentSHBoost = Settings.EnvironmentSHBoost;
	Result.EnvironmentDirectStrength = FMath::Max(Settings.EnvironmentDirectStrength, 0.0f);
	Result.EnvironmentIndirectStrength = FMath::Max(Settings.EnvironmentIndirectStrength, 0.0f);
	Result.bUseInlineRayTracingSceneShadow = ShouldUse_lilToon_InlineRayTracingSceneShadow(View);
	// Set below, once a chosen light needs it: a view without such a light keeps its usual shaders.
	const bool bCanTraceLocalShadows = ShouldTracelilToonLocalShadows(View);
	const FScene* Scene = View.Family && View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
	if (Scene && Scene->SkyLight && Scene->SkyLight->ProcessedTexture && View.Family->EngineShowFlags.SkyLighting)
	{
		Result.ReflectionEnvironmentTexture = Scene->SkyLight->ProcessedTexture;
	}
	Result.ReflectionCaptures = BuildlilToonViewReflectionCaptures(View);

	// Scene->Lights is the sole scene-container traversal. The compact proxy
	// pointers retain scene order for both brightest-main selection and the
	// subsequent bounded additional-light pass.
	TArray<const FLightSceneProxy*, TInlineAllocator<32>> SceneLightCandidates;
	if (Scene)
	{
		SceneLightCandidates.Reserve(Scene->Lights.Num());
		for (const FLightSceneInfoCompact& LightInfoCompact : Scene->Lights)
		{
			const FLightSceneInfo* LightSceneInfo = LightInfoCompact.LightSceneInfo;
			if (const FLightSceneProxy* Proxy = LightSceneInfo ? LightSceneInfo->Proxy : nullptr)
			{
				SceneLightCandidates.Add(Proxy);
			}
		}
	}

	const FLightSceneProxy* BestProxy = nullptr;
	FVector3f BestDirection(0.0f, 0.0f, 1.0f);
	FLinearColor BestRawColor = FLinearColor::Black;
	float BestBrightness = -1.0f;
	float BestAngularRadius = 0.0f;
	bool bBestCastsRayTracedShadow = false;
	for (const FLightSceneProxy* Proxy : SceneLightCandidates)
	{
		if (Proxy->GetLightType() != LightType_Directional)
		{
			continue;
		}

		const bool bVisibleForView = IslilToonDirectionalLightVisibleForView(View, *Proxy);
		if (!bVisibleForView)
		{
			continue;
		}
		const FLinearColor RawColor = GetlilToonDirectionalIlluminance(*Proxy);
		const float Brightness = FMath::Max3(RawColor.R, RawColor.G, RawColor.B);
		if (!lilToon::Renderer::Internal::ShouldSelectMainDirectionalLightCandidate(
			bVisibleForView,
			Brightness,
			BestBrightness))
		{
			continue;
		}

		FLightRenderParameters LightParameters;
		Proxy->GetLightShaderParameters(LightParameters);
		BestProxy = Proxy;
		BestDirection = GetlilToonSurfaceToLightDirection(LightParameters);
		BestRawColor = RawColor;
		BestBrightness = Brightness;
		BestAngularRadius = FMath::Clamp(
			LightParameters.SourceRadius * Proxy->GetShadowSourceAngleFactor(),
			0.0f,
			0.9999f);
		bBestCastsRayTracedShadow =
			DoeslilToonDirectionalLightRequestRayTracedShadows(View, *Proxy);
	}

	const float MainDirectionalLightIntensityScale =
		GetlilToonMainDirectionalLightIntensityScale();
	// Per receiver-channel combinations avoid dropping lights that do not
	// belong to the brightest light's channel. HDRP's HQ directional blend is
	// independent of additional-light capacity and keeps the real shadow sun.
	for (uint32 Mask = 1u; Mask < 8u; ++Mask)
	{
		FVector3f WeightedDirection = FVector3f::ZeroVector;
		for (const FLightSceneProxy* Proxy : SceneLightCandidates)
		{
			if (Proxy->GetLightType() != LightType_Directional ||
				!IslilToonDirectionalLightVisibleForView(View, *Proxy) || (Proxy->GetLightingChannelMask() & Mask) == 0u) continue;
			FLightRenderParameters LightParameters;
			Proxy->GetLightShaderParameters(LightParameters);
			const FVector3f Color = TolilToonLightColor(GetlilToonDirectionalIlluminance(*Proxy), MainDirectionalLightIntensityScale);
			WeightedDirection += GetlilToonSurfaceToLightDirection(LightParameters) *
				FVector3f::DotProduct(Color, FVector3f(0.2126729f, 0.7151522f, 0.0721750f));
			Result.bHasHDRPDirectional[Mask] = true;
		}
		const FVector3f Direction = WeightedDirection.GetSafeNormal(0.000001f, FVector3f::ZeroVector);
		Result.HDRPDirectionalDirection[Mask] = Direction;
		for (const FLightSceneProxy* Proxy : SceneLightCandidates)
		{
			if (Proxy->GetLightType() != LightType_Directional ||
				!IslilToonDirectionalLightVisibleForView(View, *Proxy) || (Proxy->GetLightingChannelMask() & Mask) == 0u) continue;
			FLightRenderParameters LightParameters;
			Proxy->GetLightShaderParameters(LightParameters);
			Result.HDRPDirectionalColor[Mask] += TolilToonLightColor(GetlilToonDirectionalIlluminance(*Proxy), MainDirectionalLightIntensityScale) *
				FMath::Clamp(FVector3f::DotProduct(Direction, GetlilToonSurfaceToLightDirection(LightParameters)), 0.0f, 1.0f);
		}
	}
	if (BestProxy)
	{
		const FVector3f Direction = BestDirection.GetSafeNormal(
			UE_SMALL_NUMBER,
			FVector3f(0.0f, 0.0f, 1.0f));
		Result.bHasMainLight = true;
		Result.bHasSceneMainLight = true;
		Result.MainSceneLight = BestProxy;
		Result.bMainLightCastsRayTracedShadow = bBestCastsRayTracedShadow;
		Result.bMainLightCastsSceneShadow = DoeslilToonLightCastSceneShadow(
			View,
			*BestProxy,
			Result.bUseInlineRayTracingSceneShadow);
		Result.MainLightDirection = Direction;
		Result.MainLightAngularRadius = BestAngularRadius;
		Result.MainLightColor = TolilToonLightColor(
			BestRawColor,
			MainDirectionalLightIntensityScale);
		Result.MainLightChannelMask = BestProxy->GetLightingChannelMask();
	}
	else
	{
		const FForwardLightUniformParameters* ForwardLightParameters =
			View.ForwardLightingResources.ForwardLightUniformParameters;
		FVector3f ForwardDirection = ForwardLightParameters
			? ForwardLightParameters->DirectionalLightDirection
			: FVector3f::ZeroVector;
		if (ForwardLightParameters &&
			ForwardLightParameters->HasDirectionalLight != 0u &&
			ForwardDirection.Normalize())
		{
			Result.bHasMainLight = true;
			Result.MainLightDirection = ForwardDirection;
			Result.MainLightColor = TolilToonLightColor(
				ForwardLightParameters->DirectionalLightColor,
				MainDirectionalLightIntensityScale);
			Result.MainLightChannelMask = 0x1u;
		}
		else if (!Settings.bUseMaterialMainLightFallback)
		{
			const FVector3f FallbackDirection(0.0f, 0.0f, 1.0f);
			Result.bHasMainLight = true;
			Result.MainLightDirection = FallbackDirection;
			Result.MainLightColor = FVector3f::ZeroVector;
			Result.MainLightChannelMask = 0xFFFFFFFFu;
		}
	}

	FlilToonFurTouchRenderParameters FurTouchParameters;
	uint32 FurTouchCount = 0u;
	for (const FLightSceneProxy* Proxy : SceneLightCandidates)
	{
		if (FurTouchCount >= static_cast<uint32>(GlilToonMaxFurTouchCount))
		{
			break;
		}
		if (Proxy->GetLightType() != LightType_Point)
		{
			continue;
		}

		const float RadiusCm = Proxy->GetRadius();
		const FLinearColor Color = Proxy->GetColor();
		const float ColorSum = Color.R + Color.G + Color.B;
		if (RadiusCm <= UE_SMALL_NUMBER ||
			FMath::Abs(FMath::Frac(RadiusCm) - 0.22f) >= 0.001f - ColorSum)
		{
			continue;
		}

		FLightRenderParameters LightParameters;
		Proxy->GetLightShaderParameters(LightParameters);
		FLightShaderParameters LightShaderParameters;
		LightParameters.MakeShaderParameters(View.ViewMatrices, 1.0f, LightShaderParameters);
		FurTouchParameters.PositionAndAttenuation[FurTouchCount] = FVector4f(
			LightShaderParameters.TranslatedWorldPosition,
			25.0f / FMath::Square(RadiusCm));
		FurTouchParameters.LightingChannelMask[FurTouchCount] = FVector4f(
			static_cast<float>(Proxy->GetLightingChannelMask()),
			0.0f,
			0.0f,
			0.0f);
		++FurTouchCount;
	}
	FurTouchParameters.Count = FurTouchCount;
	Result.FurTouchUniformBuffer =
		TUniformBufferRef<FlilToonFurTouchRenderParameters>::CreateUniformBufferImmediate(
			FurTouchParameters,
			UniformBuffer_SingleFrame);

	const int32 MaxAdditionalLights = FMath::Clamp(
		Settings.MaxAdditionalLights,
		0,
		GlilToonMaxAdditionalLightCount);
	if (View.Family && View.Family->EngineShowFlags.PointLights)
	{
		for (const FLightSceneProxy* Proxy : SceneLightCandidates)
		{
			if (Proxy->GetLightType() != LightType_Point ||
				!IslilToonSceneLightVisibleForView(View, *Proxy))
			{
				continue;
			}
			FLightRenderParameters LightParameters;
			Proxy->GetLightShaderParameters(LightParameters);
			FLightShaderParameters ShaderParameters;
			LightParameters.MakeShaderParameters(View.ViewMatrices, 1.0f, ShaderParameters);
			const FVector3f Position = ShaderParameters.TranslatedWorldPosition;
			const float InvRadius = ShaderParameters.InvRadius > UE_SMALL_NUMBER
				? ShaderParameters.InvRadius : 1.0f / FMath::Max(Proxy->GetRadius(), 1.0f);
			const FVector3f Color = TolilToonLightColor(ShaderParameters.Color,
				GetlilToonAdditionalLightIntensityScale() * (Proxy->IsInverseSquared() ? GlilToonPhysicalLocalLightToUnityScale : 1.0f));
			FlilToonGemPointLight& Light = Result.GemPointLights.AddDefaulted_GetRef();
			Light.Id = Proxy->GetLightComponentId();
			Light.PositionAndInvRadius = FVector4f(Position.X, Position.Y, Position.Z, InvRadius);
			Light.Color = FVector4f(Color.X, Color.Y, Color.Z,
				Proxy->IsInverseSquared() ? 1.0f : -(1.0f + FMath::Max(ShaderParameters.FalloffExponent, 0.0f)));
			Light.ChannelMask = Proxy->GetLightingChannelMask();
		}
	}

	// Gem always selects up to four vertex lights, independently of the toon pixel-light budget.
	if (MaxAdditionalLights <= 0)
	{
		return Result;
	}

	TOptional<FlilToonAdditionalLightRenderParameters> AdditionalLights;
	uint32 AdditionalLightCount = 0u;
	const auto StoreAdditionalLight = [&AdditionalLights, &AdditionalLightCount](
		const FVector4f& PositionAndType,
		const FVector4f& ColorAndInvRadius,
		const FVector4f& DirectionAndCone,
		const FVector4f& SpotAngles,
		const uint32 LightingChannelMask,
		const bool bCastsSceneShadow)
	{
		check(AdditionalLightCount < static_cast<uint32>(GlilToonMaxAdditionalLightCount));
		if (!AdditionalLights.IsSet())
		{
			AdditionalLights.Emplace();
		}

		FlilToonAdditionalLightRenderParameters& Parameters = AdditionalLights.GetValue();
		const int32 LightIndex = static_cast<int32>(AdditionalLightCount);
		Parameters.PositionAndType[LightIndex] = PositionAndType;
		Parameters.ColorAndInvRadius[LightIndex] = ColorAndInvRadius;
		Parameters.DirectionAndCone[LightIndex] = DirectionAndCone;
		Parameters.SpotAngles[LightIndex] = SpotAngles;
		// Y gates this light's ScreenSpace / InlineRayTracing shadow; Z/W hold
		// the Rect barn door, written by the caller.
		Parameters.LightingChannelMask[LightIndex] = FVector4f(
			static_cast<float>(LightingChannelMask),
			bCastsSceneShadow ? 1.0f : 0.0f,
			0.0f,
			0.0f);
		Parameters.Count = ++AdditionalLightCount;
	};

	const float AdditionalLightIntensityScale =
		GetlilToonAdditionalLightIntensityScale();

	// Choose the lights before packing them. A local light that reaches no lilToon mesh lights
	// nothing and is left out. When more remain than the budget holds, the ones that light a mesh
	// the most are kept. The kept lights stay in scene order, which is the order they are added in.
	struct FAdditionalLightCandidate { const FLightSceneProxy* Proxy; float Score; int32 SceneIndex; };
	TArray<FAdditionalLightCandidate, TInlineAllocator<64>> AdditionalLightCandidates;
	int32 VisibleSceneLightCount = 0;
	for (int32 SceneIndex = 0; SceneIndex < SceneLightCandidates.Num(); ++SceneIndex)
	{
		const FLightSceneProxy* Proxy = SceneLightCandidates[SceneIndex];
		if (!IslilToonSceneLightVisibleForView(View, *Proxy))
		{
			continue;
		}
		++VisibleSceneLightCount;
		const uint8 CandidateLightType = Proxy->GetLightType();
		if (CandidateLightType == LightType_Directional)
		{
			// The packing below drops a black directional light; it must not take a place first.
			if (Proxy != Result.MainSceneLight &&
				TolilToonLightColor(GetlilToonDirectionalIlluminance(*Proxy), MainDirectionalLightIntensityScale).GetMax() > UE_SMALL_NUMBER)
			{
				AdditionalLightCandidates.Add({Proxy, MAX_flt, SceneIndex});
			}
			continue;
		}
		if (CandidateLightType != LightType_Point && CandidateLightType != LightType_Spot && CandidateLightType != LightType_Rect)
		{
			continue;
		}
		const float Score = ScorelilToonLocalLightForReceivers(*Proxy, Receivers, AdditionalLightIntensityScale);
		if (Score >= 0.0f)
		{
			AdditionalLightCandidates.Add({Proxy, Score, SceneIndex});
		}
	}
	const int32 ReachingLightCount = AdditionalLightCandidates.Num();
	FlilToonAdditionalLightHistory* History = nullptr;
	if (HistoryKey != 0u)
	{
		if (GlilToonAdditionalLightHistory.Num() > 256) GlilToonAdditionalLightHistory.Reset();
		History = &GlilToonAdditionalLightHistory.FindOrAdd(HistoryKey);
	}
	const uint32 FrameNumber = View.Family ? View.Family->FrameNumber : 0u;
	if (AdditionalLightCandidates.Num() > MaxAdditionalLights)
	{
		// Every view of the same primary view in this frame gets the first view's choice: the shadow
		// map backend addresses the lights of all of them by one index.
		const bool bSameFrame = History && History->Frame == FrameNumber && !History->Lights.IsEmpty();
		const bool bRecent = History && FrameNumber - History->Frame <= 120u;
		TArray<int32, TInlineAllocator<64>> Order;
		Order.Reserve(AdditionalLightCandidates.Num());
		for (int32 Index = 0; Index < AdditionalLightCandidates.Num(); ++Index)
		{
			FAdditionalLightCandidate& Candidate = AdditionalLightCandidates[Index];
			if (bRecent && Candidate.Score < MAX_flt &&
				History->Lights.Contains(Candidate.Proxy->GetLightComponentId()))
			{
				Candidate.Score = bSameFrame ? MAX_flt : Candidate.Score * 1.2f;
			}
			Order.Add(Index);
		}
		Order.Sort([&AdditionalLightCandidates](const int32 A, const int32 B)
		{
			const FAdditionalLightCandidate& CandidateA = AdditionalLightCandidates[A];
			const FAdditionalLightCandidate& CandidateB = AdditionalLightCandidates[B];
			return CandidateA.Score != CandidateB.Score
				? CandidateA.Score > CandidateB.Score
				: CandidateA.Proxy->GetLightComponentId() < CandidateB.Proxy->GetLightComponentId();
		});
		Order.SetNum(MaxAdditionalLights);
		Order.Sort();
		TArray<FAdditionalLightCandidate, TInlineAllocator<64>> Kept;
		for (const int32 Index : Order)
		{
			Kept.Add(AdditionalLightCandidates[Index]);
		}
		AdditionalLightCandidates = MoveTemp(Kept);
	}
	if (History)
	{
		History->Frame = FrameNumber;
		History->Lights.Reset();
		for (const FAdditionalLightCandidate& Candidate : AdditionalLightCandidates)
		{
			History->Lights.Add(Candidate.Proxy->GetLightComponentId());
		}
	}

	if (CVarAdditionalLightLog.GetValueOnRenderThread())
	{
		FString Kept;
		for (const FAdditionalLightCandidate& Candidate : AdditionalLightCandidates)
		{
			Kept += FString::Printf(TEXT(" %d"), Candidate.SceneIndex);
		}
		UE_LOG(LoglilToonLights, Display, TEXT("AdditionalLights Key=%u Frame=%u Visible=%d Reach=%d Kept=%d:%s"),
			HistoryKey, FrameNumber, VisibleSceneLightCount, ReachingLightCount, AdditionalLightCandidates.Num(), *Kept);
	}

	for (const FAdditionalLightCandidate& Candidate : AdditionalLightCandidates)
	{
		const FLightSceneProxy* const Proxy = Candidate.Proxy;
		if (AdditionalLightCount >= static_cast<uint32>(MaxAdditionalLights))
		{
			break;
		}

		// Reject view-ineligible lights before they consume the bounded light budget.
		if (!IslilToonSceneLightVisibleForView(View, *Proxy))
		{
			continue;
		}

		const uint8 LightType = Proxy->GetLightType();
		if (LightType == LightType_Directional)
		{
			FLightRenderParameters LightParameters;
			Proxy->GetLightShaderParameters(LightParameters);
			const FVector3f LightColor = TolilToonLightColor(
				GetlilToonDirectionalIlluminance(*Proxy),
				MainDirectionalLightIntensityScale);
			const FVector3f Direction = GetlilToonSurfaceToLightDirection(LightParameters);
			// Identity, not orientation, identifies the selected main light.
			// Independent parallel suns still contribute to BRP/URP additional light.
			if (Proxy == Result.MainSceneLight || LightColor.GetMax() <= UE_SMALL_NUMBER)
			{
				continue;
			}

			Result.AdditionalSceneLights.Add(Proxy);
			StoreAdditionalLight(
				FVector4f(Direction.X, Direction.Y, Direction.Z, 3.0f),
				FVector4f(LightColor.X, LightColor.Y, LightColor.Z, 0.0f),
				FVector4f(0.0f, 0.0f, 1.0f, -1.0f),
				FVector4f(-1.0f, 1.0f, 0.0f, 0.0f),
				Proxy->GetLightingChannelMask(),
				DoeslilToonLightCastSceneShadow(View, *Proxy, Result.bUseInlineRayTracingSceneShadow));
			continue;
		}

		if (LightType != LightType_Point && LightType != LightType_Spot && LightType != LightType_Rect)
		{
			continue;
		}

		FLightRenderParameters LightParameters;
		Proxy->GetLightShaderParameters(LightParameters);

		FLightShaderParameters LightShaderParameters;
		LightParameters.MakeShaderParameters(View.ViewMatrices, 1.0f, LightShaderParameters);

		const FVector3f Position = LightShaderParameters.TranslatedWorldPosition;
		// The toon cone test expects the light's outward axis. UE's shader
		// Direction is the opposite (surface-to-light) vector.
		const FVector3f SpotDirection = FVector3f(Proxy->GetDirection()).GetSafeNormal(
			UE_SMALL_NUMBER,
			FVector3f(0.0f, 0.0f, 1.0f));
		const float InvRadius = LightShaderParameters.InvRadius > UE_SMALL_NUMBER
			? LightShaderParameters.InvRadius
			: 1.0f / FMath::Max(Proxy->GetRadius(), 1.0f);
		const FVector2f SpotAngles = LightType == LightType_Spot
			? LightShaderParameters.SpotAngles
			: FVector2f(-1.0f, 1.0f);
		const bool bRect = LightType == LightType_Rect;
		// Rect's shader color is twice surface luminance in UE's LTC contract.
		// Every profile packs the luminance; the shader's rect evaluation
		// returns illuminance per unit of it.
		const FVector3f LocalLightColor = TolilToonLightColor(
			LightShaderParameters.Color,
			AdditionalLightIntensityScale * (bRect ? 0.5f : (Proxy->IsInverseSquared() ? GlilToonPhysicalLocalLightToUnityScale : 1.0f)));
		if (!lilToon::Renderer::Internal::ShouldIncludeAdditionalLightCandidate(
			LocalLightColor.GetMax() > UE_SMALL_NUMBER,
			false,
			Result.bHasMainLight,
			Result.MainLightDirection,
			SpotDirection))
		{
			continue;
		}

		Result.AdditionalSceneLights.Add(Proxy);
		Result.bTraceLocalShadows |= bCanTraceLocalShadows &&
			Proxy->CastsDynamicShadow() &&
			IslilToonLightRayTracedByMegaLights(View, *Proxy) &&
			lilToon::Renderer::Internal::DoesCastRayTracedShadowSettingAllowlilToonRayTracing(Proxy->CastsRaytracedShadow());
		StoreAdditionalLight(
			FVector4f(Position.X, Position.Y, Position.Z, bRect ? 4.0f : (LightType == LightType_Spot ? 2.0f : 1.0f)),
			FVector4f(LocalLightColor.X, LocalLightColor.Y, LocalLightColor.Z, InvRadius),
			FVector4f(SpotDirection.X, SpotDirection.Y, SpotDirection.Z, SpotAngles.X),
			FVector4f(SpotAngles.X, SpotAngles.Y, Proxy->IsInverseSquared() ? 1.0f : 0.0f, FMath::Max(LightShaderParameters.FalloffExponent, 0.0f)),
			Proxy->GetLightingChannelMask(),
			DoeslilToonLightCastSceneShadow(View, *Proxy, Result.bUseInlineRayTracingSceneShadow));
		if (bRect)
		{
			FlilToonAdditionalLightRenderParameters& Parameters = AdditionalLights.GetValue();
			const uint32 Index = AdditionalLightCount - 1u;
			const FVector3f Up = LightShaderParameters.Tangent.GetSafeNormal();
			const FVector3f Right = FVector3f::CrossProduct(Up, SpotDirection).GetSafeNormal();
			Parameters.RectRightAndHalfWidth[Index] = FVector4f(Right, LightShaderParameters.SourceRadius);
			Parameters.RectUpAndHalfHeight[Index] = FVector4f(Up, LightShaderParameters.SourceLength);
			Parameters.LightingChannelMask[Index].Z = LightShaderParameters.RectLightBarnCosAngle;
			Parameters.LightingChannelMask[Index].W = LightShaderParameters.RectLightBarnLength;
		}
	}

	if (AdditionalLights.IsSet())
	{
		Result.AdditionalLightCount = AdditionalLightCount;
		Result.AdditionalLightsUniformBuffer =
			TUniformBufferRef<FlilToonAdditionalLightRenderParameters>::CreateUniformBufferImmediate(
				AdditionalLights.GetValue(),
				UniformBuffer_SingleFrame);
	}
	return Result;
}

FlilToonSceneShadowBackendDecision ResolvelilToonSceneShadowBackendDecision(
	const FViewInfo& View,
	const FlilToonViewLightParameters& LightParameters,
	const bool bHasRayTracedSoftReceiver)
{
	FlilToonSceneShadowBackendDecision Decision;
	const FlilToonRendererSettingsSnapshot& Settings =
		GetlilToonRendererSettingsSnapshot_RenderThread();
	// Android requires an explicit ScreenSpace selection, independent of a saved
	// desktop RT preference.
	if (!lilToon::Platform::AllowsRayTracing(View.GetShaderPlatform()) &&
		(Settings.SceneShadowMode == ElilToonSceneShadowMode::InlineRayTracing ||
		 Settings.SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft))
	{
		return Decision;
	}

	if (!Settings.bReceiveSceneShadows || Settings.SceneShadowStrength <= 0.0f)
	{
		return Decision;
	}

	switch (Settings.SceneShadowMode)
	{
	case ElilToonSceneShadowMode::ShadowMap:
		if (View.Family && View.Family->EngineShowFlags.DynamicShadows &&
			View.GetFeatureLevel() >= ERHIFeatureLevel::SM5 && GPixelFormats[PF_ShadowDepth].Supported &&
			!(LightParameters.ReferenceEnvironment.bEnabled && LightParameters.ReferenceEnvironment.Shadow.bEnabled))
		{
			Decision.ActiveBackend = ElilToonSceneShadowMode::ShadowMap;
			const ElilToonEngineDirectionalShadow Engine = SelectlilToonEngineDirectionalShadow(View, LightParameters.MainSceneLight);
			Decision.bEngineDirectionalCascades = Engine == ElilToonEngineDirectionalShadow::Cascades;
			Decision.bEngineDirectionalVirtual = Engine == ElilToonEngineDirectionalShadow::VirtualShadowMap;
		}
		return Decision;

	case ElilToonSceneShadowMode::ScreenSpace:
		Decision.ActiveBackend = ElilToonSceneShadowMode::ScreenSpace;
		return Decision;

	case ElilToonSceneShadowMode::InlineRayTracing:
		Decision.ActiveBackend = ShouldUse_lilToon_InlineRayTracingSceneShadow(View)
			? ElilToonSceneShadowMode::InlineRayTracing
			: ElilToonSceneShadowMode::ScreenSpace;
		return Decision;

	case ElilToonSceneShadowMode::RayTracedSoft:
	{
		Decision.bHasEligibleRayTracedMainLight =
			LightParameters.bHasSceneMainLight &&
			LightParameters.bMainLightCastsRayTracedShadow &&
			(LightParameters.MainLightChannelMask & 0x7u) != 0u;
		if (!Decision.bHasEligibleRayTracedMainLight)
		{
			// A missing main light or an explicit Cast Ray Traced Shadows disable
			// is an intentional lighting state, not a backend failure to hide with
			// a screen-space fallback.
			return Decision;
		}
		if (!bHasRayTracedSoftReceiver)
		{
			// No receiver is an intentional per-view state, not a technical
			// backend failure. Keep the backend disabled and do not invoke the
			// configured screen-space fallback.
			return Decision;
		}

		if (IslilToonRayTracedShadowSupported(View))
		{
			Decision.ActiveBackend = ElilToonSceneShadowMode::RayTracedSoft;
		}
		else if (Settings.RayTracingFallbackMode ==
			ElilToonSceneShadowFallbackMode::ScreenSpace)
		{
			Decision.ActiveBackend = ElilToonSceneShadowMode::ScreenSpace;
			Decision.bUsedExplicitFallback = true;
		}
		return Decision;
	}

	case ElilToonSceneShadowMode::Disabled:
	default:
		return Decision;
	}
}

}
