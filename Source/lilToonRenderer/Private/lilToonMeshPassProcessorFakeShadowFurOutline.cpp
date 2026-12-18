#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonDepthShaders.h"
#include "lilToonFakeShadowShaders.h"
#include "lilToonFurShaders.h"
#include "lilToonOutlineShaders.h"
#include "lilToonRenderPassesInternal.h"
#include "lilToonRasterizerDrawListContext.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonFur, Log, All);


FlilToonFakeShadowMeshProcessor::FlilToonFakeShadowMeshProcessor(
	const FScene* Scene,
	ERHIFeatureLevel::Type FeatureLevel,
	const FSceneView* ViewIfDynamicMeshCommand,
	const FMeshPassProcessorRenderState& InPassDrawRenderState,
	const FlilToonViewLightParameters& InViewLightParameters,
	FMeshPassDrawListContext* DrawListContext)
	: FMeshPassProcessor(GlilToonMeshPassPSOCollectorName, Scene, FeatureLevel, ViewIfDynamicMeshCommand, DrawListContext)
	, PassDrawRenderState(InPassDrawRenderState)
	, ViewLightParameters(InViewLightParameters)
{
	GetlilToonDefaultSurfaceMaterial(FeatureLevel, DefaultMaterialRenderProxy, DefaultMaterial);
}

void FlilToonFakeShadowMeshProcessor::AddMeshBatch(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId)
{
	FlilToonResolvedMeshBatch ResolvedMesh;
	if (ResolvelilToonMeshBatch(MeshBatch, PrimitiveSceneProxy, ResolvedMesh) &&
		ShouldDrawlilToonFakeShadow(*ResolvedMesh.Descriptor))
	{
		AddResolvedMeshBatch(ResolvedMesh, BatchElementMask, StaticMeshId);
	}
}

void FlilToonFakeShadowMeshProcessor::AddResolvedMeshBatch(
	const FlilToonResolvedMeshBatch& ResolvedMesh,
	const uint64 BatchElementMask,
	const int32 StaticMeshId)
{
	if (ResolvedMesh &&
		DefaultMaterialRenderProxy &&
		DefaultMaterial)
	{
		Process(
			*ResolvedMesh.MeshBatch,
			BatchElementMask,
			ResolvedMesh.PrimitiveSceneProxy,
			StaticMeshId,
			*DefaultMaterialRenderProxy,
			*DefaultMaterial,
			*ResolvedMesh.CompiledMaterial,
			ResolvedMesh.Descriptor->MaterialRole);
	}
}

