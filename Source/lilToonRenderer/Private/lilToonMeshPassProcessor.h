#pragma once
#include "lilToonTemporal.h"

#include "lilToonShadowAttenuation.h"

#include "MeshPassProcessor.h"
#include "lilToonReferenceEnvironment.h"
#include "LightComponentId.h"
#include "lilToonShadowMap.h"
#include "RHIResources.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialRenderParameters.h"
#include "lilToonReflectionCaptures.h"

class FRHITexture;
class FLightSceneProxy;
class FViewInfo;
class IlilToonSceneProxy;
class FlilToonRendererCompiledMaterial;

struct FlilToonResolvedMeshBatch
{
	const FMeshBatch* MeshBatch = nullptr;
	const FPrimitiveSceneProxy* PrimitiveSceneProxy = nullptr;
	const IlilToonSceneProxy* SceneProxy = nullptr;
	const FlilToonCompiledMaterialDescriptor* Descriptor = nullptr;
	const FlilToonRendererCompiledMaterial* CompiledMaterial = nullptr;
	const FlilToonMaterialRenderParameters* RenderParameters = nullptr;

	explicit operator bool() const
	{
		return MeshBatch && SceneProxy && Descriptor && CompiledMaterial && RenderParameters;
	}
};

bool ResolvelilToonMeshBatch(
	const FMeshBatch& MeshBatch,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	FlilToonResolvedMeshBatch& OutResolvedMesh);

/** Resolves the Unity-style render queue used by imported material ordering. */
int32 GetlilToonEffectiveUnityRenderQueueForSort(
	const FlilToonMaterialRenderParameters& RenderParameters,
	ElilToonMaterialRole MaterialRole = ElilToonMaterialRole::Surface);

/** Whether the legacy translucent draw-command key contains the Unity render queue. */
bool DoeslilToonTransparentSortKeyIncludeUnityRenderQueue(
	const FlilToonMaterialRenderParameters& RenderParameters);

struct FlilToonBaseDepthStencilStateParameters
{
	bool bWriteDepth = false;
	ECompareFunction DepthCompare = CF_DepthNearOrEqual;
	FlilToonStencilRenderParameters Stencil;
};

FlilToonBaseDepthStencilStateParameters ResolvelilToonBaseDepthStencilStateParameters(
	const FlilToonMaterialRenderParameters& RenderParameters,
	bool bDrawTransparentPass,
	bool bDrawTransparentPrePass,
	bool bDrawOverlayPass,
	bool bWriteOpaqueDepth);

struct FlilToonGemPointLight
{
	FLightComponentId Id;
	FVector4f PositionAndInvRadius;
	FVector4f Color;
	uint32 ChannelMask = 1u;
};

/**
 * Depth-only draws into the early scene depth candidate, by the Depth processor and, for
 * outlines, by the Outline processor. That target's stencil belongs to the early passes: the
 * material's own stencil and depth test are not applied.
 */
enum class ElilToonEarlySceneDepthDraw : uint8
{
	None,
	/** Writes the nearest occluder depth. */
	Occluder,
	/** As Occluder, and marks the sample so stencil-reading occluders stay out of it. */
	MarkingOccluder,
	/** As Occluder, only on samples without a marking occluder. */
	UnmarkedOccluder,
	/** Writes no depth; marks samples at or in front of the occluder depth for clearing. */
	Hazard,
};

