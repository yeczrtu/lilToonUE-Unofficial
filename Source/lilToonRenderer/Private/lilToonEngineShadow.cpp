#include "lilToonEngineShadow.h"
#include "lilToonMeshShaderBindings.h"
#include "lilToonPlatformSupport.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRenderResources.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonShadowMap.h"
#include "Engine/EngineTypes.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "LightSceneProxy.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "ShaderParameterUtils.h"
#include "SystemTextures.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"
#include "VirtualShadowMaps/VirtualShadowMapCacheManager.h"
#include "LightSceneInfo.h"
#include "ShadowRendering.h"

using namespace lilToon::Renderer::Private;

IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FlilToonVirtualShadowMapSlot, "lilToonVirtualShadowMapSlot", VirtualShadowMapUbSlot);

namespace
{
TAutoConsoleVariable<int32> CVarShadowMapDirectionalSource(TEXT("r.lilToon.ShadowMap.DirectionalSource"), -1,
	TEXT("-1: project setting, 0: lilToon's own cascades, 1: the engine's shadow map."), ECVF_RenderThreadSafe);

ElilToonShadowMapDirectionalSource GetRequestedDirectionalSource()
{
	const int32 Override = CVarShadowMapDirectionalSource.GetValueOnRenderThread();
	return Override < 0 ? GetlilToonRendererSettingsSnapshot_RenderThread().ShadowMap.DirectionalSource :
		ElilToonShadowMapDirectionalSource(FMath::Min(Override, int32(ElilToonShadowMapDirectionalSource::Engine)));
}

// Default 2: with four such lights, tracing them all measured within run-to-run noise of lilToon's own faces,
// which also need a shadow pass and an atlas.
constexpr int32 GlilToonDefaultLocalRayTracingMode = 2;
TAutoConsoleVariable<int32> CVarShadowMapLocalRayTracing(TEXT("r.lilToon.ShadowMap.LocalRayTracing"), -1,
	TEXT("Shadow map backend: local lights MegaLights ray traces have no engine shadow map. -1: default, 0: lilToon faces only, ")
	TEXT("1: trace the ray tracing scene for the lights the face budget leaves out, 2: trace it for all of them."),
	ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarShadowMapLocalSource(TEXT("r.lilToon.ShadowMap.LocalSource"), -1,
	TEXT("-1: project setting, 0: lilToon's own faces, 1: the engine's virtual shadow maps."), ECVF_RenderThreadSafe);

/** The renderer drawing this view and the view's index in it; null for a view it does not own. */
FSceneRenderer* FindSceneRenderer(const FViewInfo& View, int32& OutViewIndex)
{
	if (!View.Family || !View.bIsViewInfo) return nullptr;
	// FSceneRenderer is the only scene renderer class in 5.8; check the view is one of its own before trusting the cast.
	FSceneRenderer* Renderer = static_cast<FSceneRenderer*>(static_cast<FSceneRendererBase*>(View.Family->GetSceneRenderer()));
	if (!Renderer || Renderer->Views.IsEmpty()) return nullptr;
	const FViewInfo* First = Renderer->Views.GetData();
	if (&View < First || &View >= First + Renderer->Views.Num()) return nullptr;
	OutViewIndex = int32(&View - First);
	return Renderer;
}

TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> FindVirtualShadowMapUniformBuffer(const FViewInfo& View)
{
	int32 ViewIndex = INDEX_NONE;
	FSceneRenderer* Renderer = FindSceneRenderer(View, ViewIndex);
	return Renderer ? Renderer->VirtualShadowMapArray.GetUniformBuffer(ViewIndex) : nullptr;
}
}

ElilToonEngineDirectionalShadow QuerylilToonEngineDirectionalShadow(const FViewInfo& View, const FLightSceneProxy* MainLight)
{
	// The renderer keeps this data for one directional light per view. Another light's shadow
	// would not match lilToon's main light, so the light has to be the same one.
	const FForwardLightingViewResources& Forward = View.ForwardLightingResources;
	if (!MainLight || Forward.SelectedForwardDirectionalLightProxy != MainLight) return ElilToonEngineDirectionalShadow::None;
	// With a clipmap present the cascades, if any, hold only part of the casters.
	if (Forward.ForwardLightUniformParameters && Forward.ForwardLightUniformParameters->DirectionalLightVSM != INDEX_NONE)
		return ElilToonEngineDirectionalShadow::VirtualShadowMap;
	const FForwardDirectionalLightShadowMapParameters* Shadow = Forward.ForwardDirLightShadowParameters;
	return Shadow && Shadow->NumDirectionalLightCascades > 0 && Shadow->DirectionalLightShadowmapAtlas ?
		ElilToonEngineDirectionalShadow::Cascades : ElilToonEngineDirectionalShadow::None;
}

ElilToonEngineDirectionalShadow SelectlilToonEngineDirectionalShadow(const FViewInfo& View, const FLightSceneProxy* MainLight)
{
	if (GetRequestedDirectionalSource() == ElilToonShadowMapDirectionalSource::Own) return ElilToonEngineDirectionalShadow::None;
	const ElilToonEngineDirectionalShadow Available = QuerylilToonEngineDirectionalShadow(View, MainLight);
	// The clipmap is looked up in the material shaders, which compile the lookup in only where the
	// platform has virtual shadow maps.
	if (Available == ElilToonEngineDirectionalShadow::VirtualShadowMap &&
		(!UseslilToonEngineVirtualShadowMaps(View.GetShaderPlatform()) || !FindVirtualShadowMapUniformBuffer(View)))
		return ElilToonEngineDirectionalShadow::None;
	return Available;
}

bool GatherlilToonEngineCascades(const FViewInfo& View, const FLightSceneProxy* MainLight, FlilToonEngineCascades& Out, const bool bRequireFullDistance)
{
	Out = FlilToonEngineCascades();
	if (QuerylilToonEngineDirectionalShadow(View, MainLight) != ElilToonEngineDirectionalShadow::Cascades) return false;
	const FForwardDirectionalLightShadowMapParameters& Shadow = *View.ForwardLightingResources.ForwardDirLightShadowParameters;
	Out.Atlas = Shadow.DirectionalLightShadowmapAtlas;
	Out.AtlasExtent = Out.Atlas->Desc.Extent;
	if (Out.AtlasExtent.X <= 0 || Out.AtlasExtent.Y <= 0) return false;
	const int32 Available = FMath::Min<int32>(Shadow.NumDirectionalLightCascades, FlilToonEngineCascades::MaxCascades);
	float Previous = 0;
	for (int32 I = 0; I < Available; ++I)
	{
		// The renderer's matrix yields atlas UV in XY and a depth that shrinks away from the light,
		// and it marks the cascade's rectangle in UV. A face wants XY across that rectangle as
		// clip space and Z as the stored depth, which grows away from the light.
		const FVector4f Rect = Shadow.DirectionalLightShadowmapMinMax[I];
		const FVector2D Size(Rect.Z - Rect.X, Rect.W - Rect.Y);
		const float End = Shadow.CascadeEndDepths[I];
		if (!(Size.X > 0 && Size.Y > 0) || !FMath::IsFinite(End) || !(End > Previous) || End >= MAX_flt) break;
		const FMatrix AtlasToFace(
			FPlane(2.0 / Size.X, 0, 0, 0),
			FPlane(0, -2.0 / Size.Y, 0, 0),
			FPlane(0, 0, -1, 0),
			FPlane(-2.0 * Rect.X / Size.X - 1.0, 2.0 * Rect.Y / Size.Y + 1.0, 1, 1));
		const FMatrix ToAtlas(Shadow.DirectionalLightTranslatedWorldToShadowMatrix[I]);
		const double UPerUnit = FVector(ToAtlas.M[0][0], ToAtlas.M[1][0], ToAtlas.M[2][0]).Size();
		const double DepthPerUnit = FVector(ToAtlas.M[0][2], ToAtlas.M[1][2], ToAtlas.M[2][2]).Size();
		if (!(UPerUnit > 0) || !(DepthPerUnit > 0)) break;
		Out.TranslatedWorldToFace[I] = ToAtlas * AtlasToFace;
		Out.Tiles[I] = FVector4f(Size.X, Size.Y, Rect.X, Rect.Y);
		Out.SplitFar[I] = End;
		Out.DepthPerUnit[I] = float(DepthPerUnit);
		Out.WorldTexelSize[I] = float(1.0 / (UPerUnit * Out.AtlasExtent.X));
		Previous = End;
		Out.Count = I + 1;
	}
	if (Out.Count == 0) return false;
	if (!bRequireFullDistance) return true;
	// Only the first cascades are listed. A light with more of them shadows farther than the
	// last listed one reaches; its distance fade (0 up to where the shadow starts to fade,
	// 1 where it ends) tells how far. Such a light keeps lilToon's own cascades.
	const FVector2f Fade = View.ForwardLightingResources.ForwardLightUniformParameters->DirectionalLightDistanceFadeMAD;
	if (Fade.X > 0)
	{
		const float ShadowEnd = (1.0f - Fade.Y) / Fade.X;
		if (Out.SplitFar[Out.Count - 1] < ShadowEnd * 0.99f) return false;
	}
	return true;
}

TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot> GetlilToonVirtualShadowMapBinding(const FViewInfo& View)
{
	const TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> Engine = FindVirtualShadowMapUniformBuffer(View);
	// The graph takes the slot from the buffer's own layout, which is the engine's.
	return Engine ? GetStaticBinding(reinterpret_cast<TRDGUniformBuffer<FlilToonVirtualShadowMapSlot>*>(Engine))
		: TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot>();
}

bool IslilToonEngineLocalShadowRequested()
{
	const int32 Override = CVarShadowMapLocalSource.GetValueOnRenderThread();
	return Override < 0 ? GetlilToonRendererSettingsSnapshot_RenderThread().ShadowMap.LocalSource == ElilToonShadowMapLocalSource::Engine :
		Override > 0;
}

bool WilllilToonReadEngineVirtualShadowMaps(const FViewInfo& View)
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	if (!Settings.bReceiveSceneShadows || Settings.SceneShadowStrength <= 0.0f ||
		Settings.SceneShadowMode != ElilToonSceneShadowMode::ShadowMap ||
		!View.Family || !View.Family->EngineShowFlags.DynamicShadows ||
		!UseslilToonEngineVirtualShadowMaps(View.GetShaderPlatform()))
	{
		return false;
	}
	int32 ViewIndex = INDEX_NONE;
	const FSceneRenderer* Renderer = FindSceneRenderer(View, ViewIndex);
	if (!Renderer || !Renderer->VirtualShadowMapArray.IsEnabled())
	{
		return false;
	}
	const FForwardLightingViewResources& Forward = View.ForwardLightingResources;
	if (GetRequestedDirectionalSource() != ElilToonShadowMapDirectionalSource::Own &&
		Forward.ForwardLightUniformParameters && Forward.ForwardLightUniformParameters->DirectionalLightVSM != INDEX_NONE)
	{
		return true;
	}
	if (!IslilToonEngineLocalShadowRequested())
	{
		return false;
	}
	for (const FVisibleLightInfo& Visible : Renderer->VisibleLightInfos)
	{
		for (const FProjectedShadowInfo* Shadow : Visible.AllProjectedShadows)
		{
			if (!Shadow || !Shadow->bWholeSceneShadow || !Shadow->HasVirtualShadowMap())
			{
				continue;
			}
			const FLightSceneInfo& Light = Shadow->GetLightSceneInfo();
			if (Light.Proxy->GetLightType() != LightType_Directional &&
				View.VisibleLightInfos.IsValidIndex(Light.Id) && View.VisibleLightInfos[Light.Id].bInViewFrustum)
			{
				return true;
			}
		}
	}
	return false;
}

