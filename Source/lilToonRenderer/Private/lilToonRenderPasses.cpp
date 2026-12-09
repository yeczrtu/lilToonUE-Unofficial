#include "lilToonRenderPasses.h"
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
#include "lilToonAmbientOcclusion.h"
#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonRenderResources.h"
#include "lilToonRayTracedShadowPass.h"
#include "lilToonRendererSettingsSnapshot.h"

#include "lilToonRenderPassBindings.h"
#include "lilToonGemCoverageResolve.h"
#include "lilToonReferenceShadow.h"

using namespace lilToon::Renderer::Private;

namespace
{

template <typename MeshProcessorType>
void AddlilToonResolvedPassBucket(
	MeshProcessorType& MeshProcessor,
	const FlilToonViewRenderContext& Context,
	const ElilToonViewPassBucket Bucket,
	const TOptional<int32> RenderQueueFilter = {})
{
	constexpr uint64 DefaultBatchElementMask = ~0ull;
	const uint16 BucketBit = GetlilToonViewPassBucketBit(Bucket);
	for (const FlilToonResolvedViewMesh& ResolvedMesh : Context.ResolvedMeshes)
	{
		// GrabPass consumers emit PRE after the first shared background capture.
		if (Bucket == ElilToonViewPassBucket::TransparentPre &&
			(ResolvedMesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::Gem ||
			 ResolvedMesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::Refraction ||
			 ResolvedMesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::RefractionBlur)) continue;
		if ((ResolvedMesh.BucketMask & BucketBit) != 0u &&
			(!RenderQueueFilter.IsSet() ||
				ResolvedMesh.RenderQueue == RenderQueueFilter.GetValue()))
		{
			MeshProcessor.AddResolvedMeshBatch(
				ResolvedMesh.Mesh,
				DefaultBatchElementMask);
		}
	}
}

void AddlilToonBaseDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const TOptional<int32> RenderQueueFilter = {})
{
	if (!Context.HasBucket(ElilToonViewPassBucket::Opaque) || !ViewResources.lilColor)
	{
		return;
	}
	const bool bWriteOpaqueDepthInBase =
		(Context.bFuseOpaqueDepthIntoBase || Context.bQueueOrderedOpaqueDepthIntoBase) &&
		ViewResources.lilDepth != nullptr;

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, true);
	BindlilToonBasePassColorTargets(*PassParameters, ViewResources);
	if (ViewResources.lilDepth)
	{
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			bWriteOpaqueDepthInBase
				? FExclusiveDepthStencil::DepthWrite_StencilWrite
				: FExclusiveDepthStencil::DepthRead_StencilWrite);
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	ViewLightParameters.ReferenceShadowControls = ViewResources.ReferenceShadowControls;
	ViewLightParameters.ReferenceShadowMatrix = ViewResources.ReferenceShadowMatrix;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters);

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilOpaquePass.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, bWriteOpaqueDepthInBase, RenderQueueFilter](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonBaseMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				false,
				false,
				false,
				bWriteOpaqueDepthInBase,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				ElilToonViewPassBucket::Opaque,
				RenderQueueFilter);
		});
}

void AddlilToonOverlayDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const TOptional<int32> RenderQueueFilter = {})
{
	if (!Context.HasBucket(ElilToonViewPassBucket::Overlay) || !ViewResources.lilColor)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, true);
	BindlilToonBasePassColorTargets(*PassParameters, ViewResources);
	if (ViewResources.lilDepth)
	{
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			lilToon::Renderer::Internal::GetlilToonMaterialControlledPassDepthAccess());
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	ViewLightParameters.ReferenceShadowControls = ViewResources.ReferenceShadowControls;
	ViewLightParameters.ReferenceShadowMatrix = ViewResources.ReferenceShadowMatrix;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters, false);

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilOverlayPass.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, RenderQueueFilter](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonBaseMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				false,
				false,
				true,
				false,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				ElilToonViewPassBucket::Overlay,
				RenderQueueFilter);
		});
}

void AddlilToonTransparentPreDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const TOptional<int32> RenderQueueFilter = {},
	const FlilToonResolvedMeshBatch* SingleMesh = nullptr)
{
	if (!Context.HasBucket(ElilToonViewPassBucket::TransparentPre) || !ViewResources.lilColor)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend);
	BindlilToonBasePassColorTargets(*PassParameters, ViewResources);
	if (ViewResources.lilDepth)
	{
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilWrite);
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	ViewLightParameters.ReferenceShadowControls = ViewResources.ReferenceShadowControls;
	ViewLightParameters.ReferenceShadowMatrix = ViewResources.ReferenceShadowMatrix;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters, false);

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilTransparentPrePass.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, RenderQueueFilter, SingleMesh](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonBaseMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				false,
				true,
				false,
				false,
				DynamicMeshPassContext);

			if (SingleMesh)
			{
				PassMeshProcessor.AddResolvedMeshBatch(*SingleMesh, ~0ull);
			}
			else
			{
			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				ElilToonViewPassBucket::TransparentPre,
				RenderQueueFilter);
			}
		});
}