struct FlilToonViewLightParameters
{
	ElilToonEarlySceneDepthDraw EarlySceneDepthDraw = ElilToonEarlySceneDepthDraw::None;
	/**
	 * The Depth, Outline and Fur processors draw the receive mask of the ambient occlusion: the material's receive
	 * strength, where the draw's depth equals the depth target's. Nothing writes depth or stencil.
	 */
	bool bAmbientOcclusionReceiveMask = false;
	/**
	 * The receiver prepass draws a mesh for its normal only (cavity of the ambient occlusion): it marks no lighting
	 * channel, so the ray traced scene shadow traces nothing for it.
	 */
	bool bReceiverNormalOnly = false;
	FlilToonReferenceEnvironmentSettings ReferenceEnvironment;
	FRHITexture* ReferenceShadowAtlasRHI = nullptr;
	FVector4f ReferenceShadowControls = FVector4f(0,0,0,0);
	FMatrix44f ReferenceShadowMatrix = FMatrix44f::Identity;
	bool bReferenceShadowCaster = false;
	bool bReferenceShadowDither = false;
	/** The reference caster view mirrors its rows (see AddlilToonReferenceShadowPass): cull the opposite faces. */
	bool bReferenceShadowMirrored = false;
	bool bRefractionBlurFirst = false;
	uint32 RasterSampleCount = 1u;
	bool bHasMainLight = false;
	/** True only for an actual scene directional light, never for the material-light fallback. */
	bool bHasSceneMainLight = false;
	const FLightSceneProxy* MainSceneLight = nullptr;
	TArray<const FLightSceneProxy*> AdditionalSceneLights;
	TUniformBufferRef<FlilToonTemporalUniform> TemporalUniform;
	bool bTemporalVelocity2D = false;
	/** 0: auxiliary depth; 1: hardware Equal against existing depth; 2: existing MSAA sample-zero shader test. */
	int32 TemporalDepthMode = 0;
	FRHITexture* TemporalVisibleDepth = nullptr;
	TUniformBufferRef<FlilToonAttenuationExportUniform> AttenuationExportUniform;
	FRHIUniformBuffer* AttenuationOutputUniform = nullptr;
	FRHITexture* AttenuationExportDepth = nullptr;
	FRHITexture* AttenuationExportSceneDepth = nullptr;
	bool bAttenuationExportMSAA = false;
	bool bAttenuationExportSceneMSAA = false;
	TUniformBufferRef<FlilToonShadowMapUniform> ShadowMapUniformBuffer;
	bool bShadowMapCaster = false;
	float ShadowMapRasterSlopeBias = 1.0f;
	float ShadowMapRasterConstantBias = 1.0f;
	FVector4f ShadowMapCasterControls = FVector4f(0,0,0,0);
	FVector4f ShadowMapLightPosition = FVector4f(0,0,0,0);
	bool bMainLightCastsRayTracedShadow = false;
	/** The scene main light casts the ScreenSpace / InlineRayTracing scene shadow (Cast Shadows, Cast Dynamic Shadows, show flag). */
	bool bMainLightCastsSceneShadow = false;
	FVector3f MainLightDirection = FVector3f::ZeroVector;
	/** sin(half source angle) multiplied by Shadow Source Angle Factor. */
	float MainLightAngularRadius = 0.0f;
	FVector3f MainLightColor = FVector3f::ZeroVector;
	/** HDRP combines every eligible directional, independently of the pixel-light budget. */
	FVector3f HDRPDirectionalColor[8] = {};
	FVector3f HDRPDirectionalDirection[8] = {};
	bool bHasHDRPDirectional[8] = {};
	ElilToonRenderPipeline RenderPipeline = ElilToonRenderPipeline::BuiltIn;
	float ReferenceIlluminanceLux = 3.14f;
	float CameraExposure = 1.0f;
	FUniformBufferRHIRef PipelineOutputUniformBuffer;
	FVector4f PipelineFilmShape = FVector4f(0,0,0,0);
	float PipelineFilmWhiteClip = 0.0f;
	/** Prefiltered scene sky used by both regular reflection and Gem. */
	const FTexture* ReflectionEnvironmentTexture = nullptr;
	/** Local Reflection Captures composited in front of the sky; shared by every pass of the view. */
	TSharedPtr<const FlilToonViewReflectionCaptures, ESPMode::ThreadSafe> ReflectionCaptures;
	FVector4f GemSkyLightParameters = FVector4f(1, 0, 2, 0);
	FVector4f GemSkyLightColor = FVector4f(0, 0, 0, 1);
	FUniformBufferRHIRef EnvironmentUniformBuffer;
	float EnvironmentSHBoost = 1.0f;
	float EnvironmentDirectStrength = 1.0f;
	float EnvironmentIndirectStrength = 1.0f;
	uint32 MainLightChannelMask = 0x1u;
	uint32 DebugView = 0u;
	bool bWriteDebugOutputs = false;
	bool bUseInlineRayTracingSceneShadow = false;
	/**
	 * The shadow map backend traces the ray tracing scene for a local light of this view: one MegaLights
	 * ray traces, for which the engine renders no shadow map. Base and Outline then take their inline
	 * ray query permutation, as the inline ray tracing backend does. Passes whose permutations exclude
	 * it clear this and read those lights as unshadowed.
	 */
	bool bTraceLocalShadows = false;
	FVector4f SceneShadowControls = FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
	/**
	 * X=requested backend, Y=active backend, Z=receiver primitive lighting channels
	 * (set per draw), W=main light lighting channels when it casts the ScreenSpace /
	 * InlineRayTracing scene shadow, else 0.
	 */
	FVector4f SceneShadowBackendControls = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	FVector4f SceneColorUVFromSvPosition = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	FVector4f SceneDepthUVFromViewportUV = FVector4f(1.0f, 1.0f, 0.0f, 0.0f);
	FVector4f SceneShadowUVFromViewportUV = FVector4f(1.0f, 1.0f, 0.0f, 0.0f);
	FRHITexture* SceneColorTextureRHI = nullptr;
	FRHITexture* SceneDepthTextureRHI = nullptr;
	FRHITexture* SceneShadowRawTextureRHI = nullptr;
	FRHITexture* SceneShadowFilteredTextureRHI = nullptr;
	FRHITexture* SceneShadowEngineSpotTextureRHI = nullptr;
	FRHITexture* SceneShadowEngineCubeTextureRHI = nullptr;
	FShaderResourceViewRHIRef RayTracingSceneRHI;
	TArray<FlilToonGemPointLight> GemPointLights;
	uint32 AdditionalLightCount = 0u;
	TUniformBufferRef<FlilToonAdditionalLightRenderParameters> AdditionalLightsUniformBuffer;
	TUniformBufferRef<FlilToonFurTouchRenderParameters> FurTouchUniformBuffer;
};