bool FlilToonFakeShadowMeshProcessor::Process(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId,
	const FMaterialRenderProxy& MaterialRenderProxy,
	const FMaterial& Material,
	const FlilToonRendererCompiledMaterial& CompiledMaterial,
	const ElilToonMaterialRole MaterialRole)
{
	const FlilToonMaterialRenderParameters& RenderParameters = CompiledMaterial.GetRenderParameters();
	const bool bExport = ViewLightParameters.AttenuationExportUniform.IsValid();
	if (bExport && !lilToon::Renderer::Internal::ShouldFakeShadowWriteDepth(MaterialRole, GetlilToonZWrite(RenderParameters))) return false;
	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;
	if (!VertexFactory)
	{
		return false;
	}

	TMeshProcessorShaders<FlilToonFakeShadowVS, FlilToonFakeShadowPS> FakeShadowPassShaders;
	if (!GetlilToonFakeShadowPassShaders(Material, VertexFactory->GetType(), FakeShadowPassShaders.VertexShader, FakeShadowPassShaders.PixelShader, bExport, ViewLightParameters.bAttenuationExportMSAA, ViewLightParameters.bAttenuationExportSceneMSAA))
	{
		return false;
	}

	FlilToonMeshShaderElementData ShaderElementData;
	ShaderElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);
	InitializelilToonPrimitiveData(ShaderElementData, PrimitiveSceneProxy);
	ShaderElementData.SetCompiledMaterial(CompiledMaterial);
	ShaderElementData.AttenuationExportUniform = ViewLightParameters.AttenuationExportUniform;
	ShaderElementData.AttenuationOutputUniform = ViewLightParameters.AttenuationOutputUniform;
	ShaderElementData.AttenuationExportDepth = ViewLightParameters.AttenuationExportDepth;
	ShaderElementData.AttenuationExportSceneDepth = ViewLightParameters.AttenuationExportSceneDepth;
	const auto& Reference = ViewLightParameters.ReferenceEnvironment;
	ShaderElementData.ReferenceTargetControls = FVector4f(Reference.bEnabled && Reference.bUseBackground ? 1.0f : 0.0f,
		Reference.ColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f, 0, 0);
	const uint32 PrimitiveLightingChannelMask = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 0x1u;
	ApplylilToonViewMainLight(ShaderElementData, ViewLightParameters, PrimitiveLightingChannelMask, true);
	// FakeShadow's displacement uses the BRP light direction independently of
	// the material's directional-light shading strength, as in lilGetLightDirection.
	if (ViewLightParameters.bHasMainLight &&
		(ViewLightParameters.MainLightChannelMask & PrimitiveLightingChannelMask) != 0u)
	{
		ShaderElementData.DrawOverrides.MainDirectLightColor = FVector4f(ViewLightParameters.MainLightColor, 1.0f);
	}
	const uint32 HDRPChannelMask = PrimitiveLightingChannelMask & 0x7u;
	if (ViewLightParameters.bHasHDRPDirectional[HDRPChannelMask])
	{
		ShaderElementData.HDRPDirectionalLightColor = FVector4f(
			ViewLightParameters.HDRPDirectionalColor[HDRPChannelMask], 1.0f);
	}
	ShaderElementData.ShadowMapUniformBuffer = ViewLightParameters.ShadowMapUniformBuffer;
	ShaderElementData.SceneShadowControls = ViewLightParameters.SceneShadowControls;
	ShaderElementData.SceneShadowBackendControls = ViewLightParameters.SceneShadowBackendControls;
	ShaderElementData.SceneShadowBackendControls.Z = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 1;
	ShaderElementData.SceneShadowUVFromViewportUV = ViewLightParameters.SceneShadowUVFromViewportUV;
	ShaderElementData.SceneColorTextureRHI = ViewLightParameters.SceneColorTextureRHI;
	ShaderElementData.SceneDepthTextureRHI = ViewLightParameters.SceneDepthTextureRHI;
	ShaderElementData.SceneShadowRawTextureRHI = ViewLightParameters.SceneShadowRawTextureRHI;
	ShaderElementData.SceneShadowFilteredTextureRHI = ViewLightParameters.SceneShadowFilteredTextureRHI;
	ShaderElementData.SceneShadowEngineSpotTextureRHI = ViewLightParameters.SceneShadowEngineSpotTextureRHI;
	ShaderElementData.SceneShadowEngineCubeTextureRHI = ViewLightParameters.SceneShadowEngineCubeTextureRHI;
	ShaderElementData.RayTracingSceneRHI = ViewLightParameters.RayTracingSceneRHI;

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	const ERasterizerCullMode MeshCullMode = ApplylilToonReverseCullMode(
		GetlilToonCullMode(GetlilToonCullMode(RenderParameters)),
		OverrideSettings);
	FMeshPassProcessorRenderState DrawRenderState = PassDrawRenderState;
	DrawRenderState.SetBlendState(GetlilToonBlendState(
		RenderParameters.ColorMask,
		RenderParameters.bAlphaToMask,
		RenderParameters.Blend,
		false));
	SetlilToonDepthStencilState(
		DrawRenderState,
		lilToon::Renderer::Internal::ShouldFakeShadowWriteDepth(
			MaterialRole,
			GetlilToonZWrite(RenderParameters)),
		GetlilToonCompareFunction(GetlilToonZTest(RenderParameters)),
		RenderParameters.Stencil);
	if (bExport)
	{
		DrawRenderState.SetBlendState(TStaticBlendState<CW_RED>::GetRHI());
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
	}
	const FMeshDrawCommandSortKey SortKey =
		CalculateMeshStaticSortKey(FakeShadowPassShaders.VertexShader, FakeShadowPassShaders.PixelShader);

	if (!DrawListContext) return false;
	FlilToonRasterizerDrawListContext RasterizerContext(*DrawListContext,
		RenderParameters.Shader.RenderStateControls3.X, RenderParameters.Shader.RenderStateControls3.Y, true);
	TGuardValue<FMeshPassDrawListContext*> RasterizerGuard(DrawListContext, &RasterizerContext);
	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		FakeShadowPassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);

	return true;
}