// Matches the PipelineControls selection in lilToonMeshPassShaders.cpp.
ElilToonRenderPipeline ResolvelilToonDrawPipeline(
	const FlilToonResolvedMeshBatch& Mesh,
	const FlilToonViewRenderContext& Context)
{
	const int32 MaterialPipeline = static_cast<int32>(Mesh.RenderParameters->RenderPipeline);
	return MaterialPipeline >= 1 && MaterialPipeline <= 3
		? static_cast<ElilToonRenderPipeline>(MaterialPipeline - 1) : Context.LightParameters.RenderPipeline;
}

// Only HDRP RefractionBlur samples coarse mips (its color pyramid). URP's opaque
// texture has no mips, and Gem/Refraction/BRP read mip zero. The named capture is
// shared by every queue group, so the whole view decides rather than one filter.
bool NeedslilToonGrabMipChain(const FlilToonViewRenderContext& Context)
{
	return Context.ResolvedMeshes.ContainsByPredicate([&Context](const FlilToonResolvedViewMesh& Mesh)
	{
		return (Mesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Transparent)) != 0u &&
			Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::RefractionBlur &&
			ResolvelilToonDrawPipeline(Mesh.Mesh, Context) == ElilToonRenderPipeline::HDRP;
	});
}

void AddlilToonTransparentDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const TOptional<int32> RenderQueueFilter = {},
	const FlilToonResolvedMeshBatch* SingleMesh = nullptr,
	const bool bBlurFirst = false, FRDGTextureRef AnonymousGrab = nullptr)
{
	if (!Context.HasBucket(ElilToonViewPassBucket::Transparent) || !ViewResources.lilColor)
	{
		return;
	}

	if (!SingleMesh)
	{
		struct FOrderedDraw { int32 Queue; uint64 Key; const FlilToonResolvedMeshBatch* Mesh; };
		TArray<FOrderedDraw, TInlineAllocator<8>> Draws;
		bool bContainsGem = false;
		for (const FlilToonResolvedViewMesh& Mesh : Context.ResolvedMeshes)
		{
			if ((Mesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Transparent)) == 0u ||
				(RenderQueueFilter.IsSet() && Mesh.RenderQueue != RenderQueueFilter.GetValue())) continue;
			const uint64 Key = CalculatelilToonTransparentSortKey(&View, Mesh.Mesh.PrimitiveSceneProxy,
				Mesh.Mesh.MeshBatch->MeshIdInPrimitive, *Mesh.Mesh.RenderParameters).PackedData;
			Draws.Add({Mesh.RenderQueue, Key, &Mesh.Mesh});
			bContainsGem |= Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::Gem ||
				Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::Refraction || Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::RefractionBlur;
		}
		if (bContainsGem)
		{
			Draws.StableSort([](const FOrderedDraw& A, const FOrderedDraw& B)
			{
				return A.Queue == B.Queue ? A.Key < B.Key : A.Queue < B.Queue;
			});
			// Unity batches the consecutive submeshes of a renderer that share one Gem material instance: their PRE
			// passes all run before their FORWARD passes, so stacked layers add instead of erasing each other.
			int32 GemBatchEnd = 0;
			for (int32 DrawIndex = 0; DrawIndex < Draws.Num(); ++DrawIndex)
			{
				const FOrderedDraw& Draw = Draws[DrawIndex];
                const auto Mode = Draw.Mesh->Descriptor->BlendMode;
                const bool bBuiltInPipeline = ResolvelilToonDrawPipeline(*Draw.Mesh, Context) == ElilToonRenderPipeline::BuiltIn;
				// Named BRP background: first consumer only, before its PRE/blur draws.
				// Later consumers deliberately reuse this snapshot rather than the latest color.
				if (!ViewResources.NamedGrabPass && (Mode == ElilToonBlendMode::Gem || Mode == ElilToonBlendMode::Refraction || Mode == ElilToonBlendMode::RefractionBlur))
					ViewResources.NamedGrabPass = AddlilToonGrabPass(GraphBuilder, View, ViewResources,
						NeedslilToonGrabMipChain(Context) ? ElilToonGrabPassKind::NamedMipChain : ElilToonGrabPassKind::Named);
                // Each surface now converts to the common target domain before blending.
                // Whole-buffer Gamma wrappers would convert neighboring pipeline surfaces twice.
				if (Mode == ElilToonBlendMode::Gem)
				{
					if (DrawIndex >= GemBatchEnd)
					{
						GemBatchEnd = DrawIndex + 1;
						while (GemBatchEnd < Draws.Num() &&
							Draws[GemBatchEnd].Queue == Draw.Queue &&
							Draws[GemBatchEnd].Mesh->CompiledMaterial == Draw.Mesh->CompiledMaterial &&
							Draws[GemBatchEnd].Mesh->PrimitiveSceneProxy == Draw.Mesh->PrimitiveSceneProxy) ++GemBatchEnd;
						for (int32 BatchIndex = DrawIndex; BatchIndex < GemBatchEnd; ++BatchIndex)
						{
							if (EnumHasAnyFlags(Draws[BatchIndex].Mesh->Descriptor->PassMask, ElilToonMaterialPassMask::TransparentPre))
							{
								AddlilToonTransparentPreDynamicMeshPass(GraphBuilder, View, ViewResources, Context,
									RenderQueueFilter, Draws[BatchIndex].Mesh);
							}
						}
					}
				}
				else if ((Mode == ElilToonBlendMode::Refraction || Mode == ElilToonBlendMode::RefractionBlur) &&
					EnumHasAnyFlags(Draw.Mesh->Descriptor->PassMask, ElilToonMaterialPassMask::TransparentPre))
				{
					AddlilToonTransparentPreDynamicMeshPass(GraphBuilder, View, ViewResources, Context,
						RenderQueueFilter, Draw.Mesh);
				}
				FRDGTextureRef Anonymous = nullptr;
				if (Mode == ElilToonBlendMode::RefractionBlur && bBuiltInPipeline)
				{
					// Keep this draw's horizontal pass, anonymous snapshot and forward pass adjacent.
					// Neither blur draw reads its own attachment. Mesh draws keep captures external
					// until the graph ends, so every blur draw recaptures into one view texture.
					AddlilToonTransparentDynamicMeshPass(GraphBuilder, View, ViewResources, Context, RenderQueueFilter, Draw.Mesh, true);
					ViewResources.AnonymousGrabPass = AddlilToonGrabPass(GraphBuilder, View, ViewResources,
						ElilToonGrabPassKind::Anonymous, ViewResources.AnonymousGrabPass);
					Anonymous = ViewResources.AnonymousGrabPass;
				}
				AddlilToonTransparentDynamicMeshPass(GraphBuilder, View, ViewResources, Context,
					RenderQueueFilter, Draw.Mesh, false, Anonymous);
			}
			return;
		}
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	FlilToonViewResources DrawResources = ViewResources;
	if (SingleMesh && ViewResources.NamedGrabPass)
	{
		DrawResources.SceneColor = AnonymousGrab ? AnonymousGrab : ViewResources.NamedGrabPass;
	}
	SetuplilToonMeshPassParameters(GraphBuilder, View, DrawResources, *PassParameters, Context.ShadowBackend, true);
	if (SingleMesh && ViewResources.NamedGrabPass)
		PassParameters->lilSceneColorUVFromSvPosition = FVector4f(1.0f / ViewResources.lilTextureExtent.X, 1.0f / ViewResources.lilTextureExtent.Y, 0, 0);
	BindlilToonBasePassColorTargets(*PassParameters, ViewResources);
	if (ViewResources.lilDepth)
	{
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilWrite);
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<
		CW_RGBA,
		BO_Add,
		BF_SourceAlpha,
		BF_InverseSourceAlpha,
		BO_Add,
		BF_One,
		BF_InverseSourceAlpha>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	ViewLightParameters.ReferenceShadowControls = ViewResources.ReferenceShadowControls;
	ViewLightParameters.ReferenceShadowMatrix = ViewResources.ReferenceShadowMatrix;
	ViewLightParameters.bRefractionBlurFirst = bBlurFirst;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters, false);

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilTransparentPass.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, RenderQueueFilter, SingleMesh](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonBaseMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				true,
				false,
				false,
				false,
				DynamicMeshPassContext);

			if (SingleMesh)
			{
				PassMeshProcessor.AddResolvedMeshBatch(*SingleMesh, ~0ull);
			}
			else
			{
			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				ElilToonViewPassBucket::Transparent,
				RenderQueueFilter);
			}
		});
}

void AddlilToonDepthDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	if (Context.bFuseOpaqueDepthIntoBase ||
		!Context.HasBucket(ElilToonViewPassBucket::Depth) ||
		!ViewResources.lilDepth)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, false, false);
	PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
		ViewResources.lilDepthMSAA,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilWrite);

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilDepthPrepass.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonDepthMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				Context.LightParameters,
				false,
				false,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(PassMeshProcessor, Context, ElilToonViewPassBucket::Depth);
		});
}

void AddlilToonFakeShadowReceiverDepthDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	if (!Context.HasBucket(ElilToonViewPassBucket::FakeShadowReceiverDepth) ||
		!ViewResources.lilFakeShadowReceiverDepth)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, false, false);
	PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
		ViewResources.lilFakeShadowReceiverDepthMSAA,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilWrite);

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilFakeShadowReceiverDepth.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonDepthMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				Context.LightParameters,
				false,
				false,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				ElilToonViewPassBucket::FakeShadowReceiverDepth);
		});
}

void AddlilToonSceneShadowDepthDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	const FlilToonRendererSettingsSnapshot& Settings =
		GetlilToonRendererSettingsSnapshot_RenderThread();
	if (!Context.HasBucket(ElilToonViewPassBucket::SceneShadowDepth) ||
		!Settings.bCastSceneShadows ||
		!ViewResources.lilSceneShadowDepth)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, false, false);
	PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
		ViewResources.lilSceneShadowDepthMSAA,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilWrite);

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilSceneShadowDepth.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonDepthMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				Context.LightParameters,
				true,
				false,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(PassMeshProcessor, Context, ElilToonViewPassBucket::SceneShadowDepth);
		});
}

void AddlilToonRayTracedShadowReceiverDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	// The scene shadow receivers when RayTracedSoft is the backend, and the meshes whose normals the cavity of the
	// ambient occlusion reads.
	const bool bSceneShadowReceivers =
		Context.ShadowBackend.ActiveBackend == ElilToonSceneShadowMode::RayTracedSoft &&
		Context.HasBucket(ElilToonViewPassBucket::RayTracedSoftReceiver);
	const bool bNormalOnly = Context.HasBucket(ElilToonViewPassBucket::AmbientOcclusionNormal);
	if ((!bSceneShadowReceivers && !bNormalOnly) ||
		!ViewResources.lilShadowReceiverDepth ||
		!ViewResources.lilShadowReceiverNormal ||
		!ViewResources.lilShadowReceiverMask)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, false, false);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(
		ViewResources.lilShadowReceiverNormal,
		ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets[1] = FRenderTargetBinding(
		ViewResources.lilShadowReceiverMask,
		ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
		ViewResources.lilShadowReceiverDepthMSAA,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilNop);

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());

	FlilToonViewLightParameters NormalOnlyLightParameters = Context.LightParameters;
	NormalOnlyLightParameters.bReceiverNormalOnly = true;

	AddDrawDynamicMeshPass(
		GraphBuilder,
		bSceneShadowReceivers
			? RDG_EVENT_NAME("lilToon.RayTracedShadow.ReceiverDepthNormal.DynamicMeshes")
			: RDG_EVENT_NAME("lilToonAmbientOcclusionNormal.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, NormalOnlyLightParameters, bSceneShadowReceivers](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			const FScene* Scene = View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
			FlilToonDepthMeshProcessor PassMeshProcessor(
				Scene,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				Context.LightParameters,
				false,
				true,
				DynamicMeshPassContext);
			FlilToonDepthMeshProcessor NormalOnlyProcessor(
				Scene,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				NormalOnlyLightParameters,
				false,
				true,
				DynamicMeshPassContext);

			const uint16 SceneShadowReceiverBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::RayTracedSoftReceiver);
			const uint16 NormalBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::AmbientOcclusionNormal);
			for (const FlilToonResolvedViewMesh& Mesh : Context.ResolvedMeshes)
			{
				// A scene shadow receiver is drawn as one; the cavity's other meshes add their depth and normal only.
				if (bSceneShadowReceivers && (Mesh.BucketMask & SceneShadowReceiverBit) != 0u)
				{
					PassMeshProcessor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				}
				else if ((Mesh.BucketMask & NormalBit) != 0u)
				{
					NormalOnlyProcessor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				}
			}
		});
}

