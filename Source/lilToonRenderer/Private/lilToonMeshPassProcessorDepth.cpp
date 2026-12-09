#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonDepthShaders.h"
#include "lilToonBaseShaders.h"
#include "lilToonRasterizerDrawListContext.h"
#include "lilToonEarlySceneDepth.h"

void SetlilToonEarlySceneDepthDrawState(
	FMeshPassProcessorRenderState& DrawRenderState,
	const ElilToonEarlySceneDepthDraw Draw)
{
	using namespace lilToon::Renderer::Internal;
	switch (Draw)
	{
	case ElilToonEarlySceneDepthDraw::MarkingOccluder:
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<
			true, CF_DepthNearOrEqual,
			true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
			true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
			0xff, EarlySceneDepthOccluderStencilBit>::GetRHI());
		DrawRenderState.SetStencilRef(EarlySceneDepthOccluderStencilBit);
		break;
	case ElilToonEarlySceneDepthDraw::UnmarkedOccluder:
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<
			true, CF_DepthNearOrEqual,
			true, CF_Equal, SO_Keep, SO_Keep, SO_Keep,
			true, CF_Equal, SO_Keep, SO_Keep, SO_Keep,
			EarlySceneDepthOccluderStencilBit, 0x00>::GetRHI());
		DrawRenderState.SetStencilRef(0);
		break;
	case ElilToonEarlySceneDepthDraw::Hazard:
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<
			false, CF_DepthNearOrEqual,
			true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
			true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
			0xff, EarlySceneDepthClearStencilBit>::GetRHI());
		DrawRenderState.SetStencilRef(EarlySceneDepthClearStencilBit);
		break;
	default:
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
		DrawRenderState.SetStencilRef(0);
		break;
	}
}

FExclusiveDepthStencil GetlilToonEarlySceneDepthDrawAccess(const ElilToonEarlySceneDepthDraw Draw)
{
	switch (Draw)
	{
	case ElilToonEarlySceneDepthDraw::MarkingOccluder:
		return FExclusiveDepthStencil::DepthWrite_StencilWrite;
	case ElilToonEarlySceneDepthDraw::UnmarkedOccluder:
		return FExclusiveDepthStencil::DepthWrite_StencilRead;
	case ElilToonEarlySceneDepthDraw::Hazard:
		return FExclusiveDepthStencil::DepthRead_StencilWrite;
	default:
		return FExclusiveDepthStencil::DepthWrite_StencilNop;
	}
}

FlilToonDepthMeshProcessor::FlilToonDepthMeshProcessor(
	const FScene* Scene,
	ERHIFeatureLevel::Type FeatureLevel,
	const FSceneView* ViewIfDynamicMeshCommand,
	const FMeshPassProcessorRenderState& InPassDrawRenderState,
	const FlilToonViewLightParameters& InViewLightParameters,
	bool bInDrawSceneShadowCasters,
	bool bInWriteShadowReceiverData,
	FMeshPassDrawListContext* DrawListContext)
	: FMeshPassProcessor(GlilToonMeshPassPSOCollectorName, Scene, FeatureLevel, ViewIfDynamicMeshCommand, DrawListContext)
	, PassDrawRenderState(InPassDrawRenderState)
	, ViewLightParameters(InViewLightParameters)
	, bDrawSceneShadowCasters(bInDrawSceneShadowCasters)
	, bWriteShadowReceiverData(bInWriteShadowReceiverData)
{
	GetlilToonDefaultSurfaceMaterial(FeatureLevel, DefaultMaterialRenderProxy, DefaultMaterial);
}