class FlilToonDepthMeshProcessor : public FMeshPassProcessor
{
public:
	FlilToonDepthMeshProcessor(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FSceneView* ViewIfDynamicMeshCommand,
		const FMeshPassProcessorRenderState& InPassDrawRenderState,
		const FlilToonViewLightParameters& InViewLightParameters,
		bool bInDrawSceneShadowCasters,
		bool bInWriteShadowReceiverData,
		FMeshPassDrawListContext* DrawListContext);

	virtual void AddMeshBatch(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId = -1) override;
	void AddResolvedMeshBatch(
		const FlilToonResolvedMeshBatch& ResolvedMesh,
		uint64 BatchElementMask,
		int32 StaticMeshId = -1);

private:
	bool Process(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonCompiledMaterialDescriptor& Descriptor,
		const FlilToonRendererCompiledMaterial& CompiledMaterial);

	FMeshPassProcessorRenderState PassDrawRenderState;
	const FlilToonViewLightParameters& ViewLightParameters;
	const FMaterialRenderProxy* DefaultMaterialRenderProxy = nullptr;
	const FMaterial* DefaultMaterial = nullptr;
	bool bDrawSceneShadowCasters = false;
	bool bWriteShadowReceiverData = false;
};

class FlilToonBaseMeshProcessor : public FMeshPassProcessor
{
public:
	FlilToonBaseMeshProcessor(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FSceneView* ViewIfDynamicMeshCommand,
		const FMeshPassProcessorRenderState& InPassDrawRenderState,
		const FlilToonViewLightParameters& InViewLightParameters,
		bool bInDrawTransparentPass,
		bool bInDrawTransparentPrePass,
		bool bInDrawOverlayPass,
		bool bInWriteOpaqueDepth,
		FMeshPassDrawListContext* DrawListContext);

