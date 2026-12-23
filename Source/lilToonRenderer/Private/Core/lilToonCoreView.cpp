#include "lilToonCoreView.h"

#include "../lilToonEngineShadow.h"
#include "HAL/IConsoleManager.h"
#include "LightSceneInfo.h"
#include "LightSceneProxy.h"
#include "PrimitiveSceneShaderData.h"
#include "RenderGraphBuilder.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SystemTextures.h"

IMPLEMENT_STATIC_UNIFORM_BUFFER_SLOT(lilToonCoreSlot);
IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FlilToonCoreViewParameters, "lilToonCore", lilToonCoreSlot);

namespace
{
TAutoConsoleVariable<int32> CVarMaxLocalLights(
	TEXT("r.lilToon.MaxLocalLights"), 8,
	TEXT("Point, spot and rect lights that light lilToon surfaces in a view, 0 to 8. The ones that light them most are kept."),
	ECVF_RenderThreadSafe | ECVF_Scalability);
TAutoConsoleVariable<float> CVarReferenceIlluminance(
	TEXT("r.lilToon.ReferenceIlluminance"), 3.14f,
	TEXT("Illuminance in lux under which a lilToon surface shows its colors as authored: Unity's light of intensity 1."),
	ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarShadowBias(
	TEXT("r.lilToon.ShadowBias"), 1.0f,
	TEXT("Receiver depth bias in texels where lilToon surfaces read the engine's cascaded shadow maps."),
	ECVF_RenderThreadSafe);

FVector4f ToVector(const FLinearColor& Color, const float W)
{
	return FVector4f(Color.R, Color.G, Color.B, W);
}

bool IsLightShown(const FViewInfo& View, const FLightSceneProxy& Light)
{
	if ((Light.GetViewLightingChannelMask() & View.ViewLightingChannelMask) == 0u)
	{
		return false;
	}
	const FEngineShowFlags& Show = View.Family->EngineShowFlags;
	switch (Light.GetLightType())
	{
	case LightType_Directional: return Show.DirectionalLights;
	case LightType_Point: return Show.PointLights;
	case LightType_Spot: return Show.SpotLights;
	case LightType_Rect: return Show.RectLights;
	default: return false;
	}
}

/** With the ground-level transmittance of the sky atmosphere, where the light is its sun. */
FLinearColor GetIlluminance(const FLightSceneProxy& Light)
{
	return Light.IsUsedAsAtmosphereSunLight() ? Light.GetColor() * Light.GetAtmosphereTransmittanceTowardSun() : Light.GetColor();
}

/** The directional light the engine prepared for forward surfaces, so that its shadow maps are at hand; else the brightest. */
const FLightSceneProxy* FindMainLight(const FViewInfo& View, const FScene& Scene)
{
	const FLightSceneProxy* Selected = View.ForwardLightingResources.SelectedForwardDirectionalLightProxy;
	if (Selected && IsLightShown(View, *Selected))
	{
		return Selected;
	}
	const FLightSceneProxy* Best = nullptr;
	for (const FLightSceneInfo* Info : Scene.DirectionalLights)
	{
		const FLightSceneProxy* Light = Info ? Info->Proxy : nullptr;
		if (Light && IsLightShown(View, *Light) && (!Best || Light->GetColor().GetMax() > Best->GetColor().GetMax()))
		{
			Best = Light;
		}
	}
	return Best;
}

/** What GetExponentialHeightFog() of HeightFogCommon.ush reads. The view holds the constants of this frame. */
void SetFog(const FViewInfo& View, FlilToonPipelineFogEyeParameters& Fog)
{
	Fog = FlilToonPipelineFogEyeParameters();
	Fog.ExponentialFogParameters = View.ExponentialFogParameters;
	Fog.ExponentialFogParameters2 = View.ExponentialFogParameters2;
	Fog.ExponentialFogParameters3 = View.ExponentialFogParameters3;
	// Z selects an inscattering cubemap, which this pass does not sample.
	Fog.ExponentialFogParameters3.Z = 0.0f;
	Fog.EndDistance = View.FogEndDistance;
	Fog.ExponentialFogColorParameter = FVector4f(View.ExponentialFogColor, 1.0f - View.FogMaxOpacity);
	Fog.SkyAtmosphereAmbientContributionColorScale = View.SkyAtmosphereAmbientContributionColorScale;
	// A negative W turns directional inscattering off.
	Fog.InscatteringLightDirection = FVector4f(FVector3f(View.InscatteringLightDirection),
		View.bUseDirectionalInscattering ? FMath::Max(View.DirectionalInscatteringStartDistance, 0.0f) : -1.0f);
	Fog.DirectionalInscatteringColor = FVector4f(FVector3f(View.DirectionalInscatteringColor), FMath::Max(View.DirectionalInscatteringExponent, 1.0e-4f));
	Fog.VolumetricFogAlbedo = View.VolumetricFogAlbedo;
	Fog.VolumetricFogPhaseG = View.VolumetricFogPhaseG;
}

void SetEnvironment(FRDGBuilder& GraphBuilder, const FViewInfo& View, FlilToonCoreViewParameters& Out)
{
	Out.VolumeTranslatedWorldToClip = FMatrix44f::Identity;
	const FEngineShowFlags& Show = View.Family->EngineShowFlags;
	const bool bLit = Show.Lighting;

	const FViewUniformShaderParameters& ViewParameters = *View.CachedViewUniformShaderParameters;
	const FLinearColor Sky = ViewParameters.SkyLightColor;
	// Without a sky light the engine binds a buffer whose values are not initialized.
	Out.SkyEnabled = bLit && ViewParameters.SkyIrradianceEnvironmentMap &&
		ViewParameters.SkyIrradianceEnvironmentMap != GIdentityPrimitiveBuffer.SkyIrradianceEnvironmentMapSRV.GetReference() &&
		ViewParameters.SkyLightAffectGlobalIlluminationFlag > 0.0f && Sky.GetMax() > 0.0f ? 1u : 0u;

	if (!bLit || !Show.GlobalIllumination || !Show.LumenGlobalIllumination ||
		View.FinalPostProcessSettings.DynamicGlobalIlluminationMethod != EDynamicGlobalIlluminationMethod::Lumen)
	{
		return;
	}
	// The getter is not const; nothing is changed here.
	const FLumenTranslucencyGIVolume& Volume = const_cast<FViewInfo&>(View).GetOwnLumenTranslucencyGIVolume();
	if (!Volume.HistoryTexture0 || !Volume.HistoryTexture1 || Volume.GridSize.GetMin() <= 0)
	{
		return;
	}
	Out.VolumeEnabled = 1u;
	Out.Volume0 = Volume.HistoryTexture0;
	Out.Volume1 = Volume.HistoryTexture1;
	Out.VolumeTranslatedWorldToClip = FMatrix44f(View.ViewMatrices.GetTranslatedViewMatrix() * View.ViewMatrices.ComputeProjectionNoAAMatrix());
	Out.VolumeGridZParams = FVector4f(FVector3f(Volume.GridZParams), 1.0f / Volume.GridSize.Z);
	Out.VolumeUVScaleAndMax = FVector4f(Volume.ScreenToResourceUV.X, Volume.ScreenToResourceUV.Y, Volume.ScreenToResourceMaxUV.X, Volume.ScreenToResourceMaxUV.Y);
}

void SetFogVolume(FRDGBuilder& GraphBuilder, const FViewInfo& View, FlilToonCoreViewParameters& Out)
{
	SetFog(View, Out.Shared.Fog);
	Out.Shared.FogISR = Out.Shared.Fog;
	Out.FogTranslatedWorldToClip = FMatrix44f::Identity;
	Out.FogEnabled = View.Family->EngineShowFlags.Fog && View.Family->Scene->HasAnyExponentialHeightFog() ? 1u : 0u;
	const FViewUniformShaderParameters& ViewParameters = *View.CachedViewUniformShaderParameters;
	FRDGTextureRef Grid = View.VolumetricFogResources.IntegratedLightScatteringTexture;
	if (Out.FogEnabled != 0u && Grid && ViewParameters.VolumetricFogInvGridSize.Z > 0.0f && ViewParameters.VolumetricFogMaxDistance > 0.0f)
	{
		Out.FogEnabled = 2u;
		Out.FogVolume = Grid;
		Out.FogTranslatedWorldToClip = FMatrix44f(View.ViewMatrices.GetTranslatedViewMatrix() * View.ViewMatrices.ComputeProjectionNoAAMatrix());
		Out.FogGridZParams = FVector4f(FVector3f(ViewParameters.VolumetricFogGridZParams), ViewParameters.VolumetricFogInvGridSize.Z);
		Out.FogUVScaleAndMax = FVector4f(
			ViewParameters.VolumetricFogScreenToResourceUV.X, ViewParameters.VolumetricFogScreenToResourceUV.Y,
			ViewParameters.VolumetricFogUVMax.X, ViewParameters.VolumetricFogUVMax.Y);
		Out.FogGridControls = FVector4f(ViewParameters.VolumetricFogMaxDistance, View.VolumetricFogStartDistance, ViewParameters.OneOverPreExposure, 0.0f);
	}
}

void SetMainLight(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScene& Scene, const float InvReference, FlilToonCoreViewParameters& Out)
{
	const FLightSceneProxy* Light = View.Family->EngineShowFlags.Lighting ? FindMainLight(View, Scene) : nullptr;
	if (!Light)
	{
		return;
	}
	Out.MainLightDirection = FVector4f(FVector3f(-Light->GetDirection()), 1.0f);
	Out.MainLightColor = ToVector(GetIlluminance(*Light) * InvReference, 1.0f);
	if (!View.Family->EngineShowFlags.DynamicShadows || !Light->CastsDynamicShadow())
	{
		return;
	}
	switch (QuerylilToonEngineDirectionalShadow(View, Light))
	{
	case ElilToonEngineDirectionalShadow::VirtualShadowMap:
		Out.ShadowSource = 2u;
		Out.VirtualShadowMapId = View.ForwardLightingResources.ForwardLightUniformParameters->DirectionalLightVSM;
		break;
	case ElilToonEngineDirectionalShadow::Cascades:
	{
		FlilToonEngineCascades Cascades;
		if (!GatherlilToonEngineCascades(View, Light, Cascades, false))
		{
			break;
		}
		Out.ShadowSource = 1u;
		Out.CascadeCount = Cascades.Count;
		Out.CascadeAtlas = Cascades.Atlas;
		Out.CascadeAtlasInvSize = FVector2f(1.0f / Cascades.AtlasExtent.X, 1.0f / Cascades.AtlasExtent.Y);
		Out.CascadeBias = CVarShadowBias.GetValueOnRenderThread();
		for (int32 Index = 0; Index < lilToon::Core::MaxCascades; ++Index)
		{
			const int32 Source = FMath::Min(Index, Cascades.Count - 1);
			Out.CascadeEnds[Index] = Index < Cascades.Count ? Cascades.SplitFar[Source] : MAX_flt;
			Out.CascadeMatrices[Index] = FMatrix44f(Cascades.TranslatedWorldToFace[Source]);
			Out.CascadeTiles[Index] = Cascades.Tiles[Source];
			Out.CascadeScales[Index] = FVector4f(Cascades.WorldTexelSize[Source], Cascades.DepthPerUnit[Source], 0.0f, 0.0f);
		}
		break;
	}
	default:
		break;
	}
}

void SetLocalLights(
	const FViewInfo& View, const FScene& Scene, TConstArrayView<FBoxSphereBounds> Receivers, const float InvReference,
	FlilToonCoreViewParameters& Out, lilToon::Core::FLocalLights& OutLights)
{
	const int32 Budget = FMath::Clamp(CVarMaxLocalLights.GetValueOnRenderThread(), 0, lilToon::Core::MaxLocalLights);
	if (Budget == 0 || !View.Family->EngineShowFlags.Lighting)
	{
		return;
	}
	struct FCandidate { const FLightSceneInfo* Info; float Score; };
	TArray<FCandidate, TInlineAllocator<32>> Candidates;
	for (const FLightSceneInfoCompact& Compact : Scene.Lights)
	{
		const FLightSceneInfo* Info = Compact.LightSceneInfo;
		const FLightSceneProxy* Light = Info ? Info->Proxy : nullptr;
		if (!Light || !View.VisibleLightInfos.IsValidIndex(Info->Id) || !View.VisibleLightInfos[Info->Id].bInViewFrustum || Light->GetLightType() == LightType_Directional || !IsLightShown(View, *Light))
		{
			continue;
		}
		const FSphere Bounds = Light->GetBoundingSphere();
		float Score = -1.0f;
		for (const FBoxSphereBounds& Receiver : Receivers)
		{
			const double Distance = FVector::Dist(Bounds.Center, Receiver.Origin);
			if (Distance < Bounds.W + Receiver.SphereRadius)
			{
				const double Nearest = FMath::Max(Distance - Receiver.SphereRadius, 1.0);
				Score = FMath::Max(Score, static_cast<float>(Light->GetColor().GetMax() / FMath::Square(Nearest)));
			}
		}
		if (Score >= 0.0f)
		{
			Candidates.Add({Info, Score});
		}
	}
	if (Candidates.Num() > Budget)
	{
		Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Score > B.Score; });
		Candidates.SetNum(Budget);
	}
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const FLightSceneProxy& Light = *Candidates[Index].Info->Proxy;
		FLightRenderParameters Parameters;
		Light.GetLightShaderParameters(Parameters);
		const FVector3f Position(Parameters.WorldPosition + View.ViewMatrices.GetPreViewTranslation());
		// Proxy colors of inverse-square lights are candela times 100^2.
		const float Scale = InvReference * (Light.IsInverseSquared() ? 1.0e-4f : 1.0f);
		Out.LocalPositionAndInvRadius[Index] = FVector4f(Position, Parameters.InvRadius);
		Out.LocalColorAndFalloff[Index] = ToVector(FLinearColor(Parameters.Color) * Scale, Light.IsInverseSquared() ? -1.0f : FMath::Max(Parameters.FalloffExponent, 0.01f));
		if (Light.GetLightType() == LightType_Spot)
		{
			Out.LocalDirectionAndConeScale[Index] = FVector4f(Parameters.Direction, Parameters.SpotAngles.Y);
			Out.LocalExtra[Index].X = Parameters.SpotAngles.X;
		}
		else
		{
			// A cone that holds every direction.
			Out.LocalDirectionAndConeScale[Index] = FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
			Out.LocalExtra[Index].X = -1.0f;
		}
		Out.LocalExtra[Index].Y = -1.0f;
		if (Light.CastsDynamicShadow() && View.Family->EngineShowFlags.DynamicShadows)
		{
			const FlilToonEngineLocalShadow Shadow = FindlilToonEngineLocalShadow(View, &Light);
			if (Shadow.Kind == FlilToonEngineLocalShadow::EKind::VirtualShadowMap)
			{
				Out.LocalExtra[Index].Y = static_cast<float>(Shadow.VirtualShadowMapId);
			}
		}
		OutLights.Bounds.Add(Light.GetBoundingSphere());
	}
}
}