void FlilToonDepthMeshProcessor::AddMeshBatch(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId)
{
	FlilToonResolvedMeshBatch ResolvedMesh;
	if (!ResolvelilToonMeshBatch(MeshBatch, PrimitiveSceneProxy, ResolvedMesh))
	{
		return;
	}

	const bool bShouldDraw = bDrawSceneShadowCasters
		? ResolvedMesh.SceneProxy->CastslilToonSceneShadow() &&
			ShouldDrawlilToonSceneShadowDepth(*ResolvedMesh.Descriptor)
		: bWriteShadowReceiverData
			? ResolvedMesh.SceneProxy->ReceiveslilToonSceneShadow() &&
				ShouldDrawlilToonRayTracedSoftReceiver(*ResolvedMesh.Descriptor)
			: ShouldDrawlilToonDepth(*ResolvedMesh.Descriptor);
	if (bShouldDraw)
	{
		AddResolvedMeshBatch(ResolvedMesh, BatchElementMask, StaticMeshId);
	}
}

void FlilToonDepthMeshProcessor::AddResolvedMeshBatch(
	const FlilToonResolvedMeshBatch& ResolvedMesh,
	const uint64 BatchElementMask,
	const int32 StaticMeshId)
{
	if (!ResolvedMesh ||
		!DefaultMaterialRenderProxy ||
		!DefaultMaterial)
	{
		return;
	}

	Process(
		*ResolvedMesh.MeshBatch,
		BatchElementMask,
		ResolvedMesh.PrimitiveSceneProxy,
		StaticMeshId,
		*DefaultMaterialRenderProxy,
		*DefaultMaterial,
		*ResolvedMesh.Descriptor,
		*ResolvedMesh.CompiledMaterial);
}

