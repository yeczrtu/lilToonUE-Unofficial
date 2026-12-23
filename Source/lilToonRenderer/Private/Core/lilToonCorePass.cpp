#include "lilToonCorePass.h"

#include "../lilToonEngineShadow.h"
#include "HAL/IConsoleManager.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RendererInterface.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"
#include "SimpleMeshDrawCommandPass.h"
#include "lilToonCoreMeshProcessor.h"
#include "lilToonCoreView.h"

CSV_DEFINE_CATEGORY(lilToon, true);

DECLARE_GPU_STAT_NAMED(lilToonCore, TEXT("lilToon"));

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonCorePagesParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonCoreViewParameters, lilToonCore)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonCorePassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonCoreViewParameters, lilToonCore)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonVirtualShadowMapSlot, VirtualShadowMap)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

namespace lilToon::Core
{
namespace
{
TAutoConsoleVariable<int32> CVarEnable(
	TEXT("r.lilToon.Enable"), 1, TEXT("0 leaves lilToon materials black, as the engine draws them. For isolating a problem."), ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarShadowPages(
	TEXT("r.lilToon.ShadowPages"), 1,
	TEXT("With virtual shadow maps, lilToon surfaces that receive shadows get a Default Lit G-buffer after the base pass, so that the engine\n")
	TEXT("requests shadow map pages for them. The engine then lights those pixels too. 0 leaves their shadows coarse or missing."),
	ECVF_RenderThreadSafe);

/** The view's lilToon draws, in the order the engine lists their meshes. */
void GatherDraws(const FViewInfo& View, const FScene& Scene, TArray<FDraw>& OutDraws)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(lilToon_GatherDraws);
	CSV_SCOPED_TIMING_STAT(lilToon, GatherDraws);
	const ERHIFeatureLevel::Type FeatureLevel = View.GetFeatureLevel();
	uint32 ProxyOrder = 0u;
	const auto Add = [&](const FMeshBatch& Mesh, const FPrimitiveSceneProxy* Proxy, const int32 StaticMeshId)
	{
		FDraw Draw;
		if (GetMaterialState(Mesh.MaterialRenderProxy, FeatureLevel, Draw.State))
		{
			Draw.Mesh = &Mesh;
			Draw.Proxy = Proxy;
			Draw.StaticMeshId = StaticMeshId;
			// Sections of a mesh draw in their order: of two that coincide, the later one shows, as in Unity.
			ProxyOrder += OutDraws.IsEmpty() || OutDraws.Last().Proxy != Proxy ? 1u : 0u;
			Draw.Order = (ProxyOrder << 12) | (Mesh.SegmentIndex & 0xFFFu);
			OutDraws.Add(Draw);
		}
	};
	// lilToon's host is Unlit, which few of a scene's meshes are: the relevance bits skip the rest.
	constexpr uint32 Unlit = 1u << MSM_Unlit;
	for (FSceneSetBitIterator It(View.PrimitiveVisibilityMap); It; ++It)
	{
		const int32 Index = It.GetIndex();
		const FPrimitiveViewRelevance& Relevance = View.PrimitiveViewRelevanceMap[Index];
		if ((Relevance.ShadingModelMask & Unlit) == 0u || !Relevance.bStaticRelevance || !Relevance.bDrawRelevance)
		{
			continue;
		}
		const FPrimitiveSceneInfo* Info = Scene.Primitives[Index];
		for (const FStaticMeshBatch& Mesh : Info->StaticMeshes)
		{
			// Set for the batches of the level of detail the engine chose.
			if (View.StaticMeshVisibilityMap[Mesh.Id])
			{
				Add(Mesh, Info->Proxy, Mesh.Id);
			}
		}
	}
	for (const FMeshBatchAndRelevance& Dynamic : View.DynamicMeshElements)
	{
		if (Dynamic.Mesh && Dynamic.GetRenderInMainPass())
		{
			Add(*Dynamic.Mesh, Dynamic.PrimitiveSceneProxy, INDEX_NONE);
		}
	}
}

template <typename PassParametersType>
void AddMeshPass(
	FRDGBuilder& GraphBuilder, FRDGEventName&& Name, const FViewInfo& View, const FScene& Scene, const TArray<FDraw>& Draws,
	const EMeshPass Type, const bool bVelocity, PassParametersType* Pass)
{
	FSimpleMeshDrawCommandPass* MeshPass = GraphBuilder.AllocObject<FSimpleMeshDrawCommandPass>(View, nullptr);
	{
		FMeshProcessor Processor(&Scene, View.GetFeatureLevel(), &View, Type, bVelocity, MeshPass->GetDynamicPassMeshDrawListContext());
		for (const FDraw& Draw : Draws)
		{
			Processor.AddDraw(Draw);
		}
	}
	MeshPass->BuildRenderingCommands(GraphBuilder, View, Scene, Pass->InstanceCullingDrawParams);
	// Without an instance culling manager the build leaves these empty, and mesh shaders read the GPU scene through them.
	if (!Pass->InstanceCullingDrawParams.Scene)
	{
		Pass->InstanceCullingDrawParams.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
	}
	if (!Pass->InstanceCullingDrawParams.InstanceCulling)
	{
		Pass->InstanceCullingDrawParams.InstanceCulling = FInstanceCullingContext::CreateDummyInstanceCullingUniformBuffer(GraphBuilder);
	}
	GraphBuilder.AddPass(MoveTemp(Name), Pass, ERDGPassFlags::Raster,
		[MeshPass, Pass, ViewRect = View.ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(
				static_cast<float>(ViewRect.Min.X), static_cast<float>(ViewRect.Min.Y), 0.0f,
				static_cast<float>(ViewRect.Max.X), static_cast<float>(ViewRect.Max.Y), 1.0f);
			MeshPass->SubmitDraw(RHICmdList, Pass->InstanceCullingDrawParams);
		});
}

bool UsesVelocity(const FViewInfo& View, const FRDGTextureRef Velocity)
{
	if (!Velocity || Velocity->Desc.NumSamples != 1 || !EnumHasAnyFlags(Velocity->Desc.Flags, TexCreate_RenderTargetable))
	{
		return false;
	}
	return IsTemporalAccumulationBasedMethod(View.AntiAliasingMethod) || View.Family->EngineShowFlags.MotionBlur;
}
}

void RenderPostOpaque(FPostOpaqueRenderParameters& Parameters)
{
	const FViewInfo* ViewPtr = Parameters.View;
	if (CVarEnable.GetValueOnRenderThread() == 0 || !ViewPtr || !Parameters.GraphBuilder || !Parameters.ColorTexture || !Parameters.DepthTexture ||
		!ViewPtr->Family || !ViewPtr->Family->Scene || !ViewPtr->Family->Scene->GetRenderScene() ||
		ViewPtr->GetFeatureLevel() < ERHIFeatureLevel::SM6 || Parameters.ColorTexture->Desc.NumSamples != 1)
	{
		return;
	}
	const FViewInfo& View = *ViewPtr;
	const FScene& Scene = *View.Family->Scene->GetRenderScene();
	FRDGBuilder& GraphBuilder = *Parameters.GraphBuilder;

	TArray<FDraw> Draws;
	GatherDraws(View, Scene, Draws);
	if (Draws.IsEmpty())
	{
		return;
	}
	CSV_SCOPED_TIMING_STAT(lilToon, SetupPass);
	RDG_EVENT_SCOPE_STAT(GraphBuilder, lilToonCore, "lilToon");

	bool bUsesStencil = false;
	TArray<FBoxSphereBounds, TInlineAllocator<16>> Receivers;
	const FPrimitiveSceneProxy* Last = nullptr;
	for (const FDraw& Draw : Draws)
	{
		bUsesStencil |= Draw.State.Surface.UsesStencil() || (Draw.State.Outline.bEnabled && Draw.State.Outline.UsesStencil());
		if (Draw.Proxy && Draw.Proxy != Last)
		{
			Last = Draw.Proxy;
			Receivers.Add(Draw.Proxy->GetBounds());
		}
	}

	FlilToonCorePassParameters* Pass = GraphBuilder.AllocParameters<FlilToonCorePassParameters>();
	FLocalLights LocalLights;
	Pass->lilToonCore = CreateViewUniformBuffer(GraphBuilder, View, Receivers, LocalLights);
	Pass->VirtualShadowMap = GetlilToonVirtualShadowMapBinding(View);
	Pass->View.View = View.ViewUniformBuffer;
	Pass->View.InstancedView = View.GetInstancedViewUniformBuffer();
	if (!Pass->VirtualShadowMap)
	{
		return;
	}
	for (FDraw& Draw : Draws)
	{
		Draw.LocalLightMask = Draw.Proxy ? LocalLights.GetMask(Draw.Proxy->GetBounds()) : 0u;
	}

	const bool bVelocity = UsesVelocity(View, Parameters.VelocityTexture);
	Pass->RenderTargets[0] = FRenderTargetBinding(Parameters.ColorTexture, ERenderTargetLoadAction::ELoad);
	if (bVelocity)
	{
		// The engine leaves the buffer untouched while nothing of its own moves.
		Pass->RenderTargets[1] = FRenderTargetBinding(Parameters.VelocityTexture,
			HasBeenProduced(Parameters.VelocityTexture) ? ERenderTargetLoadAction::ELoad : ERenderTargetLoadAction::EClear);
	}
	// lilToon owns all stencil bits while it draws; after opaque lighting nothing needs what the engine left there.
	Pass->RenderTargets.DepthStencil = FDepthStencilBinding(
		Parameters.DepthTexture, ERenderTargetLoadAction::ELoad,
		bUsesStencil ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilWrite);

	const bool bVelocityWasProduced = !bVelocity || HasBeenProduced(Parameters.VelocityTexture);
	AddMeshPass(GraphBuilder, RDG_EVENT_NAME("lilToon.Color %d", Draws.Num()), View, Scene, Draws, EMeshPass::Color, bVelocity, Pass);
	if (bUsesStencil)
	{
		// Translucency starts from zero for its responsive anti-aliasing and distortion bits.
		AddClearStencilPass(GraphBuilder, Parameters.DepthTexture);
	}
	if (!bVelocityWasProduced)
	{
		// The scene textures were bound with a black stand-in while nothing had written velocity.
		FSceneTextures& SceneTextures = const_cast<FSceneTextures&>(View.GetSceneTextures());
		SceneTextures.UniformBuffer = CreateSceneTextureUniformBuffer(GraphBuilder, &SceneTextures, View.GetFeatureLevel(), SceneTextures.SetupMode);
		Parameters.SceneTexturesUniformParams = SceneTextures.UniformBuffer;
	}
}
FViewExtension::FViewExtension(const FAutoRegister& AutoRegister) : FSceneViewExtensionBase(AutoRegister) {}

void FViewExtension::PostRenderBasePassDeferred_RenderThread(
	FRDGBuilder& GraphBuilder, FSceneView& InView, const FRenderTargetBindingSlots&, TRDGUniformBufferRef<FSceneTextureUniformParameters>)
{
	if (CVarEnable.GetValueOnRenderThread() == 0 || CVarShadowPages.GetValueOnRenderThread() == 0 || !InView.bIsViewInfo || !InView.Family || !InView.Family->Scene ||
		!InView.Family->EngineShowFlags.DynamicShadows || !InView.Family->EngineShowFlags.Lighting || InView.GetFeatureLevel() < ERHIFeatureLevel::SM6)
	{
		return;
	}
	const FViewInfo& View = static_cast<const FViewInfo&>(InView);
	const FScene* Scene = View.Family->Scene->GetRenderScene();
	const FSceneTextures* Textures = View.GetSceneTexturesChecked();
	const FForwardLightingViewResources& Forward = View.ForwardLightingResources;
	// Only a virtual shadow map takes page requests. The adaptive Substrate G-buffer has another layout.
	if (!Scene || !Textures || !Textures->GBufferA || !Textures->GBufferB || Textures->Depth.Target->Desc.NumSamples != 1 ||
		!Forward.ForwardLightUniformParameters || Forward.ForwardLightUniformParameters->DirectionalLightVSM == INDEX_NONE ||
		(Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(View.GetShaderPlatform())))
	{
		return;
	}
	TArray<FDraw> Draws;
	GatherDraws(View, *Scene, Draws);
	Draws.RemoveAll([](const FDraw& Draw) { return !Draw.State.bReceivesShadow || Draw.State.Class != ElilToonCoreClass::Engine; });
	if (Draws.IsEmpty())
	{
		return;
	}
	RDG_EVENT_SCOPE_STAT(GraphBuilder, lilToonCore, "lilToon");
	FlilToonCorePagesParameters* Pass = GraphBuilder.AllocParameters<FlilToonCorePagesParameters>();
	Pass->View.View = View.ViewUniformBuffer;
	Pass->View.InstancedView = View.GetInstancedViewUniformBuffer();
	Pass->lilToonCore = CreateEmptyViewUniformBuffer(GraphBuilder);
	Pass->RenderTargets[0] = FRenderTargetBinding(Textures->GBufferA, ERenderTargetLoadAction::ELoad);
	Pass->RenderTargets[1] = FRenderTargetBinding(Textures->GBufferB, ERenderTargetLoadAction::ELoad);
	Pass->RenderTargets.DepthStencil = FDepthStencilBinding(
		Textures->Depth.Target, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthRead_StencilNop);
	AddMeshPass(GraphBuilder, RDG_EVENT_NAME("lilToon.ShadowPages %d", Draws.Num()), View, *Scene, Draws, EMeshPass::ShadowPages, false, Pass);
}
}
