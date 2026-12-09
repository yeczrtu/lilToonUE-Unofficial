#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonRenderPassesInternal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonBaseShaders.h"
#include "lilToonRasterizerDrawListContext.h"

FlilToonBaseDepthStencilStateParameters ResolvelilToonBaseDepthStencilStateParameters(
	const FlilToonMaterialRenderParameters& RenderParameters,
	const bool bDrawTransparentPass,
	const bool bDrawTransparentPrePass,
	const bool bDrawOverlayPass,
	const bool bWriteOpaqueDepth)
{
	FlilToonBaseDepthStencilStateParameters Result;
	if (bDrawTransparentPrePass && GetlilToonBlendMode(RenderParameters) == ElilToonBlendMode::Gem)
	{
		Result.bWriteDepth = GetlilToonZWrite(RenderParameters);
		Result.DepthCompare = CF_DepthNearOrEqual;
		Result.Stencil = RenderParameters.Stencil;
		return Result;
	}
	if (bDrawTransparentPrePass)
	{
		Result.bWriteDepth = RenderParameters.bPreZWrite;
		Result.DepthCompare = GetlilToonCompareFunction(RenderParameters.PreZTest);
		Result.Stencil = RenderParameters.PreStencil;
		return Result;
	}

	Result.bWriteDepth =
		(bDrawTransparentPass || bDrawOverlayPass || bWriteOpaqueDepth) &&
		GetlilToonZWrite(RenderParameters);
	Result.DepthCompare = GetlilToonCompareFunction(GetlilToonZTest(RenderParameters));
	Result.Stencil = RenderParameters.Stencil;
	return Result;
}

FlilToonBaseMeshProcessor::FlilToonBaseMeshProcessor(
	const FScene* Scene,
	ERHIFeatureLevel::Type FeatureLevel,
	const FSceneView* ViewIfDynamicMeshCommand,
	const FMeshPassProcessorRenderState& InPassDrawRenderState,
	const FlilToonViewLightParameters& InViewLightParameters,
	bool bInDrawTransparentPass,
	bool bInDrawTransparentPrePass,
	bool bInDrawOverlayPass,
	bool bInWriteOpaqueDepth,
	FMeshPassDrawListContext* DrawListContext)
	: FMeshPassProcessor(
		GlilToonMeshPassPSOCollectorName,
		Scene,
		FeatureLevel,
		ViewIfDynamicMeshCommand,
		DrawListContext)
	, PassDrawRenderState(InPassDrawRenderState)
	, ViewLightParameters(InViewLightParameters)
	, bDrawTransparentPass(bInDrawTransparentPass)
	, bDrawTransparentPrePass(bInDrawTransparentPrePass)
	, bDrawOverlayPass(bInDrawOverlayPass)
	, bWriteOpaqueDepth(bInWriteOpaqueDepth)
{
	GetlilToonDefaultSurfaceMaterial(FeatureLevel, DefaultMaterialRenderProxy, DefaultMaterial);
}

void FlilToonBaseMeshProcessor::AddMeshBatch(
	const FMeshBatch& MeshBatch,
	uint64 BatchElementMask,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	int32 StaticMeshId)
{
	FlilToonResolvedMeshBatch ResolvedMesh;
	if (ResolvelilToonMeshBatch(MeshBatch, PrimitiveSceneProxy, ResolvedMesh) &&
		ShouldDrawlilToonBase(
			*ResolvedMesh.Descriptor,
			bDrawTransparentPass,
			bDrawTransparentPrePass,
			bDrawOverlayPass))
	{
		AddResolvedMeshBatch(ResolvedMesh, BatchElementMask, StaticMeshId);
	}
}

void FlilToonBaseMeshProcessor::AddResolvedMeshBatch(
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
		*ResolvedMesh.SceneProxy,
		*DefaultMaterialRenderProxy,
		*DefaultMaterial,
		*ResolvedMesh.Descriptor,
		*ResolvedMesh.CompiledMaterial);
}

