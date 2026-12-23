#include "lilToonEngineShadow.h"
#include "LightSceneProxy.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"
#include "VirtualShadowMaps/VirtualShadowMapCacheManager.h"
#include "LightSceneInfo.h"
#include "ShadowRendering.h"

IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FlilToonVirtualShadowMapSlot, "lilToonVirtualShadowMapSlot", VirtualShadowMapUbSlot);

namespace
{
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

bool GatherlilToonEngineCascades(const FViewInfo& View, const FLightSceneProxy* MainLight, FlilToonEngineCascades& Out)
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
	return Out.Count > 0;
}

TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot> GetlilToonVirtualShadowMapBinding(const FViewInfo& View)
{
	const TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> Engine = FindVirtualShadowMapUniformBuffer(View);
	// The graph takes the slot from the buffer's own layout, which is the engine's.
	return Engine ? GetStaticBinding(reinterpret_cast<TRDGUniformBuffer<FlilToonVirtualShadowMapSlot>*>(Engine))
		: TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot>();
}

int32 FindlilToonLocalVirtualShadowMap(const FViewInfo& View, const FLightSceneProxy& Light)
{
	int32 ViewIndex = INDEX_NONE;
	const FSceneRenderer* Renderer = FindSceneRenderer(View, ViewIndex);
	const FLightSceneInfo* Info = Light.GetLightSceneInfo();
	if (!Renderer || !Info || !Renderer->VisibleLightInfos.IsValidIndex(Info->Id) || !Renderer->VirtualShadowMapArray.IsEnabled())
	{
		return INDEX_NONE;
	}
	for (const FProjectedShadowInfo* Shadow : Renderer->VisibleLightInfos[Info->Id].AllProjectedShadows)
	{
		if (Shadow && Shadow->bWholeSceneShadow && Shadow->HasVirtualShadowMap())
		{
			return Shadow->VirtualShadowMapPerLightCacheEntry->GetVirtualShadowMapId();
		}
	}
	return INDEX_NONE;
}