void AddlilToonRayTracedSoftSceneShadowPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	if (Context.ShadowBackend.ActiveBackend != ElilToonSceneShadowMode::RayTracedSoft ||
		!ViewResources.lilShadowReceiverDepth ||
		!ViewResources.lilShadowReceiverNormal ||
		!ViewResources.lilShadowReceiverMask)
	{
		return;
	}

	const FlilToonViewLightParameters& ViewLightParameters = Context.LightParameters;
	if (!ViewLightParameters.bHasSceneMainLight ||
		!ViewLightParameters.bMainLightCastsRayTracedShadow ||
		ViewLightParameters.MainLightChannelMask == 0u)
	{
		return;
	}

	FlilToonRayTracedShadowInputs Inputs;
	Inputs.ReceiverDepth = ViewResources.lilShadowReceiverDepth;
	Inputs.ReceiverNormal = ViewResources.lilShadowReceiverNormal;
	Inputs.ReceiverCoverageAndLightingChannels = ViewResources.lilShadowReceiverMask;
	Inputs.ReceiverViewRect = Get_lilToonPassViewRect(View, ViewResources);
	const FViewShaderParameters ShadowViewParameters =
		MakelilToonPassViewShaderParameters(View, ViewResources);
	Inputs.ViewUniformBuffer = ShadowViewParameters.View.GetUniformBufferRef();
	Inputs.ViewRect = Inputs.ReceiverViewRect;
	Inputs.LightDirection = ViewLightParameters.MainLightDirection;
	Inputs.DirectionalSourceRadius = ViewLightParameters.MainLightAngularRadius;
	Inputs.LightLightingChannelMask = ViewLightParameters.MainLightChannelMask & 0x7u;
	Inputs.SamplesPerPixel = static_cast<uint32>(FMath::Clamp(Settings.RayTracingSamplesPerPixel, 1, 16));
	Inputs.NormalBias = FMath::Max(Settings.RayTracingNormalBias, 0.0f);
	Inputs.SlopeBias = FMath::Max(Settings.RayTracingSlopeBias, 0.0f);
	Inputs.TraceDistance = FMath::Max(Settings.SceneShadowTraceDistance, 0.0f);
	Inputs.FilterPassCount = static_cast<uint32>(FMath::Clamp(Settings.RayTracingFilterPassCount, 0, 4));
	Inputs.ResolutionScale = FMath::Clamp(Settings.RayTracingResolutionScale, 0.25f, 1.0f);

	const FlilToonRayTracedShadowOutputs Outputs = AddlilToonRayTracedShadowPasses(
		GraphBuilder,
		View,
		Inputs);
	if (Outputs.IsValid())
	{
		ViewResources.lilSceneShadowRaw = Outputs.RawVisibilityAndHitDistance;
		ViewResources.lilSceneShadowFiltered = Outputs.FilteredVisibilityAndHitDistance;
		ViewResources.lilSceneShadowOutputRect = Outputs.ViewRect;

		// lilToon's mesh material draw commands bind these textures through raw
		// FRHITexture pointers and are built before graph execution. Promote the
		// transient RDG outputs now so GetRHI() returns the same immediately
		// allocated resources whose read dependencies remain declared on the mesh
		// pass parameters.
		(void)GraphBuilder.ConvertToExternalTexture(ViewResources.lilSceneShadowRaw);
		(void)GraphBuilder.ConvertToExternalTexture(ViewResources.lilSceneShadowFiltered);
	}
}

void AddlilToonFakeShadowDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const ElilToonViewPassBucket Bucket,
	const TCHAR* PassName,
	const TOptional<int32> RenderQueueFilter = {})
{
	check(Bucket == ElilToonViewPassBucket::FakeShadow ||
		Bucket == ElilToonViewPassBucket::LateFakeShadow);
	if (!Context.HasBucket(Bucket) || !ViewResources.lilColor)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	// FakeShadow still uses vertex Sky SH for direction, but its color now
	// consumes the shared pixel fog atlas like the other color passes.
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, false,
		View.VolumetricFogResources.IntegratedLightScatteringTexture != nullptr, true);
	PassParameters->RenderTargets[0] = Make_lilToonRenderTargetBinding(ViewResources.lilColorMSAA, ERenderTargetLoadAction::ELoad);
	if (ViewResources.lilDepth)
	{
		const lilToon::Renderer::Internal::ElilToonFakeShadowSchedule Schedule =
			Bucket == ElilToonViewPassBucket::LateFakeShadow
				? lilToon::Renderer::Internal::ElilToonFakeShadowSchedule::AfterOpaqueBase
				: lilToon::Renderer::Internal::ElilToonFakeShadowSchedule::BeforeOpaqueBase;
		const bool bWritesDepth =
			lilToon::Renderer::Internal::DoesFakeShadowScheduleWriteDepth(
				Context.FakeShadowDepthWriteState,
				Schedule);
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			bWritesDepth
				? FExclusiveDepthStencil::DepthWrite_StencilWrite
				: FExclusiveDepthStencil::DepthRead_StencilWrite);
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(
		View.GetFeatureLevel() < ERHIFeatureLevel::SM6
			? TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI()
			: TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
	// The pixel fog reads this pass's lilToonEnvironment. As for Fur, bind it from
	// the pass resources; raw context lighting leaves that shader slot unbound.
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters, false);
	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("%s", PassName),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, Bucket, RenderQueueFilter](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonFakeShadowMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				Bucket,
				RenderQueueFilter);
		});
}

void AddlilToonOutlineDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const TOptional<int32> RenderQueueFilter = {})
{
	if (!Context.HasBucket(ElilToonViewPassBucket::Outline) || !ViewResources.lilColor)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, true);
	PassParameters->RenderTargets[0] = Make_lilToonRenderTargetBinding(ViewResources.lilColorMSAA, ERenderTargetLoadAction::ELoad);
	if (ViewResources.lilStencilMaskMSAA.IsValid())
	{
		PassParameters->RenderTargets[1] = Make_lilToonRenderTargetBinding(ViewResources.lilStencilMaskMSAA, ERenderTargetLoadAction::ELoad);
	}
	if (ViewResources.lilDepth)
	{
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			lilToon::Renderer::Internal::GetlilToonMaterialControlledPassDepthAccess());
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	ViewLightParameters.ReferenceShadowControls = ViewResources.ReferenceShadowControls;
	ViewLightParameters.ReferenceShadowMatrix = ViewResources.ReferenceShadowMatrix;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters);

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilOutlinePass.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, RenderQueueFilter](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonOutlineMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				ElilToonViewPassBucket::Outline,
				RenderQueueFilter);
		});
}

void AddlilToonFurDynamicMeshPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const bool bFurPrePass,
	const TOptional<int32> RenderQueueFilter = {})
{
	const ElilToonViewPassBucket Bucket = bFurPrePass
		? ElilToonViewPassBucket::FurPre
		: ElilToonViewPassBucket::Fur;
	if (!Context.HasBucket(Bucket) || !ViewResources.lilColor)
	{
		return;
	}

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, true);
	PassParameters->RenderTargets[0] = Make_lilToonRenderTargetBinding(ViewResources.lilColorMSAA, ERenderTargetLoadAction::ELoad);
	if (ViewResources.lilDepth)
	{
		PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
			ViewResources.lilDepthMSAA,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilWrite);
	}

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
	// Fur uses the same scene-shadow UB and textures as other forward passes.
	// Raw context lighting has no pass resources and leaves shader slots unbound.
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters, false);
	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME(
			"lilFur%sPass.DynamicMeshes",
			bFurPrePass ? TEXT("Pre") : TEXT("")),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters, bFurPrePass, Bucket, RenderQueueFilter](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FlilToonFurMeshProcessor PassMeshProcessor(
				View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr,
				View.GetFeatureLevel(),
				&View,
				DrawRenderState,
				ViewLightParameters,
				bFurPrePass,
				DynamicMeshPassContext);

			AddlilToonResolvedPassBucket(
				PassMeshProcessor,
				Context,
				Bucket,
				RenderQueueFilter);
		});
}

// Receive mask of the ambient occlusion: the receive strength of the lilToon surface that owns the depth of each
// sample, 1 where no draw says otherwise. Only the meshes whose material receives less than fully are drawn, with a
// depth test for equality over the lilToon depth, which stays as it is. A material that writes no depth leaves the
// strength of the surface whose depth lies under it.
FRDGTextureRef AddlilToonAmbientOcclusionReceiveMaskPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	FRDGTextureRef lilDepth = ViewResources.lilDepthMSAA.Target;
	FRDGTextureRef Mask = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			lilDepth->Desc.Extent, PF_R8, FClearValueBinding::White, TexCreate_RenderTargetable | TexCreate_ShaderResource, 1, lilDepth->Desc.NumSamples),
		TEXT("lilToon.AmbientOcclusionReceiveMask"));
	AddClearRenderTargetPass(GraphBuilder, Mask, FLinearColor::White);

	FlilToonMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
	SetuplilToonMeshPassParameters(GraphBuilder, View, ViewResources, *PassParameters, Context.ShadowBackend, false, false);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(Mask, ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = Make_lilToonDepthStencilBinding(
		ViewResources.lilDepthMSAA,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthRead_StencilNop);

	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
	FlilToonViewLightParameters ViewLightParameters = Context.LightParameters;
	SetuplilToonSceneShaderBindings(GraphBuilder, View, *PassParameters, ViewLightParameters, false);
	ViewLightParameters.bAmbientOcclusionReceiveMask = true;
	// Only the vertex stages matter here; the Outline processor then asks for its plain pixel shader permutation.
	ViewLightParameters.bWriteDebugOutputs = false;
	ViewLightParameters.bUseInlineRayTracingSceneShadow = false;
	ViewLightParameters.bTraceLocalShadows = false;

	AddDrawDynamicMeshPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilToonAmbientOcclusionReceiveMask.DynamicMeshes"),
		PassParameters,
		View,
		Get_lilToonPassViewRect(View, ViewResources),
		[&View, &Context, DrawRenderState, ViewLightParameters](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			const FScene* Scene = View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
			FlilToonDepthMeshProcessor SurfaceProcessor(
				Scene, View.GetFeatureLevel(), &View, DrawRenderState, ViewLightParameters, false, false, DynamicMeshPassContext);
			FlilToonOutlineMeshProcessor OutlineProcessor(
				Scene, View.GetFeatureLevel(), &View, DrawRenderState, ViewLightParameters, DynamicMeshPassContext);
			FlilToonFurMeshProcessor FurProcessor(
				Scene, View.GetFeatureLevel(), &View, DrawRenderState, ViewLightParameters, false, DynamicMeshPassContext);
			FlilToonFurMeshProcessor FurPreProcessor(
				Scene, View.GetFeatureLevel(), &View, DrawRenderState, ViewLightParameters, true, DynamicMeshPassContext);
			const uint16 PrepassBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Depth);
			const uint16 SurfaceBits =
				GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Opaque) |
				GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Overlay) |
				GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Transparent);
			const uint16 TransparentPreBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::TransparentPre);
			const uint16 OutlineBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Outline);
			const uint16 FurBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Fur);
			const uint16 FurPreBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::FurPre);
			for (const FlilToonResolvedViewMesh& Mesh : Context.ResolvedMeshes)
			{
				if (!UseslilToonAmbientOcclusionReceiveMask(Mesh))
				{
					continue;
				}
				// Only a pass that writes depth can own it.
				const FlilToonMaterialRenderParameters& RenderParameters = *Mesh.Mesh.RenderParameters;
				if ((Mesh.BucketMask & PrepassBit) != 0u ||
					((Mesh.BucketMask & SurfaceBits) != 0u && GetlilToonZWrite(RenderParameters)) ||
					((Mesh.BucketMask & TransparentPreBit) != 0u && RenderParameters.bPreZWrite))
				{
					SurfaceProcessor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				}
				if ((Mesh.BucketMask & OutlineBit) != 0u && GetlilToonOutlineZWrite(RenderParameters))
				{
					OutlineProcessor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				}
				if ((Mesh.BucketMask & FurPreBit) != 0u)
				{
					FurPreProcessor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				}
				if ((Mesh.BucketMask & FurBit) != 0u && GetlilToonFurZWrite(RenderParameters))
				{
					FurProcessor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				}
			}
		});
	return Mask;
}

