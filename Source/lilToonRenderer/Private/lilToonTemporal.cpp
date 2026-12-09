#include "lilToonTemporal.h"
#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRenderResources.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "MeshPassProcessor.inl"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SystemTextures.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"

using namespace lilToon::Renderer::Private;

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonTemporalUniform, "lilTemporal");
DECLARE_GPU_STAT_NAMED(lilTemporal, TEXT("lilToon Temporal Integration"));
DEFINE_LOG_CATEGORY_STATIC(LoglilToonTemporal, Log, All);

static TAutoConsoleVariable<int32> CVar_lilToonTemporalIntegration(
	TEXT("r.lilToon.TemporalIntegration"), 1,
	TEXT("Integrate Scene Integrated Opaque/Cutout surfaces with UE TAA/TSR and motion blur. 0 restores legacy rendering."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVar_lilToonTemporalLogResources(
	TEXT("r.lilToon.TemporalIntegration.LogResources"), 0,
	TEXT("Log single-sample temporal texture dimensions and RHI allocation sizes for each eligible view."),
	ECVF_RenderThreadSafe);

bool IslilToonTemporalIntegrationEnabled(const FViewInfo& View)
{
	// Renderer-private IsMotionBlurEnabled is not exported. Conservatively
	// request velocity for its consumers; the engine still owns post-process scheduling.
	static const auto* MotionBlurQuality = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.MotionBlurQuality"));
	const bool bMotionBlur = View.Family->EngineShowFlags.PostProcessing &&
		View.Family->EngineShowFlags.MotionBlur && View.Family->bRealtimeUpdate &&
		View.FinalPostProcessSettings.MotionBlurAmount > 0.001f &&
		View.FinalPostProcessSettings.MotionBlurMax > 0.001f &&
		MotionBlurQuality && MotionBlurQuality->GetValueOnRenderThread() > 0;
	return CVar_lilToonTemporalIntegration.GetValueOnRenderThread() != 0 &&
		GetlilToonRendererSettingsSnapshot_RenderThread().CompositeLocation == ElilToonCompositeLocation::SceneIntegrated &&
		(View.AntiAliasingMethod == AAM_TemporalAA || View.AntiAliasingMethod == AAM_TSR ||
		 bMotionBlur || View.Family->EngineShowFlags.VisualizeMotionBlur) &&
		!IsMobilePlatform(View.GetShaderPlatform());
}

static bool IsTemporalSurface(const FlilToonResolvedViewMesh& Mesh)
{
	const auto& Descriptor = *Mesh.Mesh.Descriptor;
	const auto& Parameters = *Mesh.Mesh.RenderParameters;
	// Pass membership comes from the descriptor, which is what assigns the Opaque, Overlay and
	// Outline buckets. The early scene depth candidate asks before the buckets exist.
	return !Descriptor.bUsesTessellation &&
		(Descriptor.BlendMode == ElilToonBlendMode::Opaque || Descriptor.BlendMode == ElilToonBlendMode::Cutout) &&
		((GetlilToonZWrite(Parameters) && (Parameters.ColorMask & 7u) != 0u &&
			(ShouldDrawlilToonBase(Descriptor, false, false, false) ||
			 ShouldDrawlilToonBase(Descriptor, false, false, true))) ||
		 (GetlilToonOutlineZWrite(Parameters) && (Parameters.OutlineColorMask & 7u) != 0u &&
			ShouldDrawlilToonOutline(Descriptor)));
}

bool HaslilToonTemporalSurfaces(const FlilToonViewRenderContext& Context)
{
	return Context.ResolvedMeshes.ContainsByPredicate(IsTemporalSurface);
}

bool ResolvelilToonTemporalIntegration(const FViewInfo& View, FRDGTextureRef SceneVelocity,
	const FlilToonViewRenderContext& Context)
{
	return SceneVelocity && SceneVelocity->Desc.NumSamples == 1 &&
		EnumHasAnyFlags(SceneVelocity->Desc.Flags, TexCreate_RenderTargetable) &&
		IslilToonTemporalIntegrationEnabled(View) && HaslilToonTemporalSurfaces(Context);
}

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonTemporalMeshParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonMeshPassParameters, Common)
	SHADER_PARAMETER_STRUCT_REF(FlilToonTemporalUniform, Temporal)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VisibleDepth)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonTemporalResourceParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Velocity)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SurfaceDepth)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RasterDepth)