FlilToonFurMeshProcessor::FlilToonFurMeshProcessor(
	const FScene* Scene,
	ERHIFeatureLevel::Type FeatureLevel,
	const FSceneView* ViewIfDynamicMeshCommand,
	const FMeshPassProcessorRenderState& InPassDrawRenderState,
	const FlilToonViewLightParameters& InViewLightParameters,
	const bool bInPrePass,
	FMeshPassDrawListContext* DrawListContext)
	: FMeshPassProcessor(GlilToonMeshPassPSOCollectorName, Scene, FeatureLevel, ViewIfDynamicMeshCommand, DrawListContext)
	, PassDrawRenderState(InPassDrawRenderState)
	, ViewLightParameters(InViewLightParameters)
	, bPrePass(bInPrePass)
{
	GetlilToonDefaultSurfaceMaterial(FeatureLevel, DefaultMaterialRenderProxy, DefaultMaterial);
}

void FlilToonFurMeshProcessor::AddMeshBatch(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId)
{
	FlilToonResolvedMeshBatch ResolvedMesh;
	if (ResolvelilToonMeshBatch(MeshBatch, PrimitiveSceneProxy, ResolvedMesh) &&
		ShouldDrawlilToonFur(*ResolvedMesh.Descriptor))
	{
		AddResolvedMeshBatch(ResolvedMesh, BatchElementMask, StaticMeshId);
	}
}

void FlilToonFurMeshProcessor::AddResolvedMeshBatch(
	const FlilToonResolvedMeshBatch& ResolvedMesh,
	const uint64 BatchElementMask,
	const int32 StaticMeshId)
{
	if (ResolvedMesh &&
		DefaultMaterialRenderProxy &&
		DefaultMaterial)
	{
		Process(
			*ResolvedMesh.MeshBatch,
			BatchElementMask,
			ResolvedMesh.PrimitiveSceneProxy,
			StaticMeshId,
			*ResolvedMesh.SceneProxy,
			*DefaultMaterialRenderProxy,
			*DefaultMaterial,
			*ResolvedMesh.CompiledMaterial);
	}
}