int32 GetlilToonLocalRayTracingMode()
{
	const int32 Override = CVarShadowMapLocalRayTracing.GetValueOnRenderThread();
	return Override < 0 ? GlilToonDefaultLocalRayTracingMode : FMath::Min(Override, 2);
}

bool ShouldTracelilToonLocalShadows(const FViewInfo& View)
{
#if RHI_RAYTRACING
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	return Settings.bReceiveSceneShadows &&
		Settings.SceneShadowMode == ElilToonSceneShadowMode::ShadowMap &&
		Settings.SceneShadowStrength > 0.0f &&
		IslilToonEngineLocalShadowRequested() &&
		GetlilToonLocalRayTracingMode() > 0 &&
		lilToon::Platform::AllowsRayTracing(View.GetShaderPlatform()) &&
		Is_lilToon_InlineRayTracingSceneShadowPermutationSupported(View.GetShaderPlatform()) &&
		GRHISupportsInlineRayTracing &&
		View.HasRayTracingScene();
#else
	return false;
#endif
}

bool IslilToonLightRayTracedByMegaLights(const FViewInfo& View, const FLightSceneProxy& Light)
{
	// The engine's own test (MegaLights::GetMegaLightsMode) is not exported. These are the public
	// inputs it reads. A wrong answer is harmless: the engine's shadow maps are looked for first, and a
	// light that is not traced keeps lilToon's own faces.
	if (!View.Family || !View.FinalPostProcessSettings.bMegaLights || !Light.AllowMegaLights() ||
		Light.GetLightType() == LightType_Directional)
	{
		return false;
	}
	const FEngineShowFlags& ShowFlags = View.Family->EngineShowFlags;
	if (!ShowFlags.MegaLights || !ShowFlags.Lighting || !ShowFlags.DirectLighting)
	{
		return false;
	}
	static const auto* Allowed = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.MegaLights.Allowed"));
	if (Allowed && Allowed->GetValueOnRenderThread() == 0)
	{
		return false;
	}
	// With hardware ray tracing off, MegaLights either does not run or shadows from distance fields
	// (r.MegaLights.SoftwareRayTracing.Allow). Neither is the ray tracing scene, whoever else built one.
	static const auto* HardwareRayTracing = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.MegaLights.HardwareRayTracing"));
	if (HardwareRayTracing && HardwareRayTracing->GetValueOnRenderThread() == 0)
	{
		return false;
	}
	EMegaLightsShadowMethod::Type Method = Light.GetMegaLightsShadowMethod();
	if (Method == EMegaLightsShadowMethod::Default)
	{
		// A console variable reference, not a TAutoConsoleVariable: read it through the variable itself.
		static IConsoleVariable* const DefaultMethod = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.DefaultShadowMethod"));
		Method = DefaultMethod && DefaultMethod->GetInt() == 1
			? EMegaLightsShadowMethod::VirtualShadowMap : EMegaLightsShadowMethod::RayTracing;
	}
	return Method == EMegaLightsShadowMethod::RayTracing;
}

