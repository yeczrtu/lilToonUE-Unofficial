#pragma once

#include "lilToonMeshShaderBindings.h"

// Shader acquisition and mesh-pass state shared by the private processors.
bool GetlilToonRayTracedSoftReceiverPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bUseTessellation,
	TShaderRef<FlilToonDepthVS>& VertexShader,
	TShaderRef<FlilToonDepthGS>& GeometryShader,
	TShaderRef<FlilToonBasePS>& PixelShader);

// The depth prepass and every scene shadow caster draw lil_pass_shadowcaster_gem.ush
// (the Base PS caster permutation). bSceneShadowCaster selects the caster vertex stage.
bool GetlilToonGemShadowPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bUseTessellation,
	bool bSceneShadowCaster,
	TShaderRef<FlilToonDepthVS>& VertexShader,
	TShaderRef<FlilToonDepthGS>& GeometryShader,
	TShaderRef<FlilToonBasePS>& PixelShader);
// The receive mask of the ambient occlusion: the depth prepass's vertex stage with the receive pixel shader, and that
// pixel shader alone for the Outline and Fur processors, which pair it with their own vertex stages.
bool GetlilToonAmbientOcclusionReceivePassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bUseTessellation,
	TShaderRef<FlilToonDepthVS>& VertexShader,
	TShaderRef<FlilToonDepthGS>& GeometryShader,
	TShaderRef<FlilToonAmbientOcclusionReceivePS>& PixelShader);
bool GetlilToonAmbientOcclusionReceivePixelShader(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	TShaderRef<FlilToonAmbientOcclusionReceivePS>& PixelShader);
bool GetlilToonFakeShadowPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	TShaderRef<FlilToonFakeShadowVS>& VertexShader,
	TShaderRef<FlilToonFakeShadowPS>& PixelShader,
	bool bAttenuationExport = false, bool bAttenuationMSAA = false, bool bAttenuationSceneMSAA = false);
bool GetlilToonFurPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	bool bPrePass,
	bool bZClip,
	TShaderRef<FlilToonFurVS>& VertexShader,
	TShaderRef<FlilToonFurGS>& GeometryShader,
	TShaderRef<FlilToonFurPS>& PixelShader,
	bool bAttenuationExport = false,
	bool bAttenuationMSAA = false,
	bool bAttenuationSceneMSAA = false);
bool GetlilToonBasePassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	ElilToonShaderFamily ShaderFamily,
	ElilToonShaderTier ShaderTier,
	ElilToonShaderProfile ShaderProfile,
	bool bUseInlineRayTracingSceneShadow,
	bool bWriteDebugOutputs,
	bool bFurCutoutBaseAO,
	bool bUseTessellation,
	TShaderRef<FlilToonBaseVS>& VertexShader,
	TShaderRef<FlilToonBaseGS>& GeometryShader,
	TShaderRef<FlilToonBasePS>& PixelShader,
	bool bAttenuationExport = false,
	bool bAttenuationMSAA = false,
	bool bAttenuationSceneMSAA = false,
	bool bTemporal = false,
	bool bTemporalSurfaceDepth = true,
	bool bTemporalVelocity2D = false,
	int32 TemporalDepthMode = 0);
bool GetlilToonOutlinePassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	ElilToonShaderProfile ShaderProfile,
	bool bUseDeleteMeshClip,
	bool bUseInlineRayTracingSceneShadow,
	bool bOpaqueCoverage,
	bool bUseTessellation,
	TShaderRef<FlilToonOutlineVS>& VertexShader,
	TShaderRef<FlilToonOutlineGS>& GeometryShader,
	TShaderRef<FlilToonOutlinePS>& PixelShader,
	bool bAttenuationExport = false,
	bool bAttenuationMSAA = false,
	bool bAttenuationSceneMSAA = false,
	bool bTemporal = false,
	bool bTemporalSurfaceDepth = true,
	bool bTemporalVelocity2D = false,
	int32 TemporalDepthMode = 0);
// The draw of an Opaque material's outline into the early scene depth candidate: the vertex stages of the color pass,
// and the pixel shader permutation that only discards.
bool GetlilToonOutlineEarlySceneDepthPassShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	ElilToonShaderProfile ShaderProfile,
	bool bUseDeleteMeshClip,
	bool bUseTessellation,
	TShaderRef<FlilToonOutlineVS>& VertexShader,
	TShaderRef<FlilToonOutlineGS>& GeometryShader,
	TShaderRef<FlilToonOutlinePS>& PixelShader);
