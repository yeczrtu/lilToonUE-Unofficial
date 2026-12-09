#include "lilToonViewRenderContext.h"
#include "lilToonAmbientOcclusion.h"
#include "lilToonUserSceneTexture.h"
#include "lilToonPlatformSupport.h"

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
#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonRenderResources.h"
#include "lilToonRayTracedShadowPass.h"
#include "lilToonRendererSettingsSnapshot.h"

#include "lilToonRenderPassBindings.h"

using namespace lilToon::Renderer::Private;

struct FlilToonGraphMeshContexts
{
	TMap<const FViewInfo*, FlilToonViewRenderContext*> Views;
};
RDG_REGISTER_BLACKBOARD_STRUCT(FlilToonGraphMeshContexts);

const FlilToonReferenceEnvironmentSettings& GetlilToonReferenceEnvironment(const FlilToonViewRenderContext& Context)
{
	return Context.LightParameters.ReferenceEnvironment;
}

namespace lilToon::Renderer::Private
{

FlilToonViewRenderContext& GetlilToonGraphMeshContext(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	auto& Contexts = GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphMeshContexts>();
	if (FlilToonViewRenderContext** Existing = Contexts.Views.Find(&View))
	{
		return **Existing;
	}
	auto* Context = GraphBuilder.AllocObject<FlilToonViewRenderContext>();
	Contexts.Views.Add(&View, Context);
	for (const FMeshBatchAndRelevance& MeshAndRelevance : View.DynamicMeshElements)
	{
		FlilToonResolvedViewMesh ResolvedMesh;
		if (MeshAndRelevance.Mesh && ResolvelilToonMeshBatch(
			*MeshAndRelevance.Mesh, MeshAndRelevance.PrimitiveSceneProxy, ResolvedMesh.Mesh))
		{
			Context->ResolvedMeshes.Add(MoveTemp(ResolvedMesh));
		}
	}
	return *Context;
}

void BuildlilToonViewRenderContext(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FlilToonViewRenderContext& Context)
{
	using lilToon::Renderer::Internal::ElilToonForwardPassKind;
	using lilToon::Renderer::Internal::FlilToonForwardPassOperation;

	bool bHasMixedDepthOpaqueMembership = false;
	bool bRequiresSinglePassSemantics = false;
	bool bHasDepthPrepassCandidate = false;
	bool bHasNonCoreDepthPrepassCandidate = false;
	TArray<FlilToonForwardPassOperation, TInlineAllocator<16>> ForwardOperations;
	const bool bAmbientOcclusionCavity = UseslilToonAmbientOcclusionCavity(View);
	for (FlilToonResolvedViewMesh& ResolvedMesh : Context.ResolvedMeshes)
	{
		const FlilToonCompiledMaterialDescriptor& Descriptor = *ResolvedMesh.Mesh.Descriptor;
		ResolvedMesh.RenderQueue = GetlilToonEffectiveUnityRenderQueueForSort(
			*ResolvedMesh.Mesh.RenderParameters,
			Descriptor.MaterialRole);
		const auto AddToBucket = [&ResolvedMesh](const ElilToonViewPassBucket Bucket)
		{
			ResolvedMesh.BucketMask |= GetlilToonViewPassBucketBit(Bucket);
		};

		if (ShouldDrawlilToonDepth(Descriptor))
		{
			AddToBucket(ElilToonViewPassBucket::Depth);
		}
		if (ResolvedMesh.Mesh.SceneProxy->CastslilToonSceneShadow() &&
			ShouldDrawlilToonSceneShadowDepth(Descriptor))
		{
			AddToBucket(ElilToonViewPassBucket::SceneShadowDepth);
		}
		if (ResolvedMesh.Mesh.SceneProxy->ReceiveslilToonSceneShadow() &&
			ShouldDrawlilToonRayTracedSoftReceiver(Descriptor))
		{
			AddToBucket(ElilToonViewPassBucket::RayTracedSoftReceiver);
		}
		// The receiver prepass draws the normals the cavity reads, whether or not the mesh receives scene shadows. A
		// bucket of its own keeps the bucket above what the scene shadow backend is decided from.
		if (bAmbientOcclusionCavity &&
			IslilToonAmbientOcclusionReceiverQueue(ResolvedMesh.RenderQueue) &&
			ShouldDrawlilToonRayTracedSoftReceiver(Descriptor))
		{
			AddToBucket(ElilToonViewPassBucket::AmbientOcclusionNormal);
		}
		if (ShouldDrawlilToonFakeShadow(Descriptor))
		{
			const lilToon::Renderer::Internal::ElilToonFakeShadowSchedule Schedule =
				lilToon::Renderer::Internal::ResolveFakeShadowSchedule(Descriptor);
			AddToBucket(
				Schedule ==
					lilToon::Renderer::Internal::ElilToonFakeShadowSchedule::AfterOpaqueBase
					? ElilToonViewPassBucket::LateFakeShadow
					: ElilToonViewPassBucket::FakeShadow);
			lilToon::Renderer::Internal::AccumulateFakeShadowDepthWriteState(
				Context.FakeShadowDepthWriteState,
				Schedule,
				lilToon::Renderer::Internal::ShouldFakeShadowWriteDepth(
					Descriptor.MaterialRole,
					GetlilToonZWrite(*ResolvedMesh.Mesh.RenderParameters)));
		}
		if (ShouldDrawlilToonBase(Descriptor, false, false, false))
		{
			AddToBucket(ElilToonViewPassBucket::Opaque);
		}
		if (ShouldDrawlilToonOutline(Descriptor))
		{
			AddToBucket(ElilToonViewPassBucket::Outline);
		}
		if (ShouldDrawlilToonBase(Descriptor, false, false, true))
		{
			AddToBucket(ElilToonViewPassBucket::Overlay);
		}
		if (lilToon::Platform::SupportsGeometryRendering(View.GetShaderPlatform()) && ShouldDrawlilToonFur(Descriptor))
		{
			if (EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::FurPre))
			{
				AddToBucket(ElilToonViewPassBucket::FurPre);
			}
			AddToBucket(ElilToonViewPassBucket::Fur);
		}
		if (ShouldDrawlilToonBase(Descriptor, false, true, false))
		{
			AddToBucket(ElilToonViewPassBucket::TransparentPre);
		}
		if (ShouldDrawlilToonBase(Descriptor, true, false, false))
		{
			AddToBucket(ElilToonViewPassBucket::Transparent);
		}

		const auto AddForwardOperation =
			[&ResolvedMesh, &ForwardOperations](
				const ElilToonViewPassBucket Bucket,
				const ElilToonForwardPassKind Kind)
			{
				if ((ResolvedMesh.BucketMask & GetlilToonViewPassBucketBit(Bucket)) != 0u)
				{
					ForwardOperations.Add({ResolvedMesh.RenderQueue, Kind});
				}
			};
		AddForwardOperation(ElilToonViewPassBucket::FakeShadow, ElilToonForwardPassKind::FakeShadow);
		AddForwardOperation(ElilToonViewPassBucket::Opaque, ElilToonForwardPassKind::Opaque);
		AddForwardOperation(ElilToonViewPassBucket::LateFakeShadow, ElilToonForwardPassKind::LateFakeShadow);
		AddForwardOperation(
			ElilToonViewPassBucket::Overlay,
			ElilToonForwardPassKind::Overlay);
		AddForwardOperation(
			ElilToonViewPassBucket::TransparentPre,
			ElilToonForwardPassKind::TransparentPre);
		AddForwardOperation(
			ElilToonViewPassBucket::Transparent,
			ElilToonForwardPassKind::Transparent);
		AddForwardOperation(ElilToonViewPassBucket::Outline, ElilToonForwardPassKind::Outline);
		AddForwardOperation(ElilToonViewPassBucket::FurPre, ElilToonForwardPassKind::FurPre);
		AddForwardOperation(ElilToonViewPassBucket::Fur, ElilToonForwardPassKind::Fur);

		const bool bDrawsDepth =
			(ResolvedMesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Depth)) != 0u;
		const bool bDrawsOpaque =
			(ResolvedMesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Opaque)) != 0u;
		bHasMixedDepthOpaqueMembership |= bDrawsDepth != bDrawsOpaque;
		if (bDrawsOpaque)
		{
			const lilToon::Renderer::Internal::FlilToonOpaqueDepthPrepassDecision PrepassDecision =
				lilToon::Renderer::Internal::Resolve_lilToonOpaqueDepthPrepassDecision(
					*ResolvedMesh.Mesh.RenderParameters,
					Descriptor);
			bRequiresSinglePassSemantics |=
				!PrepassDecision.bPreservesForwardSemantics ||
				!PrepassDecision.bCompatibleWithNearDepthPrepass;
			bHasDepthPrepassCandidate |= PrepassDecision.bCanRejectOverdraw;
			bHasNonCoreDepthPrepassCandidate |=
				PrepassDecision.bCanRejectOverdraw && Descriptor.ShaderTier != ElilToonShaderTier::Core;
		}

		if (ResolvedMesh.BucketMask != 0u)
		{
			Context.PresentBucketMask |= ResolvedMesh.BucketMask;
		}
	}
	Context.ForwardPassSchedule =
		lilToon::Renderer::Internal::BuildlilToonForwardPassSchedule(ForwardOperations);

	if (!Context.HasAnyPass() && !ShouldExportlilToonShadowAttenuation(View))
	{
		return;
	}

	// The additional lights are chosen for the lilToon meshes of every view that shares the primary
	// view of this one, so all of them get the same list: the shadow map backend builds one set of
	// per-light shadow data for the group and addresses it by the index of the light.
	const FViewInfo* PrimaryView = View.GetPrimaryView();
	if (!PrimaryView) PrimaryView = &View;
	TArray<FBoxSphereBounds, TInlineAllocator<16>> LightReceivers;
	TSet<const FPrimitiveSceneProxy*> LightReceiverProxies;
	const auto AddLightReceivers = [&LightReceivers, &LightReceiverProxies](const FlilToonViewRenderContext& Source)
	{
		for (const FlilToonResolvedViewMesh& ResolvedMesh : Source.ResolvedMeshes)
		{
			const FPrimitiveSceneProxy* Proxy = ResolvedMesh.Mesh.PrimitiveSceneProxy;
			bool bKnown = false;
			LightReceiverProxies.Add(Proxy, &bKnown);
			if (!bKnown && !ResolvedMesh.Mesh.Descriptor->bInvisible)
			{
				LightReceivers.Add(Proxy->GetBounds());
			}
		}
	};
	AddLightReceivers(Context);
	for (const FSceneView* FamilyView : View.Family->Views)
	{
		const FViewInfo* Eye = static_cast<const FViewInfo*>(FamilyView);
		const FViewInfo* EyePrimary = Eye->GetPrimaryView() ? Eye->GetPrimaryView() : Eye;
		if (Eye != &View && EyePrimary == PrimaryView)
		{
			AddLightReceivers(GetlilToonGraphMeshContext(GraphBuilder, *Eye));
		}
	}
	Context.LightParameters = BuildlilToonViewLightParameters(
		View,
		LightReceivers,
		PrimaryView->State ? PrimaryView->State->GetViewKey() : 0u);
	const bool bPromoteCoreToFull =
		Context.LightParameters.AdditionalLightCount > 0u ||
		Context.LightParameters.bWriteDebugOutputs;
	const bool bBenefitsFromDepthPrepass =
		lilToon::Renderer::Internal::ShouldPrefer_lilToonOpaqueDepthPrepassForShaderCost(
			bHasDepthPrepassCandidate,
			bHasNonCoreDepthPrepassCandidate,
			bPromoteCoreToFull);
	const lilToon::Renderer::Internal::FlilToonQueueOrderedOpaqueDepthDecision QueueDepthDecision =
		lilToon::Renderer::Internal::ResolveQueueOrderedOpaqueDepthDecision(
			Context.ForwardPassSchedule.bRequiresQueueLocalOpaqueDepth,
			Context.HasBucket(ElilToonViewPassBucket::Opaque),
			Context.HasBucket(ElilToonViewPassBucket::FakeShadow));
	if (QueueDepthDecision.bWriteOpaqueDepthInQueueLocalBase)
	{
		Context.bQueueOrderedOpaqueDepthIntoBase = true;
		Context.bUsesDedicatedFakeShadowReceiverDepth =
			QueueDepthDecision.bNeedsDedicatedFakeShadowReceiverDepth;
		const uint16 OpaqueBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Opaque);
		const uint16 DepthBit = GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Depth);
		const uint16 FakeShadowReceiverDepthBit =
			GetlilToonViewPassBucketBit(ElilToonViewPassBucket::FakeShadowReceiverDepth);
		Context.PresentBucketMask = 0u;
		for (FlilToonResolvedViewMesh& ResolvedMesh : Context.ResolvedMeshes)
		{
			if (Context.bUsesDedicatedFakeShadowReceiverDepth &&
				(ResolvedMesh.BucketMask & DepthBit) != 0u)
			{
				// Preserve the complete receiver set for early Surface FakeShadow,
				// but keep it off the queue-local forward depth target.
				ResolvedMesh.BucketMask |= FakeShadowReceiverDepthBit;
			}
			if ((ResolvedMesh.BucketMask & OpaqueBit) != 0u)
			{
				// The dedicated depth pass is bucket-major and would let a later
				// Unity queue occlude an earlier material's Outline. Execute the
				// authored depth/stencil operation once in that material's Base.
				ResolvedMesh.BucketMask &= ~DepthBit;
			}
			Context.PresentBucketMask |= ResolvedMesh.BucketMask;
		}
	}
	else
	{
		Context.bFuseOpaqueDepthIntoBase = lilToon::Renderer::Internal::ShouldFuselilToonOpaqueDepth(
			Context.HasBucket(ElilToonViewPassBucket::Depth),
			Context.HasBucket(ElilToonViewPassBucket::Opaque),
			Context.HasBucket(ElilToonViewPassBucket::FakeShadow),
			bHasMixedDepthOpaqueMembership,
			bRequiresSinglePassSemantics,
			bBenefitsFromDepthPrepass);
	}

	Context.ShadowBackend = ResolvelilToonSceneShadowBackendDecision(
		View,
		Context.LightParameters,
		Context.HasBucket(ElilToonViewPassBucket::RayTracedSoftReceiver));
	// Only the shadow map backend traces local lights, and it binds the ray tracing scene for them.
	// A view it does not run in (dynamic shadows hidden, a reference shadow) keeps its usual shaders.
	Context.LightParameters.bTraceLocalShadows &=
		Context.ShadowBackend.ActiveBackend == ElilToonSceneShadowMode::ShadowMap;
}

}