namespace lilToon::Core
{
uint32 FLocalLights::GetMask(const FBoxSphereBounds& Receiver) const
{
	uint32 Mask = 0u;
	for (int32 Index = 0; Index < Bounds.Num(); ++Index)
	{
		if (FVector::DistSquared(Bounds[Index].Center, Receiver.Origin) < FMath::Square(Bounds[Index].W + Receiver.SphereRadius))
		{
			Mask |= 1u << Index;
		}
	}
	return Mask;
}

namespace
{
FlilToonCoreViewParameters* AllocateParameters(FRDGBuilder& GraphBuilder)
{
	const FRDGSystemTextures& SystemTextures = FRDGSystemTextures::Get(GraphBuilder);
	FlilToonCoreViewParameters* Parameters = GraphBuilder.AllocParameters<FlilToonCoreViewParameters>();
	FMemory::Memzero(*Parameters);
	Parameters->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->CascadeSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp, 0, 1, 0, SCF_Less>::GetRHI();
	Parameters->CascadeAtlas = SystemTextures.Black;
	Parameters->Volume0 = SystemTextures.VolumetricBlack;
	Parameters->Volume1 = SystemTextures.VolumetricBlack;
	Parameters->FogVolume = SystemTextures.VolumetricBlack;
	Parameters->LookLUT = SystemTextures.VolumetricBlack;
	Parameters->VirtualShadowMapId = INDEX_NONE;
	return Parameters;
}
}

TRDGUniformBufferRef<FlilToonCoreViewParameters> CreateEmptyViewUniformBuffer(FRDGBuilder& GraphBuilder)
{
	return GraphBuilder.CreateUniformBuffer(AllocateParameters(GraphBuilder));
}

TRDGUniformBufferRef<FlilToonCoreViewParameters> CreateViewUniformBuffer(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, TConstArrayView<FBoxSphereBounds> Receivers, FLocalLights& OutLocalLights)
{
	const FScene& Scene = *View.Family->Scene->GetRenderScene();
	FlilToonCoreViewParameters* Parameters = AllocateParameters(GraphBuilder);
	Parameters->InvReferenceIlluminance = 1.0f / FMath::Max(CVarReferenceIlluminance.GetValueOnRenderThread(), 1.0e-4f);
	Parameters->ResetHistory = View.bCameraCut || View.bPrevTransformsReset || !View.State ? 1u : 0u;
	SetMainLight(GraphBuilder, View, Scene, Parameters->InvReferenceIlluminance, *Parameters);
	SetLocalLights(View, Scene, Receivers, Parameters->InvReferenceIlluminance, *Parameters, OutLocalLights);
	SetEnvironment(GraphBuilder, View, *Parameters);
	SetFogVolume(GraphBuilder, View, *Parameters);
	// A lit skin tone: what a fake shadow usually falls on.
	Parameters->FakeShadowReference = FVector4f(0.85f, 0.68f, 0.58f, 0.0f);
	Parameters->LookLUT = GetLookLUT(GraphBuilder, View, Parameters->LookScaleBias);
	return GraphBuilder.CreateUniformBuffer(Parameters);
}
}