bool FlilToonDepthMeshProcessor::Process(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId,
	const FMaterialRenderProxy& MaterialRenderProxy,
	const FMaterial& Material,
	const FlilToonCompiledMaterialDescriptor& Descriptor,
	const FlilToonRendererCompiledMaterial& CompiledMaterial)
{
	const FlilToonMaterialRenderParameters& RenderParameters = CompiledMaterial.GetRenderParameters();
	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;
	if (!VertexFactory)
	{
		return false;
	}

	FlilToonMeshShaderElementData ShaderElementData;
	ShaderElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);
	InitializelilToonPrimitiveData(ShaderElementData, PrimitiveSceneProxy);
	ShaderElementData.SetCompiledMaterial(CompiledMaterial);
	ShaderElementData.ShadowMapUniformBuffer = ViewLightParameters.ShadowMapUniformBuffer;
	ShaderElementData.ShadowMapCasterControls = ViewLightParameters.ShadowMapCasterControls;
	ShaderElementData.ShadowMapLightPosition = ViewLightParameters.ShadowMapLightPosition;
	ShaderElementData.ShadowMapLightPosition.W = Descriptor.ShaderProfile == ElilToonShaderProfile::Lite ? 1.0f : 0.0f;
	ShaderElementData.ReferenceShadowProjection = ViewLightParameters.bReferenceShadowCaster ? (ViewLightParameters.bReferenceShadowDither ? 1.0f : 0.0f) : -1.0f;
	ShaderElementData.ReceiverLightingChannelMask = ViewLightParameters.bReceiverNormalOnly
		? 0x0u
		: PrimitiveSceneProxy
			? (PrimitiveSceneProxy->GetLightingChannelMask() & 0x7u)
			: 0x1u;
	if (bDrawSceneShadowCasters)
	{
		ApplylilToonViewMainLight(
			ShaderElementData,
			ViewLightParameters,
			ShaderElementData.ReceiverLightingChannelMask,
			true);
	}

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	ERasterizerCullMode MeshCullMode = ApplylilToonReverseCullMode(
		GetlilToonCullMode(GetlilToonCullMode(RenderParameters)),
		OverrideSettings);
	if (ViewLightParameters.bReferenceShadowMirrored) MeshCullMode = FMeshPassProcessor::InverseCullMode(MeshCullMode);
	FMeshPassProcessorRenderState DrawRenderState = PassDrawRenderState;
	if (bWriteShadowReceiverData)
	{
		// The receiver pass binds its depth target with StencilNop. Do not carry
		// material stencil state into that pass, even when the authored material
		// enables stencil testing or writes.
		SetlilToonDepthStencilState(
			DrawRenderState,
			true,
			CF_DepthNearOrEqual,
			FlilToonStencilRenderParameters());
	}
	else if (bDrawSceneShadowCasters)
	{
		// A shadow map has no stencil: as in BRP, a material's stencil comparison never removes its caster.
		SetlilToonDepthStencilState(
			DrawRenderState,
			true,
			CF_DepthNearOrEqual,
			ViewLightParameters.bShadowMapCaster ? FlilToonStencilRenderParameters() : RenderParameters.Stencil);
	}
	else if (ViewLightParameters.EarlySceneDepthDraw != ElilToonEarlySceneDepthDraw::None)
	{
		SetlilToonEarlySceneDepthDrawState(DrawRenderState, ViewLightParameters.EarlySceneDepthDraw);
	}
	else
	{
		SetlilToonDepthStencilState(
			DrawRenderState,
			GetlilToonZWrite(RenderParameters),
			GetlilToonCompareFunction(GetlilToonZTest(RenderParameters)),
			ViewLightParameters.bShadowMapCaster ? FlilToonStencilRenderParameters() : RenderParameters.Stencil);
	}

	if (!DrawListContext) return false;
	FlilToonRasterizerDrawListContext RasterizerContext(*DrawListContext,
		ViewLightParameters.bReferenceShadowCaster ? ViewLightParameters.ShadowMapRasterSlopeBias : RenderParameters.Shader.RenderStateControls3.X,
		ViewLightParameters.bReferenceShadowCaster ? ViewLightParameters.ShadowMapRasterConstantBias : RenderParameters.Shader.RenderStateControls3.Y, true);
	TGuardValue<FMeshPassDrawListContext*> RasterizerGuard(DrawListContext,
		bDrawSceneShadowCasters && (Descriptor.BlendMode == ElilToonBlendMode::Gem || ViewLightParameters.bShadowMapCaster) ? DrawListContext : &RasterizerContext);

	if (ViewLightParameters.bAmbientOcclusionReceiveMask)
	{
		// The surface that owns the depth of a sample writes its receive strength there. This vertex stage places a
		// vertex where the passes that write the surface's depth place it, and the rasterizer bias above is theirs.
		// Both faces are drawn, because those passes do not all cull the same ones.
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
		DrawRenderState.SetStencilRef(0);
		TMeshProcessorShaders<FlilToonDepthVS, FlilToonAmbientOcclusionReceivePS, FlilToonDepthGS> MaskPassShaders;
		const bool bUseTessellation = Descriptor.bUsesTessellation &&
			lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
		if (!GetlilToonAmbientOcclusionReceivePassShaders(
			Material,
			VertexFactory->GetType(),
			bUseTessellation,
			MaskPassShaders.VertexShader,
			MaskPassShaders.GeometryShader,
			MaskPassShaders.PixelShader))
		{
			return false;
		}
		BuildMeshDrawCommands(
			MeshBatch,
			BatchElementMask,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			DrawRenderState,
			MaskPassShaders,
			MeshFillMode,
			CM_None,
			CalculateMeshStaticSortKey(MaskPassShaders.VertexShader, MaskPassShaders.PixelShader),
			EMeshPassFeatures::Default,
			ShaderElementData);
		return true;
	}

	if (bWriteShadowReceiverData)
	{
		TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> ReceiverPassShaders;
		const bool bUseTessellation = Descriptor.bUsesTessellation &&
			lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
		if (!GetlilToonRayTracedSoftReceiverPassShaders(
			Material,
			VertexFactory->GetType(),
			bUseTessellation,
			ReceiverPassShaders.VertexShader,
			ReceiverPassShaders.GeometryShader,
			ReceiverPassShaders.PixelShader))
		{
			return false;
		}

		const FMeshDrawCommandSortKey ReceiverSortKey = CalculateMeshStaticSortKey(
			ReceiverPassShaders.VertexShader,
			ReceiverPassShaders.PixelShader);
		BuildMeshDrawCommands(
			MeshBatch,
			BatchElementMask,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			DrawRenderState,
			ReceiverPassShaders,
			MeshFillMode,
			MeshCullMode,
			ReceiverSortKey,
			EMeshPassFeatures::Default,
			ShaderElementData);
		return true;
	}

	if (bDrawSceneShadowCasters && (Descriptor.BlendMode == ElilToonBlendMode::Gem || ViewLightParameters.bShadowMapCaster))
	{
		// The source caster fixes Offset 1, 1 independently of the color pass.
		// Reference light-space shadows use the actual slope-scaled raster bias.
		// Keep the existing screen-space backend unchanged.
		const bool bReferenceCaster = ViewLightParameters.bReferenceShadowCaster;
		ShaderElementData.DrawOverrides.RenderStateControls3.X = bReferenceCaster ? 0.0f : 1.0f;
		ShaderElementData.DrawOverrides.RenderStateControls3.Y = bReferenceCaster ? 0.0f : 1.0f;
		TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> ReceiverPassShaders;
		const bool bUseTessellation = Descriptor.bUsesTessellation &&
			lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
		if (!GetlilToonGemShadowPassShaders(
			Material,
			VertexFactory->GetType(),
			bUseTessellation,
			true,
			ReceiverPassShaders.VertexShader,
			ReceiverPassShaders.GeometryShader,
			ReceiverPassShaders.PixelShader))
		{
			return false;
		}

		const FMeshDrawCommandSortKey ReceiverSortKey = CalculateMeshStaticSortKey(
			ReceiverPassShaders.VertexShader,
			ReceiverPassShaders.PixelShader);
		if (!DrawListContext) return false;
		FlilToonRasterizerDrawListContext ReferenceDrawListContext(
			*DrawListContext,
			ViewLightParameters.ShadowMapRasterSlopeBias,
			ViewLightParameters.ShadowMapRasterConstantBias,
			true);
		TGuardValue<FMeshPassDrawListContext*> ReferenceContextGuard(
			DrawListContext, bReferenceCaster ? &ReferenceDrawListContext : DrawListContext);
		BuildMeshDrawCommands(
			MeshBatch,
			BatchElementMask,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			DrawRenderState,
			ReceiverPassShaders,
			MeshFillMode,
			MeshCullMode,
			ReceiverSortKey,
			EMeshPassFeatures::Default,
			ShaderElementData);
		return true;
	}

	// The depth prepass and the remaining casters evaluate the same lil_common_frag_alpha.hlsl
	// port as the casters above, layers included; -2 marks the prepass (lil_pass_depthonly.hlsl).
	if (!bDrawSceneShadowCasters)
	{
		ShaderElementData.ReferenceShadowProjection = -2.0f;
	}
	TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> DepthPassShaders;
	const bool bUseTessellation = Descriptor.bUsesTessellation &&
		lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
	// A hazard vetoes wherever its geometry may draw, so its alpha test must not thin the mark:
	// -3 makes the pixel shader keep every fragment (early scene depth).
	if (ViewLightParameters.EarlySceneDepthDraw == ElilToonEarlySceneDepthDraw::Hazard)
	{
		ShaderElementData.ReferenceShadowProjection = -3.0f;
	}
	if (!GetlilToonGemShadowPassShaders(
		Material,
		VertexFactory->GetType(),
		bUseTessellation,
		bDrawSceneShadowCasters,
		DepthPassShaders.VertexShader,
		DepthPassShaders.GeometryShader,
		DepthPassShaders.PixelShader))
	{
		return false;
	}
	const FMeshDrawCommandSortKey SortKey =
		CalculateMeshStaticSortKey(DepthPassShaders.VertexShader, DepthPassShaders.PixelShader);

	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		DepthPassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);

	return true;
}