	virtual void AddMeshBatch(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId = -1) override;
	void AddResolvedMeshBatch(
		const FlilToonResolvedMeshBatch& ResolvedMesh,
		uint64 BatchElementMask,
		int32 StaticMeshId = -1);

private:
	bool Process(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId,
		const IlilToonSceneProxy& SceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonCompiledMaterialDescriptor& Descriptor,
		const FlilToonRendererCompiledMaterial& CompiledMaterial);

	FMeshPassProcessorRenderState PassDrawRenderState;
	const FMaterialRenderProxy* DefaultMaterialRenderProxy = nullptr;
	const FMaterial* DefaultMaterial = nullptr;
	const FlilToonViewLightParameters& ViewLightParameters;
	bool bDrawTransparentPass = false;
	bool bDrawTransparentPrePass = false;
	bool bDrawOverlayPass = false;
	bool bWriteOpaqueDepth = false;
};

class FlilToonFakeShadowMeshProcessor : public FMeshPassProcessor
{
public:
	FlilToonFakeShadowMeshProcessor(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FSceneView* ViewIfDynamicMeshCommand,
		const FMeshPassProcessorRenderState& InPassDrawRenderState,
		const FlilToonViewLightParameters& InViewLightParameters,
		FMeshPassDrawListContext* DrawListContext);

	virtual void AddMeshBatch(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId = -1) override;
	void AddResolvedMeshBatch(
		const FlilToonResolvedMeshBatch& ResolvedMesh,
		uint64 BatchElementMask,
		int32 StaticMeshId = -1);

private:
	bool Process(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonRendererCompiledMaterial& CompiledMaterial,
		ElilToonMaterialRole MaterialRole);

	FMeshPassProcessorRenderState PassDrawRenderState;
	const FMaterialRenderProxy* DefaultMaterialRenderProxy = nullptr;
	const FMaterial* DefaultMaterial = nullptr;
	const FlilToonViewLightParameters& ViewLightParameters;
};

class FlilToonFurMeshProcessor : public FMeshPassProcessor
{
public:
	FlilToonFurMeshProcessor(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FSceneView* ViewIfDynamicMeshCommand,
		const FMeshPassProcessorRenderState& InPassDrawRenderState,
		const FlilToonViewLightParameters& InViewLightParameters,
		bool bInPrePass,
		FMeshPassDrawListContext* DrawListContext);

	virtual void AddMeshBatch(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId = -1) override;
	void AddResolvedMeshBatch(
		const FlilToonResolvedMeshBatch& ResolvedMesh,
		uint64 BatchElementMask,
		int32 StaticMeshId = -1);

private:
	bool Process(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId,
		const IlilToonSceneProxy& SceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonRendererCompiledMaterial& CompiledMaterial);

	FMeshPassProcessorRenderState PassDrawRenderState;
	const FMaterialRenderProxy* DefaultMaterialRenderProxy = nullptr;
	const FMaterial* DefaultMaterial = nullptr;
	const FlilToonViewLightParameters& ViewLightParameters;
	bool bPrePass = false;
};

class FlilToonOutlineMeshProcessor : public FMeshPassProcessor
{
public:
	FlilToonOutlineMeshProcessor(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FSceneView* ViewIfDynamicMeshCommand,
		const FMeshPassProcessorRenderState& InPassDrawRenderState,
		const FlilToonViewLightParameters& InViewLightParameters,
		FMeshPassDrawListContext* DrawListContext);

	virtual void AddMeshBatch(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId = -1) override;
	void AddResolvedMeshBatch(
		const FlilToonResolvedMeshBatch& ResolvedMesh,
		uint64 BatchElementMask,
		int32 StaticMeshId = -1);

private:
	bool Process(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		int32 StaticMeshId,
		const IlilToonSceneProxy& SceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonCompiledMaterialDescriptor& Descriptor,
		const FlilToonRendererCompiledMaterial& CompiledMaterial);

	FMeshPassProcessorRenderState PassDrawRenderState;
	const FMaterialRenderProxy* DefaultMaterialRenderProxy = nullptr;
	const FMaterial* DefaultMaterial = nullptr;
	const FlilToonViewLightParameters& ViewLightParameters;
};