void AddlilToonForwardPassGroup(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context,
	const lilToon::Renderer::Internal::FlilToonForwardPassGroup& Group)
{
	using lilToon::Renderer::Internal::ElilToonForwardPassKind;
	const TOptional<int32> RenderQueueFilter(Group.RenderQueue);
	switch (Group.Kind)
	{
	case ElilToonForwardPassKind::FakeShadow:
		AddlilToonFakeShadowDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			ElilToonViewPassBucket::FakeShadow,
			TEXT("lilFakeShadowPass.QueueOrdered.DynamicMeshes"),
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::Opaque:
		AddlilToonBaseDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::LateFakeShadow:
		AddlilToonFakeShadowDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			ElilToonViewPassBucket::LateFakeShadow,
			TEXT("lilFakeShadowPass.AfterOpaqueBase.QueueOrdered.DynamicMeshes"),
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::Overlay:
		AddlilToonOverlayDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::TransparentPre:
		AddlilToonTransparentPreDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::Transparent:
		AddlilToonTransparentDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::Outline:
		AddlilToonOutlineDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::FurPre:
		AddlilToonFurDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			true,
			RenderQueueFilter);
		break;
	case ElilToonForwardPassKind::Fur:
		AddlilToonFurDynamicMeshPass(
			GraphBuilder,
			View,
			ViewResources,
			Context,
			false,
			RenderQueueFilter);
		break;
	default:
		checkNoEntry();
		break;
	}
}

}