bool FlilToonFurMeshProcessor::Process(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId,
	const IlilToonSceneProxy& SceneProxy,
	const FMaterialRenderProxy& MaterialRenderProxy,
	const FMaterial& Material,
	const FlilToonRendererCompiledMaterial& CompiledMaterial)
{
	const FlilToonMaterialRenderParameters& RenderParameters = CompiledMaterial.GetRenderParameters();
	const bool bExport = ViewLightParameters.AttenuationExportUniform.IsValid();
	if (bExport && !(bPrePass || GetlilToonFurZWrite(RenderParameters))) return false;
	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;
	if (!VertexFactory)
	{
		return false;
	}
	if (!lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]))
	{
		static bool bLoggedUnsupportedGeometryShader = false;
		if (!bLoggedUnsupportedGeometryShader)
		{
			bLoggedUnsupportedGeometryShader = true;
			UE_LOG(
				LoglilToonFur,
				Warning,
				TEXT("Fur passes are disabled on this RHI; surface passes are retained."));
		}
		return false;
	}

	const bool bZClip = RenderParameters.bFurZClip;
	TMeshProcessorShaders<FlilToonFurVS, FlilToonFurPS, FlilToonFurGS> FurPassShaders;
	if (!GetlilToonFurPassShaders(
			Material,
			VertexFactory->GetType(),
			bPrePass,
			bZClip,
			FurPassShaders.VertexShader,
			FurPassShaders.GeometryShader,
			FurPassShaders.PixelShader, bExport, ViewLightParameters.bAttenuationExportMSAA, ViewLightParameters.bAttenuationExportSceneMSAA))
	{
		return false;
	}

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	const ERasterizerCullMode MeshCullMode = ApplylilToonReverseCullMode(
		GetlilToonCullMode(GetlilToonFurCullMode(RenderParameters)),
		OverrideSettings);
	FMeshPassProcessorRenderState DrawRenderState = PassDrawRenderState;
	if (bPrePass)
	{
		FlilToonBlendRenderParameters PreBlend;
		PreBlend.SrcBlend = ElilToonRenderBlendFactor::One;
		PreBlend.DstBlend = ElilToonRenderBlendFactor::Zero;
		PreBlend.SrcBlendAlpha = ElilToonRenderBlendFactor::One;
		PreBlend.DstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
		PreBlend.BlendOp = ElilToonRenderBlendOperation::Add;
		PreBlend.BlendOpAlpha = ElilToonRenderBlendOperation::Add;
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			RenderParameters.FurColorMask,
			true,
			PreBlend,
			false));
	}
	else
	{
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			RenderParameters.FurColorMask,
			RenderParameters.bFurAlphaToMask,
			RenderParameters.FurBlend,
			false));
	}
	SetlilToonDepthStencilState(
		DrawRenderState,
		bPrePass || GetlilToonFurZWrite(RenderParameters),
		GetlilToonCompareFunction(GetlilToonFurZTest(RenderParameters)),
		RenderParameters.FurStencil);
	if (bExport)
	{
		DrawRenderState.SetBlendState(TStaticBlendState<CW_RED>::GetRHI());
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
	}
	const FMeshDrawCommandSortKey SortKey =
		CalculateMeshStaticSortKey(FurPassShaders.VertexShader, FurPassShaders.PixelShader);

	FlilToonMeshShaderElementData ShaderElementData;
	ShaderElementData.InitializeMeshMaterialData(
		ViewIfDynamicMeshCommand,
		PrimitiveSceneProxy,
		MeshBatch,
		StaticMeshId,
		false);
	InitializelilToonPrimitiveData(ShaderElementData, PrimitiveSceneProxy);
	ShaderElementData.SetCompiledMaterial(CompiledMaterial);
	ShaderElementData.AttenuationExportUniform = ViewLightParameters.AttenuationExportUniform;
	ShaderElementData.AttenuationOutputUniform = ViewLightParameters.AttenuationOutputUniform;
	ShaderElementData.AttenuationExportDepth = ViewLightParameters.AttenuationExportDepth;
	ShaderElementData.AttenuationExportSceneDepth = ViewLightParameters.AttenuationExportSceneDepth;
	const auto& Reference = ViewLightParameters.ReferenceEnvironment;
	ShaderElementData.ReferenceTargetControls = FVector4f(Reference.bEnabled && Reference.bUseBackground ? 1.0f : 0.0f,
		Reference.ColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f, 0, 0);
	const uint32 PrimitiveLightingChannelMask = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 0x1u;
	ShaderElementData.DrawOverrides.LightControls.X = static_cast<float>(RenderParameters.FurAdditionalLightBlendMode);
	ShaderElementData.DrawOverrides.LightControls.Y = static_cast<float>(PrimitiveLightingChannelMask);
	ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer =
		ViewLightParameters.AdditionalLightsUniformBuffer;
	ShaderElementData.DrawOverrides.FurTouchUniformBuffer =
		ViewLightParameters.FurTouchUniformBuffer;
	ApplylilToonViewMainLight(
		ShaderElementData,
		ViewLightParameters,
		PrimitiveLightingChannelMask,
		true);
	ShaderElementData.ShadowMapUniformBuffer = ViewLightParameters.ShadowMapUniformBuffer;
	ShaderElementData.SceneShadowControls = ViewLightParameters.SceneShadowControls;
	// LIL_FUR leaves LIL_LIGHT_ATTENUATION empty outside ForwardAdd, and the Fur ForwardAdd
	// passes compile no shadow variants: no light shadows Fur.
	ShaderElementData.SceneShadowControls.X = 0.0f;
	ShaderElementData.SceneShadowBackendControls = ViewLightParameters.SceneShadowBackendControls;
	ShaderElementData.SceneShadowBackendControls.Z = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 1;
	ShaderElementData.SceneShadowUVFromViewportUV = ViewLightParameters.SceneShadowUVFromViewportUV;
	ShaderElementData.SceneDepthTextureRHI = ViewLightParameters.SceneDepthTextureRHI;
	ShaderElementData.SceneShadowRawTextureRHI = ViewLightParameters.SceneShadowRawTextureRHI;
	ShaderElementData.SceneShadowFilteredTextureRHI = ViewLightParameters.SceneShadowFilteredTextureRHI;
	ShaderElementData.SceneShadowEngineSpotTextureRHI = ViewLightParameters.SceneShadowEngineSpotTextureRHI;
	ShaderElementData.SceneShadowEngineCubeTextureRHI = ViewLightParameters.SceneShadowEngineCubeTextureRHI;

	if (!DrawListContext)
	{
		return false;
	}
	FlilToonRasterizerDrawListContext FurDrawListContext(
		*DrawListContext,
		RenderParameters.FurOffsetFactor,
		RenderParameters.FurOffsetUnits,
		bZClip);
	TGuardValue<FMeshPassDrawListContext*> DrawListContextGuard(
		DrawListContext,
		&FurDrawListContext);
	if (ViewLightParameters.bAmbientOcclusionReceiveMask)
	{
		// The vertex stages, cull mode and rasterizer state of the shells, so the depth equals what a shell wrote. A
		// shell pixel the Fur pixel shader clipped wrote no depth, so the equality test rejects it here.
		TMeshProcessorShaders<FlilToonFurVS, FlilToonAmbientOcclusionReceivePS, FlilToonFurGS> MaskPassShaders;
		MaskPassShaders.VertexShader = FurPassShaders.VertexShader;
		MaskPassShaders.GeometryShader = FurPassShaders.GeometryShader;
		if (!GetlilToonAmbientOcclusionReceivePixelShader(Material, VertexFactory->GetType(), MaskPassShaders.PixelShader))
		{
			return false;
		}
		DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
		DrawRenderState.SetStencilRef(0);
		BuildMeshDrawCommands(
			MeshBatch,
			BatchElementMask,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			DrawRenderState,
			MaskPassShaders,
			MeshFillMode,
			MeshCullMode,
			CalculateMeshStaticSortKey(MaskPassShaders.VertexShader, MaskPassShaders.PixelShader),
			EMeshPassFeatures::Default,
			ShaderElementData);
		return true;
	}
	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		FurPassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);
	return true;
}

