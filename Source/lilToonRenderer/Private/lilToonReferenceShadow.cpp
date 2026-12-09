#include "lilToonReferenceShadow.h"

#include "DynamicBufferAllocator.h"
#include "GlobalRenderResources.h"
#include "GPUScene.h"
#include "MeshElementCollector.h"
#include "MeshPassProcessor.inl"
#include "RenderGraphBuilder.h"
#include "SceneManagement.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "lilToonMeshPassProcessor.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRenderResources.h"
#include "lilToonSceneProxyData.h"
#include "lilToonViewRenderContext.h"

namespace
{
class FlilToonReferenceShadowCollector
{
	class FCollector : public FMeshElementCollector
	{
	public:
		FCollector(ERHIFeatureLevel::Type Level, FSceneRenderingBulkObjectAllocator& Allocator)
			: FMeshElementCollector(Level, Allocator) {}
		using FMeshElementCollector::Start;
		using FMeshElementCollector::Finish;
		using FMeshElementCollector::AddViewMeshArrays;
		using FMeshElementCollector::SetPrimitive;
	};
	FSceneRenderingBulkObjectAllocator Allocator;
	FGlobalDynamicVertexBuffer VertexBuffer;
	FGlobalDynamicIndexBuffer IndexBuffer;
	FGlobalDynamicReadBuffer ReadBuffer;
	FSimpleElementCollector SimpleElements;
	FCollector Collector;
public:
	TArray<FMeshBatchAndRelevance, SceneRenderingAllocator> Meshes;
	FlilToonReferenceShadowCollector(FRDGBuilder& GraphBuilder, FViewInfo& View, FScene& Scene)
		: Collector(View.GetFeatureLevel(), Allocator)
	{
		auto& RHICmdList = GraphBuilder.RHICmdList;
		VertexBuffer.Init(RHICmdList);
		IndexBuffer.Init(RHICmdList);
		ReadBuffer.InitResource(RHICmdList);
		Collector.Start(RHICmdList, VertexBuffer, IndexBuffer, ReadBuffer);
		Collector.AddViewMeshArrays(&View, &Meshes, &SimpleElements, &View.DynamicPrimitiveCollector);
		TArray<const FSceneView*> Views = {&View};
		// Collect from the scene, not the camera's visibility list. Light-frustum rasterization clips the result.
		for (const FPrimitiveSceneInfo* Primitive : Scene.Primitives)
		{
			const auto* Proxy = lilToon::SceneProxy::TryGet(Primitive->Proxy);
			if (!Proxy || !Proxy->IslilToonPassEnabled() || !Proxy->CastslilToonSceneShadow()) continue;
			Collector.SetPrimitive(Primitive->Proxy, FHitProxyId());
			Primitive->Proxy->GetDynamicMeshElements(Views, *View.Family, 1u, Collector);
		}
		Collector.Finish();
		VertexBuffer.Commit();
		IndexBuffer.Commit();
		ReadBuffer.Commit(RHICmdList);
		View.DynamicPrimitiveCollector.Commit();
		// Supported static/skinned proxies use persistent scene primitives. Never submit an unuploaded dynamic ID.
		Meshes.RemoveAll([](const FMeshBatchAndRelevance& Mesh)
		{
			return Mesh.Mesh->Elements.ContainsByPredicate([](const FMeshBatchElement& Element)
			{
				return Element.PrimitiveIdMode == PrimID_DynamicPrimitiveShaderData;
			});
		});
	}
	~FlilToonReferenceShadowCollector() { ReadBuffer.ReleaseResource(); }
};
}

void AddlilToonReferenceShadowPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context)
{
	const auto& Environment = Context.LightParameters.ReferenceEnvironment;
	const auto& Settings = Environment.Shadow;
	FScene* Scene = View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
	if (!Environment.bEnabled || !Settings.bEnabled || !Scene) return;
	const bool Point = Settings.Projection == ElilToonReferenceShadowProjection::Point;
	const bool Ortho = Settings.Projection == ElilToonReferenceShadowProjection::Directional;
	const int32 Faces = Point ? 6 : 1;
	const FIntPoint Extent(Settings.Resolution * Faces, Settings.Resolution);
	const auto Desc = FRDGTextureDesc::Create2D(Extent, PF_DepthStencil, FClearValueBinding::DepthFar,
		TexCreate_DepthStencilTargetable | TexCreate_ShaderResource);
	Resources.ReferenceShadowAtlas = GraphBuilder.CreateTexture(Desc, TEXT("lilToon.ReferenceShadowAtlas"));
	// Receivers sample only the directional (BRP ForwardBase) shadow; Spot and Point keep the caster depth.
	// z selects the filter: -1 Unity hard, -2 Unity soft, otherwise the Box radius.
	const float Filter = Settings.Filter == ElilToonReferenceShadowFilter::Hard ? -1.0f
		: Settings.Filter == ElilToonReferenceShadowFilter::Soft ? -2.0f : static_cast<float>(Settings.FilterRadius);
	Resources.ReferenceShadowControls = Ortho ? FVector4f(1.0f, Settings.DepthBias, Filter, Settings.Resolution) : FVector4f(0, 0, 0, 0);
	FVector HeadOrigin = View.ViewMatrices.GetViewOrigin();
	if (const FViewInfo* OtherEye = View.GetInstancedView())
	{
		HeadOrigin = (HeadOrigin + OtherEye->ViewMatrices.GetViewOrigin()) * 0.5;
	}
	const FVector Directions[6] = {FVector(1,0,0), FVector(-1,0,0), FVector(0,1,0), FVector(0,-1,0), FVector(0,0,1), FVector(0,0,-1)};
	for (int32 Face = 0; Face < Faces; ++Face)
	{
		FSceneViewInitOptions Options;
		Options.ViewFamily = View.Family;
		Options.ViewOrigin = Settings.LightTransform.GetLocation();
		Options.SetViewRectangle(FIntRect(Face * Settings.Resolution, 0, (Face + 1) * Settings.Resolution, Settings.Resolution));
		const FMatrix Rotation = Point ? FRotationMatrix::MakeFromXZ(Directions[Face], Face >= 4 ? FVector(0,1,0) : FVector(0,0,1)).GetTransposed()
			: FQuatRotationMatrix(Settings.LightTransform.GetRotation().Inverse());
		Options.ViewRotationMatrix = Rotation * FMatrix(FPlane(0,0,1,0), FPlane(1,0,0,0), FPlane(0,1,0,0), FPlane(0,0,0,1));
		Options.ProjectionMatrix = Ortho
			? FMatrix(FReversedZOrthoMatrix(Settings.OrthoWidthCm * 0.5f, Settings.OrthoWidthCm * 0.5f, 1.0f / (Settings.FarCm - Settings.NearCm), -Settings.NearCm))
			: FMatrix(FReversedZPerspectiveMatrix(FMath::DegreesToRadians(Point ? 45.0f : Settings.FieldOfViewDegrees * 0.5f), 1.0f, 1.0f, Settings.NearCm, Settings.FarCm));
		// Unity draws the directional map into a render texture stored bottom-up. Mirror the rows so that the
		// rasterization, the dither rows and the filter taps follow Unity's; receivers sample the same matrix.
		if (Ortho) Options.ProjectionMatrix = Options.ProjectionMatrix * FScaleMatrix(FVector(1.0, -1.0, 1.0));
		auto* ShadowView = GraphBuilder.AllocObject<FViewInfo>(Options);
		ShadowView->ViewRect = ShadowView->UnconstrainedViewRect;
		ShadowView->ShaderMap = View.ShaderMap;
		ShadowView->CachedViewUniformShaderParameters = MakeUnique<FViewUniformShaderParameters>(*View.CachedViewUniformShaderParameters);
		FBox VolumeBounds[TVC_MAX];
		ShadowView->SetupUniformBufferParameters(ShadowView->ViewMatrices, ShadowView->ViewMatrices, VolumeBounds, TVC_MAX, *ShadowView->CachedViewUniformShaderParameters);
		ShadowView->SetupCommonViewUniformBufferParameters(*ShadowView->CachedViewUniformShaderParameters, Extent, 1,
			ShadowView->ViewRect, ShadowView->ViewMatrices, ShadowView->ViewMatrices);
		// Project from the light, but evaluate distance fade from the rendering
		// camera/head, as BRP's _WorldSpaceCameraPos does in a shadow caster.
		const FDFVector3 CameraOrigin(HeadOrigin);
		ShadowView->CachedViewUniformShaderParameters->ViewOriginHigh = CameraOrigin.High;
		ShadowView->CachedViewUniformShaderParameters->ViewOriginLow = CameraOrigin.Low;
		ShadowView->CachedViewUniformShaderParameters->TranslatedWorldCameraOrigin =
			FVector3f(HeadOrigin + ShadowView->ViewMatrices.GetPreViewTranslation());
		ShadowView->ViewUniformBuffer = TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(
			*ShadowView->CachedViewUniformShaderParameters, UniformBuffer_SingleFrame);
		if (Face == 0) Resources.ReferenceShadowMatrix = FMatrix44f(FTranslationMatrix(-View.ViewMatrices.GetPreViewTranslation()) * ShadowView->ViewMatrices.GetWorldToClip());
		auto* Collector = GraphBuilder.AllocObject<FlilToonReferenceShadowCollector>(GraphBuilder, *ShadowView, *Scene);
		FlilToonViewResources ShadowResources = Resources;
		ShadowResources.ReferenceShadowAtlas = nullptr;
		ShadowResources.lilColorMSAA = FRDGTextureMSAA();
		ShadowResources.lilViewRect = ShadowView->ViewRect;
		ShadowResources.lilTextureExtent = Extent;
		ShadowResources.lilDepthMSAA = FRDGTextureMSAA(Resources.ReferenceShadowAtlas);
		ShadowResources.lilDepth = Resources.ReferenceShadowAtlas;
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
		lilToon::Renderer::Private::SetuplilToonMeshPassParameters(GraphBuilder, *ShadowView, ShadowResources, *Parameters, Context.ShadowBackend, false, false);
		// Setup recreates the ordinary view uniforms; retain the camera origin
		// above in the uniforms actually bound to the caster draw.
		Parameters->View.View = ShadowView->ViewUniformBuffer;
		Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(Resources.ReferenceShadowAtlas,
			Face == 0 ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad,
			Face == 0 ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite);
		FlilToonViewLightParameters Lights = Context.LightParameters;
		Lights.bHasMainLight = true;
		Lights.MainLightDirection = FVector3f(Point ? -Directions[Face] : -Settings.LightTransform.GetUnitAxis(EAxis::X));
		Lights.bReferenceShadowCaster = true;
		// BRP SHADOWS_CUBE always dithers; SHADOWS_DEPTH dithers only for orthographic lights.
		Lights.bReferenceShadowDither = Ortho || Point;
		Lights.bReferenceShadowMirrored = Ortho;
		FMeshPassProcessorRenderState State;
		State.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
		State.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
		AddDrawDynamicMeshPass(GraphBuilder, RDG_EVENT_NAME("lilToon.ReferenceShadow.Face%d", Face), Parameters,
			*ShadowView, ShadowView->ViewRect, [Scene, ShadowView, Collector, State, Lights](FDynamicPassMeshDrawListContext* DrawContext)
		{
			FlilToonDepthMeshProcessor Processor(Scene, ShadowView->GetFeatureLevel(), ShadowView, State, Lights, true, false, DrawContext);
			for (const auto& Mesh : Collector->Meshes) Processor.AddMeshBatch(*Mesh.Mesh, ~0ull, Mesh.PrimitiveSceneProxy);
		}, true, true);
	}
}
