#pragma once

#include "lilToonViewRenderContext.h"
#include "lilToonEnvironmentParameters.h"
#include "lilToonEngineShadow.h"
#include "SceneRendering.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "RenderGraphBuilder.h"

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonMeshPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	SHADER_PARAMETER(FVector4f, lilGemSkyLightParameters)
	SHADER_PARAMETER(FVector4f, lilGemSkyLightColor)
	SHADER_PARAMETER_STRUCT_REF(FlilToonShadowMapUniform, ShadowMap)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonVirtualShadowMapSlot, lilVirtualShadowMap)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonEnvironmentShaderParameters, lilToonEnvironment)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilReferenceShadowAtlas)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneColorTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, lilSceneColorSampler)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneDepthTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, lilSceneDepthSampler)
	SHADER_PARAMETER(FVector4f, lilSceneColorUVFromSvPosition)
	SHADER_PARAMETER(FVector4f, lilSceneDepthUVFromViewportUV)
	SHADER_PARAMETER(FVector4f, lilSceneShadowControls)
	SHADER_PARAMETER(FVector4f, lilSceneShadowBackendControls)
	SHADER_PARAMETER(FVector4f, lilSceneShadowUVFromViewportUV)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneShadowRawTexture)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneShadowFilteredTexture)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneShadowEngineSpotTexture)
	SHADER_PARAMETER_RDG_TEXTURE(TextureCube, lilSceneShadowEngineCubeTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, lilSceneShadowSampler)
	SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, lilRayTracingScene)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

namespace lilToon::Renderer::Private
{
FRenderTargetBinding Make_lilToonRenderTargetBinding(const FRDGTextureMSAA& Texture, ERenderTargetLoadAction LoadAction);

FDepthStencilBinding Make_lilToonDepthStencilBinding(
	const FRDGTextureMSAA& Texture,
	ERenderTargetLoadAction LoadAction,
	FExclusiveDepthStencil Access);

FIntRect Get_lilToonPassViewRect(const FViewInfo& View, const FlilToonViewResources& ViewResources);

void AddlilToonDepthPlaneCopyPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FRDGTextureRef SourceDepth,
	FRDGTextureRef DestinationDepth,
	const TCHAR* PassName);

void AddlilToonResetRasterStatePass(FRDGBuilder& GraphBuilder, const FlilToonViewResources& ViewResources);

uint32 GetlilToonDebugViewValue();

void BindlilToonBasePassColorTargets(
	FlilToonMeshPassParameters& PassParameters,
	const FlilToonViewResources& ViewResources);

// True only for UE's own TAA/TSR jitter on a view that lilToon does not
// temporally integrate. Externally requested jitter is always kept.
bool ShouldRemovelilToonProjectionJitter(const FViewInfo& View, bool bTemporalIntegration);

// View uniform buffers for the lilToon targets of a view. Projection jitter is removed
// only where ShouldRemovelilToonProjectionJitter says so.
FViewShaderParameters MakelilToonPassViewShaderParameters(
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources);

void SetuplilToonMeshPassParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FlilToonMeshPassParameters& PassParameters,
	const FlilToonSceneShadowBackendDecision& BackendDecision,
	bool bSampleSceneShadowDepth = false,
	bool bPrepareEnvironment = true,
	// A pass that writes color without the full environment still needs the film LUT.
	bool bNeedFilmLUT = false);

void SetuplilToonSceneShaderBindings(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonMeshPassParameters& PassParameters,
	FlilToonViewLightParameters& ViewLightParameters,
	const bool bAllowRayTracedSoftSceneShadow = true);

/**
 * Receivers: bounds of the lilToon meshes of every view that shares the primary view of View. Local
 * lights that reach none of them are left out. HistoryKey (the primary view key, 0 for none) keeps
 * the choice stable when more lights remain than the budget holds.
 */
FlilToonViewLightParameters BuildlilToonViewLightParameters(
	const FViewInfo& View,
	TConstArrayView<FBoxSphereBounds> Receivers,
	uint32 HistoryKey);

FlilToonSceneShadowBackendDecision ResolvelilToonSceneShadowBackendDecision(
	const FViewInfo& View,
	const FlilToonViewLightParameters& LightParameters,
	const bool bHasRayTracedSoftReceiver);

FlilToonViewRenderContext& GetlilToonGraphMeshContext(FRDGBuilder& GraphBuilder, const FViewInfo& View);

}