void AddlilToonRenderPasses(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context)
{
	const FViewInfo& ViewInfo = static_cast<const FViewInfo&>(View);
	RDG_EVENT_SCOPE(GraphBuilder, "lilToon Render Passes");
	AddlilToonReferenceShadowPass(GraphBuilder, ViewInfo, ViewResources, Context);
	AddlilToonShadowMapPasses(GraphBuilder, ViewInfo, ViewResources, Context);
	AddlilToonDepthDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
	AddlilToonFakeShadowReceiverDepthDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
	AddlilToonSceneShadowDepthDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
	AddlilToonRayTracedShadowReceiverDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
	AddlilToonRayTracedSoftSceneShadowPasses(GraphBuilder, ViewInfo, ViewResources, Context);
	// The ambient occlusion darkens the lilToon color drawn so far, right before the forward pass group that
	// ViewResources.AmbientOcclusion names (or after the last group).
	const TArray<lilToon::Renderer::Internal::FlilToonForwardPassGroup>& ForwardGroups = Context.ForwardPassSchedule.Groups;
	const auto AddAmbientOcclusionBeforeGroup = [&GraphBuilder, &ViewInfo, &ViewResources, &Context](const int32 GroupIndex)
	{
		if (ViewResources.AmbientOcclusion.IsEnabled() && ViewResources.AmbientOcclusion.GroupIndex == GroupIndex)
		{
			FRDGTextureRef ReceiveMask = ViewResources.AmbientOcclusion.bReceiveMask
				? AddlilToonAmbientOcclusionReceiveMaskPass(GraphBuilder, ViewInfo, ViewResources, Context)
				: nullptr;
			AddlilToonAmbientOcclusionPasses(GraphBuilder, ViewInfo, ViewResources, ViewResources.AmbientOcclusion, ReceiveMask);
		}
	};
	if (Context.ForwardPassSchedule.bRequiresQueueOrderedPasses)
	{
		for (int32 GroupIndex = 0; GroupIndex < ForwardGroups.Num(); ++GroupIndex)
		{
			const lilToon::Renderer::Internal::FlilToonForwardPassGroup& Group = ForwardGroups[GroupIndex];
			AddAmbientOcclusionBeforeGroup(GroupIndex);
			const bool bUseCompleteReceiverDepthForEarlyFakeShadow =
				Group.Kind == lilToon::Renderer::Internal::ElilToonForwardPassKind::FakeShadow &&
				Context.bUsesDedicatedFakeShadowReceiverDepth;
			if (bUseCompleteReceiverDepthForEarlyFakeShadow)
			{
				check(ViewResources.lilDepthMSAA.IsValid());
				check(ViewResources.lilFakeShadowReceiverDepthMSAA.IsValid());
				check(ViewResources.lilQueueLocalDepthScratchMSAA.IsValid());
				AddlilToonDepthPlaneCopyPass(
					GraphBuilder,
					ViewInfo,
					ViewResources,
					ViewResources.lilDepthMSAA.Target,
					ViewResources.lilQueueLocalDepthScratchMSAA.Target,
					TEXT("lilToon.FakeShadow.BackupQueueLocalDepth"));
				AddlilToonDepthPlaneCopyPass(
					GraphBuilder,
					ViewInfo,
					ViewResources,
					ViewResources.lilFakeShadowReceiverDepthMSAA.Target,
					ViewResources.lilDepthMSAA.Target,
					TEXT("lilToon.FakeShadow.InstallCompleteReceiverDepth"));
			}
			AddlilToonForwardPassGroup(
				GraphBuilder,
				ViewInfo,
				ViewResources,
				Context,
				Group);
			if (bUseCompleteReceiverDepthForEarlyFakeShadow)
			{
				AddlilToonDepthPlaneCopyPass(
					GraphBuilder,
					ViewInfo,
					ViewResources,
					ViewResources.lilQueueLocalDepthScratchMSAA.Target,
					ViewResources.lilDepthMSAA.Target,
					TEXT("lilToon.FakeShadow.RestoreQueueLocalDepth"));
			}
		}
	}
	else
	{
		// Each kind of pass runs once here, in the order of its group, so a group is found by its kind.
		using lilToon::Renderer::Internal::ElilToonForwardPassKind;
		const auto AddAmbientOcclusionBeforeKind = [&ForwardGroups, &AddAmbientOcclusionBeforeGroup](const ElilToonForwardPassKind Kind)
		{
			AddAmbientOcclusionBeforeGroup(ForwardGroups.IndexOfByPredicate(
				[Kind](const lilToon::Renderer::Internal::FlilToonForwardPassGroup& Group) { return Group.Kind == Kind; }));
		};
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::FakeShadow);
		AddlilToonFakeShadowDynamicMeshPass(
			GraphBuilder,
			ViewInfo,
			ViewResources,
			Context,
			ElilToonViewPassBucket::FakeShadow,
			TEXT("lilFakeShadowPass.DynamicMeshes"));
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::Opaque);
		AddlilToonBaseDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::LateFakeShadow);
		AddlilToonFakeShadowDynamicMeshPass(
			GraphBuilder,
			ViewInfo,
			ViewResources,
			Context,
			ElilToonViewPassBucket::LateFakeShadow,
			TEXT("lilFakeShadowPass.AfterOpaqueBase.DynamicMeshes"));
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::Outline);
		AddlilToonOutlineDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::Overlay);
		AddlilToonOverlayDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::TransparentPre);
		AddlilToonTransparentPreDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::Transparent);
		AddlilToonTransparentDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context);
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::FurPre);
		AddlilToonFurDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context, true);
		AddAmbientOcclusionBeforeKind(ElilToonForwardPassKind::Fur);
		AddlilToonFurDynamicMeshPass(GraphBuilder, ViewInfo, ViewResources, Context, false);
	}
	AddAmbientOcclusionBeforeGroup(ForwardGroups.Num());
	AddlilToonResetRasterStatePass(GraphBuilder, ViewResources);
}