FlilToonEngineLocalShadow FindlilToonEngineLocalShadow(const FViewInfo& View, const FLightSceneProxy* Light)
{
	FlilToonEngineLocalShadow Result;
	int32 ViewIndex = INDEX_NONE;
	const FSceneRenderer* Renderer = Light ? FindSceneRenderer(View, ViewIndex) : nullptr;
	const FLightSceneInfo* Info = Light ? Light->GetLightSceneInfo() : nullptr;
	if (!Renderer || !Info || !Renderer->VisibleLightInfos.IsValidIndex(Info->Id)) return Result;
	const FVisibleLightInfo& Visible = Renderer->VisibleLightInfos[Info->Id];
	// A local light gets one whole-scene shadow: a virtual shadow map (six consecutive maps
	// for a point or rect light, which the lookup picks from) when they are on.
	if (Renderer->VirtualShadowMapArray.IsEnabled())
	{
		for (const FProjectedShadowInfo* Shadow : Visible.AllProjectedShadows)
		{
			if (!Shadow || !Shadow->bWholeSceneShadow || !Shadow->HasVirtualShadowMap()) continue;
			const int32 Id = Shadow->VirtualShadowMapPerLightCacheEntry->GetVirtualShadowMapId();
			if (Id == INDEX_NONE) continue;
			Result.Kind = FlilToonEngineLocalShadow::EKind::VirtualShadowMap;
			Result.VirtualShadowMapId = Id;
			return Result;
		}
		return Result;
	}
	// Otherwise a depth map the renderer projects for this view: a spot light's region of an
	// atlas, or a point or rect light's cube map. Distance field and ray traced shadows have none.
	if (!View.VisibleLightInfos.IsValidIndex(Info->Id)) return Result;
	const FSceneBitArray& ViewVisible = View.VisibleLightInfos[Info->Id].ProjectedShadowVisibilityMap;
	for (const FProjectedShadowInfo* Shadow : Visible.ShadowsToProject)
	{
		if (!Shadow || !Shadow->bAllocated || !Shadow->bWholeSceneShadow || Shadow->bRayTracedDistanceField ||
			Shadow->HasVirtualShadowMap() || !Shadow->RenderTargets.DepthTarget ||
			!ViewVisible.IsValidIndex(Shadow->ShadowId) || !ViewVisible[Shadow->ShadowId]) continue;
		Result.Kind = Shadow->bOnePassPointLightShadow ? FlilToonEngineLocalShadow::EKind::Cube : FlilToonEngineLocalShadow::EKind::Spot;
		Result.Shadow = Shadow;
		return Result;
	}
	return Result;
}