END_SHADER_PARAMETER_STRUCT()

class FlilToonTemporalResolvePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonTemporalResolvePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonTemporalResolvePS, FGlobalShader);
	class FMSAA : SHADER_PERMUTATION_SPARSE_INT("LIL_TEMPORAL_SAMPLES", 1, 2, 4, 8);
	class FAuxiliaryDepth : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_AUXILIARY_DEPTH");
	using FPermutationDomain = TShaderPermutationDomain<FMSAA, FAuxiliaryDepth>;
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FVector4f, SceneRect)
		SHADER_PARAMETER(FVector2f, LilSize)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TemporalVelocity)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TemporalRasterDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LilColor)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, LilColorMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LilDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, LilDepthMS)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};
IMPLEMENT_GLOBAL_SHADER(FlilToonTemporalResolvePS,
	"/Plugin/lilToonUE/Private/lilToonTemporalResolve.usf", "MainPS", SF_Pixel);

void AddlilToonTemporalPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context,
	FRDGTextureRef SceneVelocity)
{
	if (!Resources.bTemporalIntegration || !SceneVelocity) return;
#ifdef RDG_EVENT_SCOPE_STAT
	RDG_EVENT_SCOPE_STAT(GraphBuilder, lilTemporal, "lilToon Temporal Integration");
#else
	RDG_EVENT_SCOPE(GraphBuilder, "lilToon Temporal Integration");
	RDG_GPU_STAT_SCOPE(GraphBuilder, lilTemporal);
#endif
	const FIntPoint Size = Resources.lilTextureExtent;
	const uint32 Samples = Resources.lilDepthMSAA.Target->Desc.NumSamples;
	const bool bAuxiliaryDepth = GetlilToonRendererSettingsSnapshot_RenderThread().bTemporalDepthCompatibility;
	const bool bHardwareDepth = !bAuxiliaryDepth && Samples == 1;
	const FVector2f SampleOffset = GetMSAASampleOffsets(Samples, 0) * 0.5f;
	// Match UE's precision without keeping unused velocity components. All
	// auxiliary targets remain single-sample, irrespective of color MSAA.
	const EPixelFormat VelocityFormat = SceneVelocity->Desc.Format == PF_G16R16
		? PF_G16R16 : PF_A16B16G16R16;
	Resources.TemporalVelocity = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
		Size, VelocityFormat, FClearValueBinding::Transparent,
		TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("lilToon.TemporalVelocity"));
	// Only compatibility mode recreates depth/stencil and pixel-center depth.
	if (bAuxiliaryDepth && Samples > 1)
	{
		Resources.TemporalSurfaceDepth = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
			Size, PF_R32_FLOAT, FClearValueBinding::Transparent,
			TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("lilToon.TemporalSurfaceDepth"));
		AddClearRenderTargetPass(GraphBuilder, Resources.TemporalSurfaceDepth, FLinearColor::Transparent);
	}
	AddClearRenderTargetPass(GraphBuilder, Resources.TemporalVelocity, FLinearColor::Transparent);
	if (bAuxiliaryDepth)
	{
		Resources.TemporalRasterDepth = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
			Size, PF_DepthStencil, FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable | TexCreate_ShaderResource), TEXT("lilToon.TemporalRasterDepth"));
		AddClearDepthStencilPass(GraphBuilder, Resources.TemporalRasterDepth, true, 0.0f, true, 0);
		AddlilToonTemporalDepthSeed(GraphBuilder, View, Resources, Resources.TemporalRasterDepth);
	}

	FlilToonTemporalUniform Uniform;
	Uniform.SampleOffset = SampleOffset;
	Uniform.ResetHistory = View.bCameraCut || View.bPrevTransformsReset || !View.State ? 1u : 0u;
	const auto TemporalUB = TUniformBufferRef<FlilToonTemporalUniform>::CreateUniformBufferImmediate(Uniform, UniformBuffer_SingleFrame);
	// Allocate copied resources in RDG storage: mesh setup runs after this function returns.
	auto& Replay = *GraphBuilder.AllocObject<FlilToonViewResources>(Resources);
	Replay.lilDepth = bHardwareDepth ? Resources.lilDepthMSAA.Target : Resources.TemporalRasterDepth;
	Replay.lilDepthMSAA = FRDGTextureMSAA(Replay.lilDepth);
	Replay.lilColor = Resources.TemporalVelocity;
	Replay.lilColorMSAA = FRDGTextureMSAA(Resources.TemporalVelocity);

	auto AddBucket = [&](ElilToonViewPassBucket Bucket, TOptional<int32> Queue = {})
	{
		if (!Context.HasBucket(Bucket)) return;
		auto* P = GraphBuilder.AllocParameters<FlilToonTemporalMeshParameters>();
		SetuplilToonMeshPassParameters(GraphBuilder, View, Replay, P->Common, Context.ShadowBackend, false, false);
		P->Temporal = TemporalUB;
		P->Common.RenderTargets[0] = FRenderTargetBinding(Resources.TemporalVelocity, ERenderTargetLoadAction::ELoad);
		// Setup uses the color-pass MRT layout. Remove every unused attachment
		// before selecting the one- or two-target temporal layout.
		for (int32 TargetIndex = 1; TargetIndex < MaxSimultaneousRenderTargets; ++TargetIndex)
			P->Common.RenderTargets[TargetIndex] = FRenderTargetBinding();
		if (Resources.TemporalSurfaceDepth)
			P->Common.RenderTargets[1] = FRenderTargetBinding(Resources.TemporalSurfaceDepth, ERenderTargetLoadAction::ELoad);
		if (bAuxiliaryDepth)
			P->Common.RenderTargets.DepthStencil = FDepthStencilBinding(Resources.TemporalRasterDepth,
				ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite);
		else if (bHardwareDepth)
			P->Common.RenderTargets.DepthStencil = FDepthStencilBinding(Resources.lilDepthMSAA.Target,
				ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthRead_StencilRead);
		else
		{
			P->Common.RenderTargets.DepthStencil = FDepthStencilBinding();
			P->VisibleDepth = Resources.lilDepthMSAA.Target;
		}
		FlilToonViewLightParameters Lights = Context.LightParameters;
		SetuplilToonSceneShaderBindings(GraphBuilder, View, P->Common, Lights, false);
		Lights.TemporalUniform = TemporalUB;
		Lights.bTemporalVelocity2D = VelocityFormat == PF_G16R16;
		Lights.TemporalDepthMode = bAuxiliaryDepth ? 0 : (Samples > 1 ? 2 : 1);
		Lights.bWriteDebugOutputs = false;
		Lights.bUseInlineRayTracingSceneShadow = false;
		Lights.bTraceLocalShadows = false;
		// Retain the material's MSAA alpha coverage calculation; the final depth
		// comparison determines whether sample zero was actually covered.
		Lights.RasterSampleCount = Samples;
		struct FCommands
		{
			FDynamicMeshDrawCommandStorage Storage;
			FMeshCommandOneFrameArray Visible;
			FGraphicsMinimalPipelineStateSet PipelineStates;
			bool bNeedsShaderInitialisation = false;
		};
		auto& Commands = *GraphBuilder.AllocObject<FCommands>();
		auto BuildCommandsLambda = [&View, &Context, &Commands, Lights, Bucket, Queue](FRHITexture* VisibleDepth) mutable
		{
			Lights.TemporalVisibleDepth = VisibleDepth;
			FDynamicPassMeshDrawListContext DrawContext(Commands.Storage, Commands.Visible,
				Commands.PipelineStates, Commands.bNeedsShaderInitialisation);
			FMeshPassProcessorRenderState State;
			State.SetBlendState(TStaticBlendState<>::GetRHI());
			State.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
			FlilToonBaseMeshProcessor Base(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View,
				State, Lights, false, false, Bucket == ElilToonViewPassBucket::Overlay,
				Context.bFuseOpaqueDepthIntoBase || Context.bQueueOrderedOpaqueDepthIntoBase, &DrawContext);
			FlilToonOutlineMeshProcessor Outline(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View,
				State, Lights, &DrawContext);
			FMeshPassProcessorRenderState DepthState = State;
			DepthState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
			FlilToonDepthMeshProcessor Depth(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View,
				DepthState, Lights, false, false, &DrawContext);
			for (const auto& Mesh : Context.ResolvedMeshes)
			{
				if ((Bucket != ElilToonViewPassBucket::Depth && !IsTemporalSurface(Mesh)) ||
					!(Mesh.BucketMask & GetlilToonViewPassBucketBit(Bucket)) ||
					(Queue.IsSet() && Mesh.RenderQueue != Queue.GetValue())) continue;
				if (Bucket == ElilToonViewPassBucket::Depth) Depth.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				else if (Bucket == ElilToonViewPassBucket::Outline) Outline.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				else Base.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
			}
		};
		auto* BuildCommands = GraphBuilder.AllocObject<decltype(BuildCommandsLambda)>(MoveTemp(BuildCommandsLambda));
		if (bAuxiliaryDepth || bHardwareDepth)
			GraphBuilder.AddSetupTask([BuildCommands]() { (*BuildCommands)(nullptr); });
		GraphBuilder.AddPass(RDG_EVENT_NAME("lilToon.TemporalSurfaces %d", int32(Bucket)), P, ERDGPassFlags::Raster,
			[&View, &Commands, Size, SampleOffset, P, bAuxiliaryDepth, bHardwareDepth, BuildCommands](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			// Bind the MSAA depth SRV only after RDG allocation. Do not promote it
			// to an external texture: that would prevent transient memory reuse.
			if (!bAuxiliaryDepth && !bHardwareDepth) (*BuildCommands)(P->VisibleDepth->GetRHI());
			RHICmdList.SetViewport(-SampleOffset.X, -SampleOffset.Y, 0.0f,
				Size.X - SampleOffset.X, Size.Y - SampleOffset.Y, 1.0f);
			RHICmdList.SetScissorRect(true, 0, 0, Size.X, Size.Y);
			DrawDynamicMeshPassPrivate(View, RHICmdList, Commands.Visible, Commands.Storage,
				Commands.PipelineStates, Commands.bNeedsShaderInitialisation, 1);
		});
	};
	// When the color renderer uses a prepass, repeat its depth/stencil operations
	// before Base, rather than applying authored stencil operations only once.
	if (bAuxiliaryDepth && !Context.bFuseOpaqueDepthIntoBase)
		AddBucket(ElilToonViewPassBucket::Depth);
	if (Context.ForwardPassSchedule.bRequiresQueueOrderedPasses)
	{
		using K = lilToon::Renderer::Internal::ElilToonForwardPassKind;
		for (const auto& Group : Context.ForwardPassSchedule.Groups)
		{
			if (Group.Kind == K::Opaque) AddBucket(ElilToonViewPassBucket::Opaque, Group.RenderQueue);
			else if (Group.Kind == K::Outline) AddBucket(ElilToonViewPassBucket::Outline, Group.RenderQueue);
			else if (Group.Kind == K::Overlay) AddBucket(ElilToonViewPassBucket::Overlay, Group.RenderQueue);
		}
	}
	else
	{
		AddBucket(ElilToonViewPassBucket::Opaque);
		AddBucket(ElilToonViewPassBucket::Outline);
		AddBucket(ElilToonViewPassBucket::Overlay);
	}
	AddlilToonResetRasterStatePass(GraphBuilder, Resources);
	if (CVar_lilToonTemporalLogResources.GetValueOnRenderThread() != 0)
	{
		auto* Stats = GraphBuilder.AllocParameters<FlilToonTemporalResourceParameters>();
		Stats->Velocity = Resources.TemporalVelocity;
		Stats->SurfaceDepth = Resources.TemporalSurfaceDepth;
		Stats->RasterDepth = Resources.TemporalRasterDepth;
		GraphBuilder.AddPass(RDG_EVENT_NAME("lilToon.TemporalResourceInfo"), Stats, ERDGPassFlags::Readback,
			[Stats, Samples](FRHICommandListImmediate&)
		{
			uint64 TotalBytes = 0;
			uint32 TextureCount = 0;
			bool bAllSizesAvailable = true;
			for (FRDGTextureRef Texture : {Stats->Velocity, Stats->SurfaceDepth, Stats->RasterDepth})
			{
				if (!Texture) continue;
				FRHIResourceInfo Info;
				#if RHI_ENABLE_RESOURCE_INFO
				const bool bHasInfo = Texture->GetRHI()->GetResourceInfo(Info);
				#else
				const bool bHasInfo = false;
				#endif
				const uint64 Bytes = bHasInfo ? Info.VRamAllocation.AllocationSize : 0ull;
				TotalBytes += Bytes;
				++TextureCount;
				bAllSizesAvailable &= bHasInfo;
				UE_LOG(LoglilToonTemporal, Display, TEXT("%s %dx%d samples=%d color_samples=%d allocation_bytes=%llu available=%d format=%s"),
					Texture->Name, Texture->Desc.Extent.X, Texture->Desc.Extent.Y, Texture->Desc.NumSamples, Samples,
					Bytes, bHasInfo, GPixelFormats[Texture->Desc.Format].Name);
			}
			UE_LOG(LoglilToonTemporal, Display, TEXT("TemporalAuxiliary %dx%d color_samples=%d textures=%u velocity_format=%s allocation_bytes=%llu available=%d"),
				Stats->Velocity->Desc.Extent.X, Stats->Velocity->Desc.Extent.Y, Samples, TextureCount,
				GPixelFormats[Stats->Velocity->Desc.Format].Name, TotalBytes, bAllSizesAvailable);
		});
	}
	// UE can allocate velocity without producing it (e.g. a stationary scene).
	// Preserve existing UE pixels, clearing only when this is its first producer.
	if (!HasBeenProduced(SceneVelocity))
		AddClearRenderTargetPass(GraphBuilder, SceneVelocity, FLinearColor::Transparent);
	auto* P = GraphBuilder.AllocParameters<FlilToonTemporalResolvePS::FParameters>();
	P->SceneRect = FVector4f(View.ViewRect.Min.X, View.ViewRect.Min.Y, View.ViewRect.Width(), View.ViewRect.Height());
	P->LilSize = FVector2f(Size);
	P->TemporalVelocity = Resources.TemporalVelocity;
	P->TemporalRasterDepth = Resources.TemporalRasterDepth;
	if (Samples > 1)
	{
		P->LilColorMS = Resources.lilColorMSAA.Target;
		P->LilDepthMS = Resources.lilDepthMSAA.Target;
	}
	else
	{
		P->LilColor = Resources.lilColorMSAA.Target;
		P->LilDepth = Resources.lilDepthMSAA.Target;
	}
	P->RenderTargets[0] = FRenderTargetBinding(SceneVelocity, ERenderTargetLoadAction::ELoad);
	FlilToonTemporalResolvePS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonTemporalResolvePS::FMSAA>(Samples);
	Permutation.Set<FlilToonTemporalResolvePS::FAuxiliaryDepth>(bAuxiliaryDepth);
	TShaderMapRef<FlilToonTemporalResolvePS> Shader(View.ShaderMap, Permutation);
	ClearUnusedGraphResources(Shader, P);
	FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap,
		RDG_EVENT_NAME("lilToon.WriteSceneVelocity"), Shader, P, View.ViewRect);
}
