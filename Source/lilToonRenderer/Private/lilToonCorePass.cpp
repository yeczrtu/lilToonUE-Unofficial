#include "lilToonCorePass.h"

#include "lilToonEngineShadow.h"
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
	const FDrawRange& Range, const EMeshPass Type, const bool bVelocity, PassParametersType* Pass)
{
	FSimpleMeshDrawCommandPass* MeshPass = GraphBuilder.AllocObject<FSimpleMeshDrawCommandPass>(View, nullptr);
	{
		FMeshProcessor Processor(&Scene, View.GetFeatureLevel(), &View, Type, bVelocity, MeshPass->GetDynamicPassMeshDrawListContext());
		for (const FDraw& Draw : Draws)
		{
			Processor.AddDraw(Draw, Range);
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

/** Adds the screen rectangle of the bounds, with room for the distance a fake shadow is moved. */
void AddScreenRect(const FViewInfo& View, const FBoxSphereBounds& Bounds, FIntRect& Rect)
{
	const FBox Box = Bounds.GetBox().ExpandBy(20.0);
	FVector2D Min(MAX_flt, MAX_flt), Max(-MAX_flt, -MAX_flt);
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector4 Clip = View.ViewMatrices.GetWorldToClip().TransformFVector4(FVector4(
			Corner & 1 ? Box.Max.X : Box.Min.X, Corner & 2 ? Box.Max.Y : Box.Min.Y, Corner & 4 ? Box.Max.Z : Box.Min.Z, 1.0));
		if (Clip.W <= 1.0)
		{
			Rect = View.ViewRect;
			return;
		}
		const FVector2D Point(Clip.X / Clip.W, Clip.Y / Clip.W);
		Min = FVector2D::Min(Min, Point);
		Max = FVector2D::Max(Max, Point);
	}
	const FVector2D Size(View.ViewRect.Size());
	FIntRect Added(
		FMath::FloorToInt32((FMath::Max(Min.X, -1.0) * 0.5 + 0.5) * Size.X), FMath::FloorToInt32((0.5 - FMath::Min(Max.Y, 1.0) * 0.5) * Size.Y),
		FMath::CeilToInt32((FMath::Min(Max.X, 1.0) * 0.5 + 0.5) * Size.X), FMath::CeilToInt32((0.5 - FMath::Max(Min.Y, -1.0) * 0.5) * Size.Y));
	Added += View.ViewRect.Min;
	Added.Clip(View.ViewRect);
	if (Added.IsEmpty()) return;
	if (Rect.IsEmpty()) Rect = Added; else Rect.Union(Added);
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

	const TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot> VirtualShadowMap = GetlilToonVirtualShadowMapBinding(View);
	if (!VirtualShadowMap)
	{
		return;
	}
	FLocalLights LocalLights;
	const FlilToonCoreViewParameters* ViewParameters = CreateViewParameters(GraphBuilder, View, Receivers, LocalLights);
	for (FDraw& Draw : Draws)
	{
		Draw.LocalLightMask = Draw.Proxy ? LocalLights.GetMask(Draw.Proxy->GetBounds()) : 0u;
	}

	const bool bVelocity = UsesVelocity(View, Parameters.VelocityTexture);
	const bool bVelocityWasProduced = !bVelocity || HasBeenProduced(Parameters.VelocityTexture);
	bool bFirst = true;
	const auto AddColorPass = [&](const FDrawRange& Range, const TRDGUniformBufferRef<FlilToonCoreViewParameters> ViewBuffer)
	{
		FlilToonCorePassParameters* Pass = GraphBuilder.AllocParameters<FlilToonCorePassParameters>();
		Pass->lilToonCore = ViewBuffer;
		Pass->VirtualShadowMap = VirtualShadowMap;
		Pass->View.View = View.ViewUniformBuffer;
		Pass->View.InstancedView = View.GetInstancedViewUniformBuffer();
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
			bUsesStencil && bFirst ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilWrite);
		AddMeshPass(GraphBuilder, RDG_EVENT_NAME("lilToon.Color"), View, Scene, Draws, Range, EMeshPass::Color, bVelocity, Pass);
		bFirst = false;
	};
	const auto HasDraws = [&Draws](const FDrawRange& Range)
	{
		return Draws.ContainsByPredicate([&Range](const FDraw& Draw) { return Range.HasDraws(Draw.State); });
	};

	// A fake shadow multiplies display colors, which no blend of scene colors can: it reads what it falls on. The
	// draws are split where one begins.
	TArray<uint32, TInlineAllocator<4>> FakeShadows;
	for (const FDraw& Draw : Draws)
	{
		if (Draw.State.bFakeShadow) FakeShadows.AddUnique(GetDrawKey(Draw.State, false));
	}
	FakeShadows.Sort();
	const TRDGUniformBufferRef<FlilToonCoreViewParameters> ViewBuffer = GraphBuilder.CreateUniformBuffer(ViewParameters);
	uint32 Next = 0u;
	for (const uint32 Key : FakeShadows)
	{
		const FDrawRange Before{Next, Key - 1u};
		if (HasDraws(Before)) AddColorPass(Before, ViewBuffer);
		FIntRect Rect;
		for (const FDraw& Draw : Draws)
		{
			if (Draw.State.bFakeShadow && Draw.Proxy && GetDrawKey(Draw.State, false) == Key) AddScreenRect(View, Draw.Proxy->GetBounds(), Rect);
		}
		if (!Rect.IsEmpty())
		{
			FlilToonCoreViewParameters* FakeShadowParameters = GraphBuilder.AllocParameters<FlilToonCoreViewParameters>();
			*FakeShadowParameters = *ViewParameters;
			FakeShadowParameters->FakeShadowOrigin = Rect.Min;
			FakeShadowParameters->FakeShadowScene = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(Rect.Size(), Parameters.ColorTexture->Desc.Format, FClearValueBinding::None, TexCreate_ShaderResource), TEXT("lilToon.FakeShadowScene"));
			AddCopyTexturePass(GraphBuilder, Parameters.ColorTexture, FakeShadowParameters->FakeShadowScene, Rect.Min, FIntPoint::ZeroValue, Rect.Size());
			AddColorPass({Key, Key}, GraphBuilder.CreateUniformBuffer(FakeShadowParameters));
		}
		Next = Key + 1u;
	}
	const FDrawRange Rest{Next, MAX_uint32};
	if (HasDraws(Rest)) AddColorPass(Rest, ViewBuffer);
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
	AddMeshPass(GraphBuilder, RDG_EVENT_NAME("lilToon.ShadowPages %d", Draws.Num()), View, *Scene, Draws, FDrawRange(), EMeshPass::ShadowPages, false, Pass);
}
}