FlilToonOutlineMeshProcessor::FlilToonOutlineMeshProcessor(
	const FScene* Scene,
	ERHIFeatureLevel::Type FeatureLevel,
	const FSceneView* ViewIfDynamicMeshCommand,
	const FMeshPassProcessorRenderState& InPassDrawRenderState,
	const FlilToonViewLightParameters& InViewLightParameters,
	FMeshPassDrawListContext* DrawListContext)
	: FMeshPassProcessor(GlilToonMeshPassPSOCollectorName, Scene, FeatureLevel, ViewIfDynamicMeshCommand, DrawListContext)
	, PassDrawRenderState(InPassDrawRenderState)
	, ViewLightParameters(InViewLightParameters)
{
	GetlilToonDefaultSurfaceMaterial(FeatureLevel, DefaultMaterialRenderProxy, DefaultMaterial);
}

void FlilToonOutlineMeshProcessor::AddMeshBatch(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId)
{
	FlilToonResolvedMeshBatch ResolvedMesh;
	if (ResolvelilToonMeshBatch(MeshBatch, PrimitiveSceneProxy, ResolvedMesh) &&
		ShouldDrawlilToonOutline(*ResolvedMesh.Descriptor))
	{
		AddResolvedMeshBatch(ResolvedMesh, BatchElementMask, StaticMeshId);
	}
}

void FlilToonOutlineMeshProcessor::AddResolvedMeshBatch(
	const FlilToonResolvedMeshBatch& ResolvedMesh,
	const uint64 BatchElementMask,
	const int32 StaticMeshId)
{
	if (ResolvedMesh &&
		DefaultMaterialRenderProxy &&
		DefaultMaterial)
	{
		Process(
			*ResolvedMesh.MeshBatch,
			BatchElementMask,
			ResolvedMesh.PrimitiveSceneProxy,
			StaticMeshId,
			*ResolvedMesh.SceneProxy,
			*DefaultMaterialRenderProxy,
			*DefaultMaterial,
			*ResolvedMesh.Descriptor,
			*ResolvedMesh.CompiledMaterial);
	}
}