const FlilToonViewRenderContext* CreatelilToonViewRenderContext(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View)
{
	FlilToonViewRenderContext& Context = GetlilToonGraphMeshContext(GraphBuilder, View);
	if (!Context.bPrepared)
	{
		BuildlilToonViewRenderContext(GraphBuilder, View, Context);
		Context.bPrepared = true;
	}
	return Context.HasAnyPass() || ShouldExportlilToonShadowAttenuation(View) ? &Context : nullptr;
}

const FlilToonSceneShadowBackendDecision& GetlilToonSceneShadowBackendDecision(
	const FlilToonViewRenderContext& Context)
{
	return Context.ShadowBackend;
}

bool NeedslilToonGemCoverageResource(const FlilToonViewRenderContext& Context)
{
	return Context.ResolvedMeshes.ContainsByPredicate([](const FlilToonResolvedViewMesh& Mesh)
	{
		return (Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::Gem ||
			Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::Refraction ||
			Mesh.Mesh.Descriptor->BlendMode == ElilToonBlendMode::RefractionBlur) &&
			(Mesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Transparent)) != 0u;
	});
}

bool NeedslilToonSceneShadowDepthResource(const FlilToonViewRenderContext& Context)
{
	return Context.ShadowBackend.ActiveBackend == ElilToonSceneShadowMode::ScreenSpace &&
		Context.HasBucket(ElilToonViewPassBucket::SceneShadowDepth);
}

bool NeedslilToonFakeShadowReceiverDepthResource(const FlilToonViewRenderContext& Context)
{
	return Context.bUsesDedicatedFakeShadowReceiverDepth &&
		Context.HasBucket(ElilToonViewPassBucket::FakeShadowReceiverDepth);
}

bool NeedslilToonReceiverPrepassResources(const FlilToonViewRenderContext& Context)
{
	return (Context.ShadowBackend.ActiveBackend == ElilToonSceneShadowMode::RayTracedSoft &&
			Context.HasBucket(ElilToonViewPassBucket::RayTracedSoftReceiver)) ||
		Context.HasBucket(ElilToonViewPassBucket::AmbientOcclusionNormal);
}