bool GetlilToonDefaultSurfaceMaterial(
	ERHIFeatureLevel::Type FeatureLevel,
	const FMaterialRenderProxy*& OutMaterialRenderProxy,
	const FMaterial*& OutMaterial);
FMeshDrawCommandSortKey CalculatelilToonTransparentSortKey(
	const FSceneView* ViewIfDynamicMeshCommand,
	const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy,
	uint16 MeshIdInPrimitive,
	const FlilToonMaterialRenderParameters& RenderParameters);
bool Is_lilToonTransparentLikeBlendMode(ElilToonBlendMode BlendMode);
bool ShouldDrawlilToonDepth(const FlilToonCompiledMaterialDescriptor& Descriptor);
bool ShouldDrawlilToonSceneShadowDepth(const FlilToonCompiledMaterialDescriptor& Descriptor);
bool ShouldDrawlilToonBase(
	const FlilToonCompiledMaterialDescriptor& Descriptor,
	bool bTransparentPass,
	bool bTransparentPrePass,
	bool bOverlayPass);
bool ShouldDrawlilToonFakeShadow(const FlilToonCompiledMaterialDescriptor& Descriptor);
bool ShouldDrawlilToonFur(const FlilToonCompiledMaterialDescriptor& Descriptor);
bool ShouldDrawlilToonOutline(const FlilToonCompiledMaterialDescriptor& Descriptor);
bool ShouldDrawlilToonRayTracedSoftReceiver(const FlilToonCompiledMaterialDescriptor& Descriptor);
bool CanUselilToonOpaqueCoverageVariant(const FlilToonCompiledMaterialDescriptor& Descriptor);
ERasterizerCullMode GetlilToonCullMode(ElilToonCullMode CullMode);
ERasterizerCullMode ApplylilToonReverseCullMode(
	ERasterizerCullMode CullMode,
	const FMeshPassProcessor::FMeshDrawingPolicyOverrideSettings& OverrideSettings);
ECompareFunction GetlilToonCompareFunction(ElilToonZTest ZTest);
ElilToonCullMode GetlilToonCullMode(const FlilToonMaterialRenderParameters& RenderParameters);
ElilToonBlendMode GetlilToonBlendMode(const FlilToonMaterialRenderParameters& RenderParameters);
bool GetlilToonZWrite(const FlilToonMaterialRenderParameters& RenderParameters);
ElilToonZTest GetlilToonZTest(const FlilToonMaterialRenderParameters& RenderParameters);
ElilToonCullMode GetlilToonOutlineCullMode(const FlilToonMaterialRenderParameters& RenderParameters);
bool GetlilToonOutlineZWrite(const FlilToonMaterialRenderParameters& RenderParameters);
ElilToonZTest GetlilToonOutlineZTest(const FlilToonMaterialRenderParameters& RenderParameters);
ElilToonCullMode GetlilToonFurCullMode(const FlilToonMaterialRenderParameters& RenderParameters);
bool GetlilToonFurZWrite(const FlilToonMaterialRenderParameters& RenderParameters);
ElilToonZTest GetlilToonFurZTest(const FlilToonMaterialRenderParameters& RenderParameters);
void SetlilToonDepthStencilState(
	FMeshPassProcessorRenderState& DrawRenderState,
	bool bWriteDepth,
	ECompareFunction CompareFunction,
	const FlilToonStencilRenderParameters& Stencil);
/** Depth/stencil state and target access of one early scene depth candidate draw. */
void SetlilToonEarlySceneDepthDrawState(
	FMeshPassProcessorRenderState& DrawRenderState,
	ElilToonEarlySceneDepthDraw Draw);
FExclusiveDepthStencil GetlilToonEarlySceneDepthDrawAccess(ElilToonEarlySceneDepthDraw Draw);
FRHIBlendState* GetlilToonOpaqueBlendState(
	uint8 ColorMask,
	bool bUseAlphaToCoverage,
	bool bExpandedDebugLayout);
FRHIBlendState* GetlilToonBlendState(
	uint8 ColorMask,
	bool bUseAlphaToCoverage,
	const FlilToonBlendRenderParameters& Blend,
	bool bWriteAuxiliaryTargets,
	bool bExpandedDebugLayout = false,
	bool bWritesBackgroundCoverage = false);
FRHIBlendState* GetlilToonGemPreBlendState(bool bAlphaToMask, bool bExpandedDebugLayout);