bool FlilToonOutlineMeshProcessor::Process(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId,
	const IlilToonSceneProxy& SceneProxy,
	const FMaterialRenderProxy& MaterialRenderProxy,
	const FMaterial& Material,
	const FlilToonCompiledMaterialDescriptor& Descriptor,
	const FlilToonRendererCompiledMaterial& CompiledMaterial)
{
	const FlilToonMaterialRenderParameters& RenderParameters = CompiledMaterial.GetRenderParameters();
	const bool bExport = ViewLightParameters.AttenuationExportUniform.IsValid();
	const bool bTemporal = ViewLightParameters.TemporalUniform.IsValid();
	if (bTemporal && (Descriptor.bUsesTessellation ||
		(Descriptor.BlendMode != ElilToonBlendMode::Opaque && Descriptor.BlendMode != ElilToonBlendMode::Cutout) ||
		!GetlilToonOutlineZWrite(RenderParameters) || (RenderParameters.OutlineColorMask & 7u) == 0u)) return false;
	if (bExport && !GetlilToonOutlineZWrite(RenderParameters)) return false;
	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;
	if (!VertexFactory)
	{
		return false;
	}

	const bool bUseTessellation = Descriptor.bUsesTessellation &&
		lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
	if (ViewLightParameters.EarlySceneDepthDraw != ElilToonEarlySceneDepthDraw::None)
	{
		// The early scene depth candidate. The outline's own vertex stages, cull mode and rasterizer bias cover the
		// samples the color pass will cover, and the pixel shader keeps that pass's discards. The view's lights are not
		// prepared yet; none of these shaders reads them.
		TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> EarlyPassShaders;
		if (!DrawListContext ||
			!GetlilToonOutlineEarlySceneDepthPassShaders(
				Material,
				VertexFactory->GetType(),
				Descriptor.ShaderProfile,
				RenderParameters.Shader.OutlineControls3.X > 0.5f,
				bUseTessellation,
				EarlyPassShaders.VertexShader,
				EarlyPassShaders.GeometryShader,
				EarlyPassShaders.PixelShader))
		{
			return false;
		}
		FlilToonMeshShaderElementData EarlyElementData;
		EarlyElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);
		InitializelilToonPrimitiveData(EarlyElementData, PrimitiveSceneProxy);
		EarlyElementData.SetCompiledMaterial(CompiledMaterial);
		const FMeshDrawingPolicyOverrideSettings EarlyOverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
		FMeshPassProcessorRenderState EarlyRenderState = PassDrawRenderState;
		SetlilToonEarlySceneDepthDrawState(EarlyRenderState, ViewLightParameters.EarlySceneDepthDraw);
		FlilToonRasterizerDrawListContext EarlyRasterizerContext(*DrawListContext,
			RenderParameters.Shader.RenderStateControls3.Z, RenderParameters.Shader.RenderStateControls3.W, true);
		TGuardValue<FMeshPassDrawListContext*> EarlyRasterizerGuard(DrawListContext, &EarlyRasterizerContext);
		BuildMeshDrawCommands(
			MeshBatch,
			BatchElementMask,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			EarlyRenderState,
			EarlyPassShaders,
			ComputeMeshFillMode(Material, EarlyOverrideSettings),
			ApplylilToonReverseCullMode(
				GetlilToonCullMode(GetlilToonOutlineCullMode(RenderParameters)),
				EarlyOverrideSettings),
			CalculateMeshStaticSortKey(EarlyPassShaders.VertexShader, EarlyPassShaders.PixelShader),
			EMeshPassFeatures::Default,
			EarlyElementData);
		return true;
	}

	TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> OutlinePassShaders;
	if (!GetlilToonOutlinePassShaders(
			Material,
			VertexFactory->GetType(),
			Descriptor.ShaderProfile,
			RenderParameters.Shader.OutlineControls3.X > 0.5f,
			ViewLightParameters.bUseInlineRayTracingSceneShadow || ViewLightParameters.bTraceLocalShadows,
			CanUselilToonOpaqueCoverageVariant(Descriptor),
			bUseTessellation,
			OutlinePassShaders.VertexShader,
			OutlinePassShaders.GeometryShader,
			OutlinePassShaders.PixelShader, bExport, ViewLightParameters.bAttenuationExportMSAA, ViewLightParameters.bAttenuationExportSceneMSAA, bTemporal,
			ViewLightParameters.TemporalDepthMode == 0 && ViewLightParameters.RasterSampleCount > 1,
			ViewLightParameters.bTemporalVelocity2D, ViewLightParameters.TemporalDepthMode))
	{
		return false;
	}

	FlilToonMeshShaderElementData ShaderElementData;
	ShaderElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);
	InitializelilToonPrimitiveData(ShaderElementData, PrimitiveSceneProxy);
	ShaderElementData.SetCompiledMaterial(CompiledMaterial);
	ShaderElementData.TemporalUniform = ViewLightParameters.TemporalUniform;
	ShaderElementData.TemporalVisibleDepth = ViewLightParameters.TemporalVisibleDepth;
	ShaderElementData.AttenuationExportUniform = ViewLightParameters.AttenuationExportUniform;
	ShaderElementData.AttenuationOutputUniform = ViewLightParameters.AttenuationOutputUniform;
	ShaderElementData.AttenuationExportDepth = ViewLightParameters.AttenuationExportDepth;
	ShaderElementData.AttenuationExportSceneDepth = ViewLightParameters.AttenuationExportSceneDepth;
	const auto& Reference = ViewLightParameters.ReferenceEnvironment;
	ShaderElementData.ReferenceTargetControls = FVector4f(Reference.bEnabled && Reference.bUseBackground ? 1.0f : 0.0f,
		Reference.ColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f, 0, 0);
	const uint32 PrimitiveLightingChannelMask = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 0x1u;
	ShaderElementData.DrawOverrides.LightControls.X = static_cast<float>(RenderParameters.OutlineAdditionalLightBlendMode);
	ShaderElementData.DrawOverrides.LightControls.Y = static_cast<float>(PrimitiveLightingChannelMask);
	ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer =
		ViewLightParameters.AdditionalLightsUniformBuffer;
	if (!SceneProxy.ReceiveslilToonSceneShadow())
	{
		ShaderElementData.DrawOverrides.OutlineControls2.W = 0.0f;
	}
	ApplylilToonViewMainLight(ShaderElementData, ViewLightParameters, PrimitiveLightingChannelMask, true);
	ShaderElementData.ShadowMapUniformBuffer = ViewLightParameters.ShadowMapUniformBuffer;
	ShaderElementData.SceneShadowControls = ViewLightParameters.SceneShadowControls;
	ShaderElementData.SceneShadowBackendControls = ViewLightParameters.SceneShadowBackendControls;
	ShaderElementData.SceneShadowBackendControls.Z = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 1;
	const ElilToonBlendMode BlendMode = GetlilToonBlendMode(RenderParameters);
	const bool bRayTracedSoftReceiverBlend =
		BlendMode == ElilToonBlendMode::Opaque ||
		BlendMode == ElilToonBlendMode::Cutout;
	if (!bRayTracedSoftReceiverBlend &&
		FMath::IsNearlyEqual(
			ShaderElementData.SceneShadowBackendControls.Y,
			static_cast<float>(ElilToonSceneShadowMode::RayTracedSoft),
			0.25f))
	{
		// v1 has receiver data only for Opaque/Cutout. Transparent, Fur, and
		// FurCutout outlines must not project onto an unrelated receiver behind
		// them and sample that surface's filtered visibility.
		ShaderElementData.SceneShadowControls.X = 0.0f;
		ShaderElementData.SceneShadowBackendControls.Y =
			static_cast<float>(ElilToonSceneShadowMode::Disabled);
	}
	ShaderElementData.SceneShadowUVFromViewportUV = ViewLightParameters.SceneShadowUVFromViewportUV;
	ShaderElementData.SceneColorTextureRHI = ViewLightParameters.SceneColorTextureRHI;
	ShaderElementData.SceneDepthTextureRHI = ViewLightParameters.SceneDepthTextureRHI;
	ShaderElementData.SceneShadowRawTextureRHI = ViewLightParameters.SceneShadowRawTextureRHI;
	ShaderElementData.SceneShadowFilteredTextureRHI = ViewLightParameters.SceneShadowFilteredTextureRHI;
	ShaderElementData.SceneShadowEngineSpotTextureRHI = ViewLightParameters.SceneShadowEngineSpotTextureRHI;
	ShaderElementData.SceneShadowEngineCubeTextureRHI = ViewLightParameters.SceneShadowEngineCubeTextureRHI;
	ShaderElementData.RayTracingSceneRHI = ViewLightParameters.RayTracingSceneRHI;

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	const ERasterizerCullMode MeshCullMode = ApplylilToonReverseCullMode(
		GetlilToonCullMode(GetlilToonOutlineCullMode(RenderParameters)),
		OverrideSettings);
	FMeshPassProcessorRenderState DrawRenderState = PassDrawRenderState;
	// 0: AlphaToMask off; 0.25: AlphaToMask on a single-sample target; 1: AlphaToMask with MSAA.
	ShaderElementData.AlphaToCoverage = RenderParameters.bOutlineAlphaToMask
		? (ViewLightParameters.RasterSampleCount > 1u ? 1.0f : 0.25f) : 0.0f;
	DrawRenderState.SetBlendState(GetlilToonBlendState(RenderParameters.OutlineColorMask, RenderParameters.bOutlineAlphaToMask, RenderParameters.OutlineBlend,
		RenderParameters.bOutlineAlphaToMask && (BlendMode == ElilToonBlendMode::Cutout || BlendMode == ElilToonBlendMode::FurCutout)));
	SetlilToonDepthStencilState(
		DrawRenderState,
		GetlilToonOutlineZWrite(RenderParameters),
		GetlilToonCompareFunction(GetlilToonOutlineZTest(RenderParameters)),
		RenderParameters.OutlineStencil);
	if (bTemporal)
	{
		// Encoded velocity and surface depth are replaced, never alpha blended.
		if (ViewLightParameters.TemporalDepthMode == 1)
			DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
		else if (ViewLightParameters.TemporalDepthMode == 2)
			DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
		DrawRenderState.SetBlendState(ViewLightParameters.TemporalDepthMode == 0 && ViewLightParameters.RasterSampleCount > 1
			? TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero, CW_RED>::GetRHI()
			: TStaticBlendState<>::GetRHI());
	}
	if (bExport)
	{
		DrawRenderState.SetBlendState(TStaticBlendState<CW_RED>::GetRHI());
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
	}
	const FMeshDrawCommandSortKey SortKey =
		CalculateMeshStaticSortKey(OutlinePassShaders.VertexShader, OutlinePassShaders.PixelShader);

	if (!DrawListContext) return false;
	FlilToonRasterizerDrawListContext RasterizerContext(*DrawListContext,
		RenderParameters.Shader.RenderStateControls3.Z, RenderParameters.Shader.RenderStateControls3.W, true);
	TGuardValue<FMeshPassDrawListContext*> RasterizerGuard(DrawListContext, &RasterizerContext);
	if (ViewLightParameters.bAmbientOcclusionReceiveMask)
	{
		// The outline's own vertex stage, cull mode and rasterizer bias, so the depth equals what the outline wrote.
		TMeshProcessorShaders<FlilToonOutlineVS, FlilToonAmbientOcclusionReceivePS, FlilToonOutlineGS> MaskPassShaders;
		MaskPassShaders.VertexShader = OutlinePassShaders.VertexShader;
		MaskPassShaders.GeometryShader = OutlinePassShaders.GeometryShader;
		if (!GetlilToonAmbientOcclusionReceivePixelShader(Material, VertexFactory->GetType(), MaskPassShaders.PixelShader))
		{
			return false;
		}
		DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
		DrawRenderState.SetStencilRef(0);
		BuildMeshDrawCommands(
			MeshBatch,
			BatchElementMask,
			PrimitiveSceneProxy,
			MaterialRenderProxy,
			Material,
			DrawRenderState,
			MaskPassShaders,
			MeshFillMode,
			MeshCullMode,
			CalculateMeshStaticSortKey(MaskPassShaders.VertexShader, MaskPassShaders.PixelShader),
			EMeshPassFeatures::Default,
			ShaderElementData);
		return true;
	}
	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		OutlinePassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);

	return true;
}