bool FlilToonBaseMeshProcessor::Process(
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
		!GetlilToonZWrite(RenderParameters) || (RenderParameters.ColorMask & 7u) == 0u)) return false;
	if (bExport && !ResolvelilToonBaseDepthStencilStateParameters(RenderParameters,
		bDrawTransparentPass, bDrawTransparentPrePass, bDrawOverlayPass, true).bWriteDepth) return false;
	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;
	if (!VertexFactory)
	{
		return false;
	}

	TMeshProcessorShaders<FlilToonBaseVS, FlilToonBasePS, FlilToonBaseGS> BasePassShaders;
	const bool bUseTessellation = Descriptor.bUsesTessellation &&
		lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
	const bool bLiteProfile = Descriptor.ShaderProfile == ElilToonShaderProfile::Lite;
	const ElilToonShaderFamily ShaderFamily = bLiteProfile
		? ElilToonShaderFamily::Normal
		: GetlilToonShaderFamily(RenderParameters);
	const ElilToonShaderTier ShaderTier = bLiteProfile
		? ElilToonShaderTier::Standard
		: (ShaderFamily != ElilToonShaderFamily::Normal ||
			ViewLightParameters.AdditionalLightCount > 0u ||
			ViewLightParameters.bWriteDebugOutputs
			? ElilToonShaderTier::Full
			: Descriptor.ShaderTier);
	if (!GetlilToonBasePassShaders(
			Material,
			VertexFactory->GetType(),
			ShaderFamily,
			ShaderTier,
			Descriptor.ShaderProfile,
			ViewLightParameters.bUseInlineRayTracingSceneShadow || ViewLightParameters.bTraceLocalShadows,
			ViewLightParameters.bWriteDebugOutputs,
			Descriptor.MaterialRole == ElilToonMaterialRole::Surface &&
				Descriptor.BlendMode == ElilToonBlendMode::FurCutout,
			bUseTessellation,
			BasePassShaders.VertexShader,
			BasePassShaders.GeometryShader,
			BasePassShaders.PixelShader, bExport, ViewLightParameters.bAttenuationExportMSAA, ViewLightParameters.bAttenuationExportSceneMSAA, bTemporal,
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
	ShaderElementData.DrawOverrides.DebugControls = FVector4f(
		static_cast<float>(ViewLightParameters.DebugView),
		0.0f,
		0.0f,
		0.0f);
	const uint32 PrimitiveLightingChannelMask = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 0x1u;
	ShaderElementData.DrawOverrides.LightControls.Y = static_cast<float>(PrimitiveLightingChannelMask);
	const bool bGemMaterial = GetlilToonBlendMode(RenderParameters) == ElilToonBlendMode::Gem;
	// LIL_FUR leaves LIL_LIGHT_ATTENUATION empty outside ForwardAdd, and the Fur ForwardAdd
	// passes compile no shadow variants: no light shadows the Fur base pass either.
	const bool bFurMaterial = GetlilToonBlendMode(RenderParameters) == ElilToonBlendMode::Fur ||
		GetlilToonBlendMode(RenderParameters) == ElilToonBlendMode::FurCutout;
	const bool bReceivesRealtimeShadow = SceneProxy.ReceiveslilToonSceneShadow() && !bFurMaterial;
	const auto& Reference = ViewLightParameters.ReferenceEnvironment;
	ShaderElementData.ReferenceShadowAtlasRHI = ViewLightParameters.ReferenceShadowAtlasRHI;
	ShaderElementData.ReferenceShadowControls = bReceivesRealtimeShadow ? ViewLightParameters.ReferenceShadowControls : FVector4f(0,0,0,0);
	ShaderElementData.ReferenceShadowMatrix = ViewLightParameters.ReferenceShadowMatrix;
	if (bGemMaterial && Reference.bEnabled && Reference.bOverrideMainLighting)
	{
		ShaderElementData.UnityMainLightColor = FVector4f(Reference.MainLightColor.R, Reference.MainLightColor.G, Reference.MainLightColor.B, 1);
		ShaderElementData.UnityMainLightSH = FVector4f(Reference.DirectSHColor.R, Reference.DirectSHColor.G, Reference.DirectSHColor.B, 0);
		ShaderElementData.UnityMainLightDirection = FVector4f(FVector3f(Reference.MainLightDirection.GetSafeNormal()), 1);
	}
	ShaderElementData.ReferenceTargetControls = FVector4f(Reference.bEnabled && Reference.bUseBackground ? 1.0f : 0.0f, Reference.ColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f, ShaderFamily != ElilToonShaderFamily::Normal ? 1.0f : 0.0f, ViewLightParameters.bRefractionBlurFirst ? 1.0f : 0.0f);
	if (bGemMaterial && Reference.bEnabled)
	{
		ShaderElementData.UnityFog = FVector4f(static_cast<float>(Reference.FogMode), Reference.FogDensity, Reference.FogStart, Reference.FogEnd);
		ShaderElementData.UnityFogProjection = FVector4f(Reference.CameraNear, Reference.CameraFar, 0, 0);
	}
	const FlilToonUnityLightingInput& UnityLighting = SceneProxy.GetUnityLightingInput();
	if (bGemMaterial && UnityLighting.bOverrideVertexLights && ViewIfDynamicMeshCommand)
	{
		for (int32 Index = 0; Index < FMath::Min(UnityLighting.VertexLights.Num(), 4); ++Index)
		{
			const FlilToonUnityVertexLight& Light = UnityLighting.VertexLights[Index];
			const FVector3f Position(Light.Position + ViewIfDynamicMeshCommand->ViewMatrices.GetPreViewTranslation());
			ShaderElementData.GemVertexLightPositionAndInvRadius[Index] = FVector4f(Position, Light.Attenuation);
			ShaderElementData.GemVertexLightColor[Index] = FVector4f(Light.ShaderColor.R, Light.ShaderColor.G, Light.ShaderColor.B, 0.0f);
		}
	}
	else if (bGemMaterial && PrimitiveSceneProxy && ViewIfDynamicMeshCommand)
	{
		const FVector3f Center(PrimitiveSceneProxy->GetBounds().Origin +
			ViewIfDynamicMeshCommand->ViewMatrices.GetPreViewTranslation());
		const float BoundsRadius = PrimitiveSceneProxy->GetBounds().SphereRadius;
		const TConstArrayView<FLightComponentId> ExplicitIds = SceneProxy.GetGemVertexLightIds();
		struct FCandidate { const FlilToonGemPointLight* Light; float Score; };
		TArray<FCandidate, TInlineAllocator<4>> Selected;
		for (const FlilToonGemPointLight& Light : ViewLightParameters.GemPointLights)
		{
			if ((PrimitiveLightingChannelMask & Light.ChannelMask) == 0u) continue;
			if (!ExplicitIds.IsEmpty() && !ExplicitIds.Contains(Light.Id)) continue;
			const FVector3f Delta = FVector3f(Light.PositionAndInvRadius) - Center;
			const float InvRadius = Light.PositionAndInvRadius.W;
			if (Delta.Size() > 1.0f / InvRadius + BoundsRadius) continue;
			const float Atten = lilToon::Renderer::Internal::EvaluatelilToonLocalLightAttenuation(
				Delta.SizeSquared(), InvRadius, Light.Color.W > 0.0f, -Light.Color.W - 1.0f);
			const float Luma = Light.Color.X * 0.22f + Light.Color.Y * 0.707f + Light.Color.Z * 0.071f;
			Selected.Add({&Light, Luma * Atten});
		}
		Selected.Sort([](const FCandidate& A, const FCandidate& B)
		{
			return A.Score == B.Score ? A.Light->Id < B.Light->Id : A.Score > B.Score;
		});
		for (int32 Index = 0; Index < FMath::Min(Selected.Num(), 4); ++Index)
		{
			ShaderElementData.GemVertexLightPositionAndInvRadius[Index] = Selected[Index].Light->PositionAndInvRadius;
			ShaderElementData.GemVertexLightColor[Index] = Selected[Index].Light->Color;
		}
	}
	const auto& Probes = SceneProxy.GetUnityReflectionInput();
	if (bGemMaterial && Probes.bEnabled && ViewIfDynamicMeshCommand)
	{
		ShaderElementData.UnityProbeControls = FVector4f(1, Probes.Count, Probes.Weight, Probes.bOverrideCustomCubeInput ? 1.0f : 0.0f);
		if (Probes.bOverrideCustomCubeInput)
		{
			ShaderElementData.UnityCustomCube = Probes.GetCustomCubeTexture();
			ShaderElementData.UnityProbeHDR[2] = Probes.CustomHDR;
			ShaderElementData.UnityProbeMin[2].W = Probes.CustomGamma ? 1.0f : 0.0f;
		}
		const FVector Translation = ViewIfDynamicMeshCommand->ViewMatrices.GetPreViewTranslation();
		for (int32 I = 0; I < Probes.Count; ++I)
		{
			ShaderElementData.UnityProbeCubes[I] = Probes.GetCubeTexture(I);
			ShaderElementData.UnityProbePosition[I] = FVector4f(FVector3f(Probes.Positions[I] + Translation), Probes.BoxProjection[I] ? 1.0f : 0.0f);
			ShaderElementData.UnityProbeMin[I] = FVector4f(FVector3f(Probes.Min[I] + Translation), Probes.Gamma[I] ? 1.0f : 0.0f);
			ShaderElementData.UnityProbeMax[I] = FVector4f(FVector3f(Probes.Max[I] + Translation), Probes.InterpolateMips[I] ? 1.0f : 0.0f);
			ShaderElementData.UnityProbeHDR[I] = Probes.HDR[I];
		}
	}
	const bool bReflectionCubeOverride = RenderParameters.Shader.ReflectionControls2.Y > 0.5f;
	const bool bSceneReflection = !bReflectionCubeOverride && !(bGemMaterial && Probes.bEnabled);
	const FlilToonViewReflectionCaptures* ReflectionCaptures = ViewLightParameters.ReflectionCaptures.Get();
	int32 NumReflectionCaptures = 0;
	// Only draws that sample the environment pay for the selection.
	if (bSceneReflection && ReflectionCaptures && PrimitiveSceneProxy && BasePassShaders.PixelShader->UsesReflectionCaptures() &&
		(bGemMaterial || (RenderParameters.Shader.ReflectionControls.X > 0.5f && RenderParameters.Shader.ReflectionControls2.X > 0.5f)))
	{
		int32 Indices[GlilToonMaxReflectionCapturesPerDraw];
		const FBoxSphereBounds& Bounds = PrimitiveSceneProxy->GetBounds();
		NumReflectionCaptures = SelectlilToonReflectionCaptures(ReflectionCaptures->Captures, Bounds.Origin, Bounds.SphereRadius, MakeArrayView(Indices));
		for (int32 Index = 0; Index < NumReflectionCaptures; ++Index)
		{
			const FlilToonReflectionCapture& Capture = ReflectionCaptures->Captures[Indices[Index]];
			ShaderElementData.ReflectionCapturePositionHighAndRadius[Index] = Capture.PositionHighAndRadius;
			ShaderElementData.ReflectionCapturePositionLowAndShape[Index] = Capture.PositionLowAndShape;
			ShaderElementData.ReflectionCaptureProperties[Index] = Capture.Properties;
			ShaderElementData.ReflectionCaptureOffset[Index] = Capture.Offset;
			ShaderElementData.ReflectionCaptureBoxRow0[Index] = Capture.BoxRows[0];
			ShaderElementData.ReflectionCaptureBoxRow1[Index] = Capture.BoxRows[1];
			ShaderElementData.ReflectionCaptureBoxRow2[Index] = Capture.BoxRows[2];
		}
		ShaderElementData.ReflectionCaptureControls.X = static_cast<float>(NumReflectionCaptures);
		ShaderElementData.ReflectionCaptureCubemap = ReflectionCaptures->CubemapArray;
	}
	if (bSceneReflection && (ViewLightParameters.ReflectionEnvironmentTexture || NumReflectionCaptures > 0))
	{
		// Without a SkyLight, the share no capture covers stays black, as in UE.
		ShaderElementData.DrawOverrides.ReflectionCubeTextureOverride = ViewLightParameters.ReflectionEnvironmentTexture
			? ViewLightParameters.ReflectionEnvironmentTexture : GBlackTextureCube;
		// W distinguishes the scene reflection environment from a material cube.
		// The original lilToon path applies cube tint/lighting only to a custom
		// cube, not to Unity's active reflection probe.
		ShaderElementData.DrawOverrides.ReflectionControls2.W = 1.0f;
	}
	const bool bReceivesSceneShadow =
		SceneProxy.ReceiveslilToonSceneShadow();
	if (!bReceivesSceneShadow)
	{
		ShaderElementData.DrawOverrides.ShadowMaskControls.Y = 0.0f;
	}
	ApplylilToonViewMainLight(ShaderElementData, ViewLightParameters, PrimitiveLightingChannelMask, true);
	ShaderElementData.DrawOverrides.AdditionalLightsUniformBuffer =
		ViewLightParameters.AdditionalLightsUniformBuffer;
	if (bDrawTransparentPrePass)
	{
		ShaderElementData.DrawOverrides.PreControls.Z = 1.0f;
		if (bGemMaterial && RenderParameters.Shader.GemPassControls.X > 0.5f)
		{
			// Multi PRE does not include the feature-keyword replacement header.
			ShaderElementData.DrawOverrides.RenderStateControls2.X = 0.0f;
		}
		ShaderElementData.DrawOverrides.RenderStateControls2.Y = bGemMaterial || RenderParameters.bPreZClip ? 1.0f : 0.0f;
		ShaderElementData.DrawOverrides.RenderStateControls3.X = bGemMaterial ? 0.0f : RenderParameters.PreOffsetFactor;
		ShaderElementData.DrawOverrides.RenderStateControls3.Y = bGemMaterial ? 0.0f : RenderParameters.PreOffsetUnits;
	}
	// 0: AlphaToMask off; 0.25: AlphaToMask on a single-sample target; 1: AlphaToMask with MSAA.
	ShaderElementData.AlphaToCoverage = (bDrawTransparentPrePass ? RenderParameters.bPreAlphaToMask : RenderParameters.bAlphaToMask)
		? (ViewLightParameters.RasterSampleCount > 1u ? 1.0f : 0.25f) : 0.0f;
	ShaderElementData.ShadowMapUniformBuffer = ViewLightParameters.ShadowMapUniformBuffer;
	ShaderElementData.SceneShadowControls = ViewLightParameters.SceneShadowControls;
	if (!bReceivesRealtimeShadow)
	{
		// Component Receive is a draw-wide opt-out. Zeroing only the main shadow
		// receive value leaves 2nd/3rd receives active because they use separate
		// material controls in the fragment shader.
		ShaderElementData.SceneShadowControls.X = 0.0f;
	}
	ShaderElementData.SceneShadowBackendControls = ViewLightParameters.SceneShadowBackendControls;
	ShaderElementData.SceneShadowBackendControls.Z = PrimitiveSceneProxy ? PrimitiveSceneProxy->GetLightingChannelMask() : 1;
	ShaderElementData.SceneShadowUVFromViewportUV = ViewLightParameters.SceneShadowUVFromViewportUV;
	ShaderElementData.SceneColorTextureRHI = ViewLightParameters.SceneColorTextureRHI;
	if (ShaderFamily != ElilToonShaderFamily::Normal) ShaderElementData.SceneColorUVFromSvPosition = ViewLightParameters.SceneColorUVFromSvPosition;
	ShaderElementData.SceneDepthTextureRHI = ViewLightParameters.SceneDepthTextureRHI;
	ShaderElementData.SceneDepthUVFromViewportUV = ViewLightParameters.SceneDepthUVFromViewportUV;
	ShaderElementData.SceneShadowRawTextureRHI = ViewLightParameters.SceneShadowRawTextureRHI;
	ShaderElementData.SceneShadowFilteredTextureRHI = ViewLightParameters.SceneShadowFilteredTextureRHI;
	ShaderElementData.SceneShadowEngineSpotTextureRHI = ViewLightParameters.SceneShadowEngineSpotTextureRHI;
	ShaderElementData.SceneShadowEngineCubeTextureRHI = ViewLightParameters.SceneShadowEngineCubeTextureRHI;
	ShaderElementData.RayTracingSceneRHI = ViewLightParameters.RayTracingSceneRHI;

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	const ElilToonCullMode MaterialCullMode = bDrawTransparentPrePass && !bGemMaterial
		? RenderParameters.PreCullMode
		: GetlilToonCullMode(RenderParameters);
	const ERasterizerCullMode MeshCullMode = ApplylilToonReverseCullMode(
		GetlilToonCullMode(MaterialCullMode),
		OverrideSettings);
	FMeshPassProcessorRenderState DrawRenderState = PassDrawRenderState;
	if (bDrawTransparentPrePass && bGemMaterial)
	{
		DrawRenderState.SetBlendState(GetlilToonGemPreBlendState(
			RenderParameters.bAlphaToMask, ViewLightParameters.bWriteDebugOutputs));
	}
	else if (bDrawTransparentPrePass)
	{
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			RenderParameters.PreColorMask,
			RenderParameters.bPreAlphaToMask,
			RenderParameters.PreBlend,
			false));
	}
	else if (!bDrawTransparentPass && !bDrawOverlayPass)
	{
		DrawRenderState.SetBlendState(GetlilToonOpaqueBlendState(
			RenderParameters.ColorMask,
			RenderParameters.bAlphaToMask,
			ViewLightParameters.bWriteDebugOutputs));
	}
	else
	{
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			RenderParameters.ColorMask,
			RenderParameters.bAlphaToMask,
			RenderParameters.Blend,
			true,
			ViewLightParameters.bWriteDebugOutputs,
			ShaderFamily == ElilToonShaderFamily::Refraction || ShaderFamily == ElilToonShaderFamily::RefractionBlur));
	}
	FlilToonBaseDepthStencilStateParameters DepthStencilState =
		ResolvelilToonBaseDepthStencilStateParameters(
			RenderParameters,
			bDrawTransparentPass,
			bDrawTransparentPrePass,
			bDrawOverlayPass,
			bWriteOpaqueDepth);
	if (ViewLightParameters.bRefractionBlurFirst)
	{
		DepthStencilState.Stencil.ReadMask = 255;
		DepthStencilState.Stencil.WriteMask = 255;
	}
	SetlilToonDepthStencilState(
		DrawRenderState,
		DepthStencilState.bWriteDepth,
		DepthStencilState.DepthCompare,
		DepthStencilState.Stencil);

	if (ViewLightParameters.bRefractionBlurFirst)
	{
		DrawRenderState.SetBlendState(GetlilToonOpaqueBlendState(15, RenderParameters.bAlphaToMask, ViewLightParameters.bWriteDebugOutputs));
		ShaderElementData.DrawOverrides.RenderStateControls2.Y = 1.0f;
		ShaderElementData.DrawOverrides.RenderStateControls3.X = 0.0f;
		ShaderElementData.DrawOverrides.RenderStateControls3.Y = 0.0f;
	}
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
	const bool bSortAsTransparent = bDrawTransparentPass || bDrawTransparentPrePass ||
		(bDrawOverlayPass && Is_lilToonTransparentLikeBlendMode(GetlilToonBlendMode(RenderParameters)));
	const FMeshDrawCommandSortKey SortKey = bSortAsTransparent
		? CalculatelilToonTransparentSortKey(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch.MeshIdInPrimitive, RenderParameters)
		: CalculateMeshStaticSortKey(BasePassShaders.VertexShader, BasePassShaders.PixelShader);

	if (!DrawListContext) return false;
	FlilToonRasterizerDrawListContext RasterizerContext(*DrawListContext,
		ShaderElementData.DrawOverrides.RenderStateControls3.X, ShaderElementData.DrawOverrides.RenderStateControls3.Y, true);
	TGuardValue<FMeshPassDrawListContext*> RasterizerGuard(DrawListContext, &RasterizerContext);
	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		BasePassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);
	return true;
}
