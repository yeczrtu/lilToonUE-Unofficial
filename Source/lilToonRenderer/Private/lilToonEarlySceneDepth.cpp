#include "lilToonEarlySceneDepth.h"

#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonDepthShaders.h"
#include "lilToonBaseShaders.h"
#include "lilToonCompositePass.h"
#include "lilToonEngineShadow.h"
#include "lilToonGraphViewResources.h"
#include "lilToonOutlineShaders.h"
#include "lilToonPlatformSupport.h"
#include "lilToonReferenceEnvironment.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonSceneViewExtensionInternal.h"
#include "lilToonTemporal.h"
#include "lilToonUserSceneTexture.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "MeshPassProcessor.inl"
#include "PixelFormat.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"

using namespace lilToon::Renderer::Internal;
using namespace lilToon::Renderer::Private;

namespace
{
constexpr int32 MaxErosionRadius = 8;

// NoRestore leaves the early depth in the lilToon depth seed. The Base vertex shader may place a
// surface a few float steps away from where the depth shader put it, so the shell is moved
// back by more than that: sixteen steps of a 32-bit depth, a few micrometres at ten metres.
constexpr float NoRestoreDepthScale = 1.0f - 1.0e-6f;

TAutoConsoleVariable<int32> CVarEarlySceneDepthAfterBasePass(
	TEXT("r.lilToon.EarlySceneDepth.AfterBasePass"), 0,
	TEXT("Early scene depth is written right before the UE base pass where the view allows it.\n")
	TEXT(" 0: automatic; 1: always write it after the base pass. For isolating a problem."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarEarlySceneDepthShadowPages(
	TEXT("r.lilToon.EarlySceneDepth.ShadowPages"), 1,
	TEXT("The engine requests virtual shadow map pages only for pixels whose G-buffer is not Unlit, so early\n")
	TEXT("depth leaves the character without pages of its own. With this on, the pixels early depth wrote get\n")
	TEXT("a Default Lit G-buffer after the base pass, in views whose lilToon surfaces read the engine's\n")
	TEXT("virtual shadow maps (shadow map backend, engine source). UE then lights those pixels as well.\n")
	TEXT("Restore mode only.\n")
	TEXT(" 0: off; 1: on where lilToon reads the engine's virtual shadow maps (default)."),
	ECVF_RenderThreadSafe);

/**
 * Early depth before the base pass leaves pixels that no base pass draw fills. They must hold
 * the cleared G-buffer, not what an earlier frame left in the target.
 */
bool DoesBasePassClearGBuffer(const FSceneViewFamily& Family)
{
	static const TConsoleVariableData<int32>* ClearSceneMethod =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.ClearSceneMethod"));
	const int32 Method = ClearSceneMethod ? ClearSceneMethod->GetValueOnRenderThread() : 1;
	const FEngineShowFlags& ShowFlags = Family.EngineShowFlags;
	// 0 skips the clear in game views only. 2 clears with a quad at the far plane, which early
	// depth would hide from.
	return (Method != 0 && Method != 2) || (Method == 0 && !ShowFlags.Game) ||
		ShowFlags.Wireframe || ShowFlags.ShaderComplexity || ShowFlags.StationaryLightOverlap;
}

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonEarlySceneDepthMeshParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonEarlySceneDepthCandidateParameters, )
	SHADER_PARAMETER(FScreenTransform, SvPositionToLilTextureUV)
	SHADER_PARAMETER(FVector2f, LilTextureExtent)
	SHADER_PARAMETER(FIntVector4, LilViewRect)
	SHADER_PARAMETER(FIntPoint, ErosionRadius)
	SHADER_PARAMETER(float, InstallDepthScale)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, CandidateDepth)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, CandidateDepthMS)
END_SHADER_PARAMETER_STRUCT()

class FlilToonEarlySceneDepthShader : public FGlobalShader
{
public:
	FlilToonEarlySceneDepthShader() = default;
	FlilToonEarlySceneDepthShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::AllowsEarlySceneDepth(Parameters.Platform);
	}
};

class FlilToonEarlySceneDepthClearPS final : public FlilToonEarlySceneDepthShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonEarlySceneDepthClearPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonEarlySceneDepthClearPS, FlilToonEarlySceneDepthShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_CLEAR_PS"), 1);
	}
};

class FlilToonEarlySceneDepthBackupPS final : public FlilToonEarlySceneDepthShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonEarlySceneDepthBackupPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonEarlySceneDepthBackupPS, FlilToonEarlySceneDepthShader);

	class FSamples : SHADER_PERMUTATION_SPARSE_INT("LIL_EARLY_DEPTH_SAMPLES", 1, 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FSamples>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonEarlySceneDepthCandidateParameters, Candidate)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_CANDIDATE"), 1);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_BACKUP_PS"), 1);
	}
};

class FlilToonEarlySceneDepthInstallPS final : public FlilToonEarlySceneDepthShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonEarlySceneDepthInstallPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonEarlySceneDepthInstallPS, FlilToonEarlySceneDepthShader);

	class FSamples : SHADER_PERMUTATION_SPARSE_INT("LIL_EARLY_DEPTH_SAMPLES", 1, 2, 4, 8);
	class FUseBackup : SHADER_PERMUTATION_BOOL("LIL_EARLY_DEPTH_USE_BACKUP");
	using FPermutationDomain = TShaderPermutationDomain<FSamples, FUseBackup>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonEarlySceneDepthCandidateParameters, Candidate)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackupTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_CANDIDATE"), 1);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_INSTALL_PS"), 1);
	}
};

class FlilToonEarlySceneDepthRestorePS final : public FlilToonEarlySceneDepthShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonEarlySceneDepthRestorePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonEarlySceneDepthRestorePS, FlilToonEarlySceneDepthShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackupTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_RESTORE_PS"), 1);
	}
};

class FlilToonEarlySceneDepthShadowPagePS final : public FlilToonEarlySceneDepthShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonEarlySceneDepthShadowPagePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonEarlySceneDepthShadowPagePS, FlilToonEarlySceneDepthShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EarlyDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackupTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_SHADOW_PAGE_PS"), 1);
	}
};

class FlilToonEarlySceneDepthHZBReduceCS final : public FlilToonEarlySceneDepthShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonEarlySceneDepthHZBReduceCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonEarlySceneDepthHZBReduceCS, FlilToonEarlySceneDepthShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float>, HZBSource)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, HZBOutput)
		SHADER_PARAMETER(FIntVector4, HZBSourceRect)
		SHADER_PARAMETER(FIntPoint, HZBSourceMaxTexel)
		SHADER_PARAMETER(FIntPoint, HZBOutputSize)
		SHADER_PARAMETER(uint32, bHZBClosest)
		SHADER_PARAMETER(uint32, bHZBFromSceneDepth)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_EARLY_DEPTH_HZB_CS"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonEarlySceneDepthClearPS, "/Plugin/lilToonUE/Private/lilToonEarlySceneDepth.usf", "MarkedClearPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FlilToonEarlySceneDepthBackupPS, "/Plugin/lilToonUE/Private/lilToonEarlySceneDepth.usf", "BackupPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FlilToonEarlySceneDepthInstallPS, "/Plugin/lilToonUE/Private/lilToonEarlySceneDepth.usf", "InstallPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FlilToonEarlySceneDepthRestorePS, "/Plugin/lilToonUE/Private/lilToonEarlySceneDepth.usf", "RestorePS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FlilToonEarlySceneDepthShadowPagePS, "/Plugin/lilToonUE/Private/lilToonEarlySceneDepth.usf", "ShadowPagePS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FlilToonEarlySceneDepthHZBReduceCS, "/Plugin/lilToonUE/Private/lilToonEarlySceneDepth.usf", "HZBReduceCS", SF_Compute);

enum class EEarlySceneDepthClass : uint8
{
	/** Neither helps nor endangers the alpha-one guarantee. */
	Neutral,
	/** Ends opaque wherever its depth shader covers. */
	Occluder,
	/** An occluder whose base draw reads stencil; where it fails, a stencil writer drew opaquely. */
	StencilReadingOccluder,
	/** May leave a pixel below alpha one in front of an occluder: no early depth behind it. */
	Hazard,
};

struct FlilToonEarlySceneDepthPlan
{
	/** Parallel to FlilToonViewRenderContext::ResolvedMeshes. */
	TArray<EEarlySceneDepthClass, TInlineAllocator<8>> Classes;
	/** Parallel to Classes: the outline of this occluder ends opaque as well and is drawn with it. */
	TArray<bool, TInlineAllocator<8>> OutlineOccluders;
	bool bHasOccluders = false;
	bool bHasOutlineOccluders = false;
	bool bHasStencilReadingOccluders = false;
	bool bHasHazards = false;
	/** An occluder resolves its cutout edge with alpha to coverage when the target is multisampled. */
	bool bHasAlphaToCoverageOccluders = false;
};

bool HasPass(const FlilToonCompiledMaterialDescriptor& Descriptor, const ElilToonMaterialPassMask Passes)
{
	return EnumHasAnyFlags(Descriptor.PassMask, Passes);
}

bool IsStencilWriter(const FlilToonStencilRenderParameters& Stencil)
{
	return Stencil.Compare != ElilToonStencilCompare::Disabled && Stencil.WriteMask != 0u &&
		(Stencil.Pass != ElilToonStencilOperation::Keep ||
		 Stencil.Fail != ElilToonStencilOperation::Keep ||
		 Stencil.ZFail != ElilToonStencilOperation::Keep);
}

bool IsStencilReader(const FlilToonStencilRenderParameters& Stencil)
{
	return Stencil.Compare != ElilToonStencilCompare::Disabled &&
		Stencil.Compare != ElilToonStencilCompare::Always;
}

/** The seed copy clears lilToon stencil to zero, so this is the test result where no writer drew. */
bool PassesOnClearedStencil(const FlilToonStencilRenderParameters& Stencil)
{
	const uint8 Reference = Stencil.Ref & Stencil.ReadMask;
	switch (Stencil.Compare)
	{
	case ElilToonStencilCompare::Disabled:
	case ElilToonStencilCompare::Always:
	case ElilToonStencilCompare::GreaterEqual:
		return true;
	case ElilToonStencilCompare::Equal:
	case ElilToonStencilCompare::LessEqual:
		return Reference == 0u;
	case ElilToonStencilCompare::NotEqual:
	case ElilToonStencilCompare::Greater:
		return Reference != 0u;
	default:
		return false;
	}
}

/** A blend that leaves destination alpha at one when it draws over an opaque pixel. */
bool KeepsOpaqueDestinationAlpha(const FlilToonBlendRenderParameters& Blend, const uint8 ColorMask)
{
	if ((ColorMask & 0x08u) == 0u || Blend.BlendOpAlpha == ElilToonRenderBlendOperation::Max)
	{
		return true;
	}
	if (Blend.BlendOpAlpha != ElilToonRenderBlendOperation::Add)
	{
		return false;
	}
	return Blend.DstBlendAlpha == ElilToonRenderBlendFactor::One ||
		Blend.DstBlendAlpha == ElilToonRenderBlendFactor::DstAlpha ||
		(Blend.DstBlendAlpha == ElilToonRenderBlendFactor::OneMinusSrcAlpha &&
		 Blend.SrcBlendAlpha == ElilToonRenderBlendFactor::One);
}

/** A blend that replaces the destination, alpha included, when the source alpha is one. */
bool ReplacesAtFullCoverage(const FlilToonBlendRenderParameters& Blend)
{
	const auto IsSource = [](const ElilToonRenderBlendFactor Factor)
	{
		return Factor == ElilToonRenderBlendFactor::One || Factor == ElilToonRenderBlendFactor::SrcAlpha;
	};
	const auto IsDestination = [](const ElilToonRenderBlendFactor Factor)
	{
		return Factor == ElilToonRenderBlendFactor::Zero || Factor == ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	};
	return IsSource(Blend.SrcBlend) && IsDestination(Blend.DstBlend) &&
		IsSource(Blend.SrcBlendAlpha) && IsDestination(Blend.DstBlendAlpha) &&
		Blend.BlendOp == ElilToonRenderBlendOperation::Add &&
		Blend.BlendOpAlpha == ElilToonRenderBlendOperation::Add;
}

/**
 * NoRestore leaves the shell in the lilToon depth seed. The shell is never in front of the nearest
 * occluder, so a fragment it rejects under a less-than test would have been covered by that
 * occluder anyway. A test that passes behind existing depth has no such guarantee.
 */
bool IsShellSafeDepthTest(const ElilToonZTest ZTest)
{
	return ZTest == ElilToonZTest::LessEqual || ZTest == ElilToonZTest::Less ||
		ZTest == ElilToonZTest::Always || ZTest == ElilToonZTest::Never;
}

/**
 * Sorts the view's meshes into occluders and hazards. Returns null when the view must keep its
 * original scene depth: no occluder, or a draw whose effect on alpha cannot be bounded.
 */
const FlilToonEarlySceneDepthPlan* BuildEarlySceneDepthPlan(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewRenderContext& Context,
	const ElilToonEarlySceneDepthMode Mode)
{
	const FMaterialRenderProxy* HostProxy = nullptr;
	const FMaterial* HostMaterial = nullptr;
	if (Context.ResolvedMeshes.IsEmpty() ||
		!GetlilToonDefaultSurfaceMaterial(View.GetFeatureLevel(), HostProxy, HostMaterial))
	{
		return nullptr;
	}

	using EPass = ElilToonMaterialPassMask;
	const int32 NumMeshes = Context.ResolvedMeshes.Num();
	const bool bGeometryRendering = lilToon::Platform::SupportsGeometryRendering(View.GetShaderPlatform());

	struct FFacts
	{
		int32 Queue = 2000;
		bool bOccluder = false;
		bool bOutlineOccluder = false;
		bool bStencilReader = false;
		bool bPrepassHazard = false;
		bool bAlphaHazard = false;
	};
	TArray<FFacts, TInlineAllocator<8>> Facts;
	Facts.SetNum(NumMeshes);

	// Occluders at or below this queue are drawn before every non-opaque depth writer. A later
	// one could fail its depth test against such a writer and leave the pixel below alpha one.
	int32 MaxOccluderQueue = MAX_int32;
	// Refraction and Gem grab the scene behind them. Only occluders already in lilToon color at
	// that point hide the UE scene color under early depth.
	int32 FirstSceneColorReaderQueue = MAX_int32;
	bool bStencilSafe = true;
	bool bHasPrepassHazard = false;

	for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
	{
		const FlilToonResolvedMeshBatch& Mesh = Context.ResolvedMeshes[MeshIndex].Mesh;
		const FlilToonCompiledMaterialDescriptor& Descriptor = *Mesh.Descriptor;
		const FlilToonMaterialRenderParameters& Parameters = *Mesh.RenderParameters;
		FFacts& Fact = Facts[MeshIndex];
		Fact.Queue = GetlilToonEffectiveUnityRenderQueueForSort(Parameters, Descriptor.MaterialRole);

		const bool bOpaquePass = HasPass(Descriptor, EPass::Opaque);
		const bool bCutout = Descriptor.BlendMode == ElilToonBlendMode::Cutout;
		// The Opaque bucket replaces the destination and outputs alpha one on every covered sample.
		const bool bOpaqueResult =
			Descriptor.MaterialRole == ElilToonMaterialRole::Surface &&
			!Descriptor.bInvisible && !Descriptor.bAsOverlay && !Descriptor.bUsesFur &&
			(Descriptor.BlendMode == ElilToonBlendMode::Opaque || bCutout) &&
			bOpaquePass &&
			(Parameters.ColorMask & 0x0fu) == 0x0fu &&
			!EnumHasAnyFlags(Descriptor.FeatureMask, ElilToonMaterialFeatureMask::Dither);
		// Lite hands its texture alpha to alpha to coverage as it is. Under MSAA a soft cutout then
		// covers only part of the samples its depth shader covers, however wide the soft region.
		// On a single-sample target the color pass keeps a fragment from alpha 0.5, while the
		// depth shader keeps it from the cutoff.
		const bool bSoftAlphaToCoverage = Parameters.bAlphaToMask &&
			Descriptor.ShaderProfile == ElilToonShaderProfile::Lite;
		// The depth shader cuts the same silhouette as Base unless a layer or distance fade edits alpha.
		const bool bDepthCoverageMatchesBase = !bCutout ||
			(Parameters.Shader.MainLayerControls.Y < 0.5f &&
			 Parameters.Shader.MainLayerControls2.X < 0.5f &&
			 !EnumHasAnyFlags(Descriptor.FeatureMask, ElilToonMaterialFeatureMask::DistanceFade) &&
			 !bSoftAlphaToCoverage);
		const bool bSolid = bOpaqueResult && bDepthCoverageMatchesBase;
		const bool bWritesDepth = GetlilToonZWrite(Parameters);
		const ElilToonZTest ZTest = GetlilToonZTest(Parameters);

		const FVertexFactoryType* VertexFactoryType =
			Mesh.MeshBatch->VertexFactory ? Mesh.MeshBatch->VertexFactory->GetType() : nullptr;
		const bool bTessellation = Descriptor.bUsesTessellation && bGeometryRendering;

		if (bSolid && VertexFactoryType &&
			HasPass(Descriptor, EPass::Depth) &&
			GetlilToonShaderFamily(Parameters) == ElilToonShaderFamily::Normal &&
			bWritesDepth && ZTest == ElilToonZTest::LessEqual &&
			Parameters.Shader.RenderStateControls2.Y > 0.5f)
		{
			// Fail closed: early depth without the color that hides it shows mis-lit background.
			// Require the depth shader and both Base tiers the late pass may pick.
			TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> DepthShaders;
			bool bShadersReady = GetlilToonGemShadowPassShaders(
				*HostMaterial, VertexFactoryType,
				bTessellation, false,
				DepthShaders.VertexShader, DepthShaders.GeometryShader, DepthShaders.PixelShader);
			for (const ElilToonShaderTier Tier : {Descriptor.ShaderTier, ElilToonShaderTier::Full})
			{
				TMeshProcessorShaders<FlilToonBaseVS, FlilToonBasePS, FlilToonBaseGS> BaseShaders;
				bShadersReady = bShadersReady && GetlilToonBasePassShaders(
					*HostMaterial, VertexFactoryType, ElilToonShaderFamily::Normal,
					Descriptor.ShaderProfile == ElilToonShaderProfile::Lite ? ElilToonShaderTier::Standard : Tier,
					Descriptor.ShaderProfile, false, false, false, bTessellation,
					BaseShaders.VertexShader, BaseShaders.GeometryShader, BaseShaders.PixelShader);
			}
			Fact.bOccluder = bShadersReady;
			Fact.bStencilReader = IsStencilReader(Parameters.Stencil);
		}

		// The depth prepass is bucket-major: a mesh that writes depth there without ending
		// opaque hides occluders behind it whatever their queue.
		const bool bWritesPrepassDepth = HasPass(Descriptor, EPass::Depth) || (bOpaquePass && bWritesDepth);
		Fact.bPrepassHazard = bWritesPrepassDepth && !bSolid && VertexFactoryType != nullptr;
		bHasPrepassHazard |= Fact.bPrepassHazard;

		const bool bReadsSceneColor =
			Descriptor.BlendMode == ElilToonBlendMode::Gem ||
			Descriptor.BlendMode == ElilToonBlendMode::Refraction ||
			Descriptor.BlendMode == ElilToonBlendMode::RefractionBlur;
		if (bReadsSceneColor && HasPass(Descriptor, EPass::Transparent | EPass::TransparentPre))
		{
			FirstSceneColorReaderQueue = FMath::Min(FirstSceneColorReaderQueue, Fact.Queue);
		}

		// Draws that blend over lilToon color. One that lowers an opaque destination alpha is a
		// hazard in front of an occluder; one that writes depth caps the occluder queue.
		const auto AddBlendedPass = [&](
			const bool bPresent,
			const FlilToonBlendRenderParameters& Blend,
			const uint8 ColorMask,
			const bool bPassWritesDepth,
			const ElilToonZTest PassZTest,
			const bool bBaseGeometry) -> bool
		{
			if (!bPresent)
			{
				return true;
			}
			if (bPassWritesDepth)
			{
				MaxOccluderQueue = FMath::Min(MaxOccluderQueue, Fact.Queue);
			}
			// NoRestore keeps the shell in the lilToon depth seed; any other depth test would
			// compare against it differently than against UE depth.
			if (Mode == ElilToonEarlySceneDepthMode::NoRestore && !IsShellSafeDepthTest(PassZTest))
			{
				return false;
			}
			if (KeepsOpaqueDestinationAlpha(Blend, ColorMask))
			{
				return true;
			}
			// The veto pass rasterizes base geometry with a near-or-equal test.
			if (!bBaseGeometry || !VertexFactoryType ||
				(PassZTest != ElilToonZTest::LessEqual && PassZTest != ElilToonZTest::Less))
			{
				return false;
			}
			Fact.bAlphaHazard = true;
			return true;
		};

		const bool bSupported =
			AddBlendedPass(HasPass(Descriptor, EPass::Overlay), Parameters.Blend, Parameters.ColorMask,
				bWritesDepth, ZTest, true) &&
			AddBlendedPass(HasPass(Descriptor, EPass::Transparent), Parameters.Blend, Parameters.ColorMask,
				bWritesDepth, ZTest, true) &&
			// The Gem PRE pass has its own blend, which leaves destination alpha untouched.
			// The veto pass draws with the main cull mode and offset; a PRE pass with its own does
			// not cover the same samples.
			AddBlendedPass(HasPass(Descriptor, EPass::TransparentPre) &&
					Descriptor.BlendMode != ElilToonBlendMode::Gem,
				Parameters.PreBlend, Parameters.PreColorMask, Parameters.bPreZWrite, Parameters.PreZTest,
				Parameters.PreCullMode == GetlilToonCullMode(Parameters) &&
				Parameters.PreOffsetFactor == Parameters.Shader.RenderStateControls3.X &&
				Parameters.PreOffsetUnits == Parameters.Shader.RenderStateControls3.Y &&
				Parameters.bPreZClip == (Parameters.Shader.RenderStateControls2.Y > 0.5f)) &&
			// FakeShadow draws a shifted copy of the mesh, which the depth shaders cannot rasterize.
			AddBlendedPass(HasPass(Descriptor, EPass::FakeShadow), Parameters.Blend, Parameters.ColorMask,
				ShouldFakeShadowWriteDepth(Descriptor.MaterialRole, bWritesDepth), ZTest, false) &&
			AddBlendedPass(HasPass(Descriptor, EPass::Fur | EPass::FurPre), Parameters.FurBlend,
				Parameters.FurColorMask, GetlilToonFurZWrite(Parameters), GetlilToonFurZTest(Parameters), false);
		if (!bSupported)
		{
			return nullptr;
		}
		if (Fact.bPrepassHazard || Fact.bAlphaHazard)
		{
			// Fail closed here too: a veto that cannot be drawn leaves the occluders behind it in.
			TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> HazardShaders;
			if (!GetlilToonGemShadowPassShaders(
				*HostMaterial, VertexFactoryType, bTessellation, false,
				HazardShaders.VertexShader, HazardShaders.GeometryShader, HazardShaders.PixelShader))
			{
				return nullptr;
			}
		}

		if (HasPass(Descriptor, EPass::Outline))
		{
			const ElilToonZTest OutlineZTest = GetlilToonOutlineZTest(Parameters);
			if (!KeepsOpaqueDestinationAlpha(Parameters.OutlineBlend, Parameters.OutlineColorMask) ||
				(Mode == ElilToonEarlySceneDepthMode::NoRestore && !IsShellSafeDepthTest(OutlineZTest)))
			{
				return nullptr;
			}
			// An opaque material's outline ends at alpha one. Any other outline may write depth
			// with fractional alpha and then hide a later occluder.
			const bool bOpaqueOutline =
				Descriptor.BlendMode == ElilToonBlendMode::Opaque &&
				(Parameters.OutlineColorMask & 0x0fu) == 0x0fu &&
				!Parameters.bOutlineAlphaToMask &&
				ReplacesAtFullCoverage(Parameters.OutlineBlend);
			const bool bOutlineWritesDepth = GetlilToonOutlineZWrite(Parameters);
			if (bOutlineWritesDepth && !bOpaqueOutline)
			{
				MaxOccluderQueue = FMath::Min(MaxOccluderQueue, Fact.Queue);
			}
			// The outline reaches past the silhouette of its mesh. Without early depth those pixels pair
			// lilToon color with the depth of the scene behind, and screen traces reflect a second
			// image made of outlines alone. An occluder's outline joins it where it ends opaque too:
			// it writes depth under a near test, and no stencil test of its own can drop it.
			if (Fact.bOccluder && bOpaqueOutline && bOutlineWritesDepth &&
				(OutlineZTest == ElilToonZTest::LessEqual || OutlineZTest == ElilToonZTest::Less) &&
				!IsStencilReader(Parameters.OutlineStencil))
			{
				// Fail closed, as for the mesh itself: the candidate draw and the color draw it stands for.
				const bool bDeleteMesh = Parameters.Shader.OutlineControls3.X > 0.5f;
				TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> EarlyShaders;
				TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> ColorShaders;
				Fact.bOutlineOccluder =
					GetlilToonOutlineEarlySceneDepthPassShaders(
						*HostMaterial, VertexFactoryType, Descriptor.ShaderProfile, bDeleteMesh, bTessellation,
						EarlyShaders.VertexShader, EarlyShaders.GeometryShader, EarlyShaders.PixelShader) &&
					GetlilToonOutlinePassShaders(
						*HostMaterial, VertexFactoryType, Descriptor.ShaderProfile, bDeleteMesh, false,
						CanUselilToonOpaqueCoverageVariant(Descriptor), bTessellation,
						ColorShaders.VertexShader, ColorShaders.GeometryShader, ColorShaders.PixelShader);
			}
		}
		if (Mode == ElilToonEarlySceneDepthMode::NoRestore &&
			(bOpaquePass || HasPass(Descriptor, EPass::Depth)) && !IsShellSafeDepthTest(ZTest))
		{
			return nullptr;
		}

		// A stencil reader counts as an occluder only if every pixel where it fails was drawn
		// opaquely by the writer: the writer marks on Pass alone, from a solid Opaque draw.
		if (IsStencilWriter(Parameters.Stencil) &&
			HasPass(Descriptor, EPass::Depth | EPass::Opaque | EPass::Overlay | EPass::Transparent | EPass::FakeShadow))
		{
			bStencilSafe &= bSolid &&
				Parameters.Stencil.Fail == ElilToonStencilOperation::Keep &&
				Parameters.Stencil.ZFail == ElilToonStencilOperation::Keep &&
				!HasPass(Descriptor, EPass::Overlay | EPass::Transparent | EPass::TransparentPre |
					EPass::FakeShadow | EPass::Fur | EPass::FurPre);
		}
		bStencilSafe &=
			!(HasPass(Descriptor, EPass::TransparentPre) && IsStencilWriter(Parameters.PreStencil)) &&
			!(HasPass(Descriptor, EPass::Outline) && IsStencilWriter(Parameters.OutlineStencil)) &&
			!(HasPass(Descriptor, EPass::Fur | EPass::FurPre) && IsStencilWriter(Parameters.FurStencil));
	}
	// A prepass hazard can hide the writer's color after the writer's prepass draw marked stencil.
	bStencilSafe &= !bHasPrepassHazard;

	FlilToonEarlySceneDepthPlan* Plan = GraphBuilder.AllocObject<FlilToonEarlySceneDepthPlan>();
	Plan->Classes.SetNumZeroed(NumMeshes);
	Plan->OutlineOccluders.SetNumZeroed(NumMeshes);
	for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
	{
		const FFacts& Fact = Facts[MeshIndex];
		const FlilToonMaterialRenderParameters& Parameters = *Context.ResolvedMeshes[MeshIndex].Mesh.RenderParameters;
		EEarlySceneDepthClass& Class = Plan->Classes[MeshIndex];
		if (Fact.bPrepassHazard || Fact.bAlphaHazard)
		{
			Class = EEarlySceneDepthClass::Hazard;
			Plan->bHasHazards = true;
		}
		else if (Fact.bOccluder && Fact.Queue <= MaxOccluderQueue && Fact.Queue < FirstSceneColorReaderQueue)
		{
			if (!Fact.bStencilReader)
			{
				Class = EEarlySceneDepthClass::Occluder;
			}
			else if (bStencilSafe && PassesOnClearedStencil(Parameters.Stencil))
			{
				Class = EEarlySceneDepthClass::StencilReadingOccluder;
				Plan->bHasStencilReadingOccluders = true;
			}
			if (Class != EEarlySceneDepthClass::Neutral)
			{
				Plan->bHasOccluders = true;
				Plan->bHasAlphaToCoverageOccluders |= Parameters.bAlphaToMask &&
					Context.ResolvedMeshes[MeshIndex].Mesh.Descriptor->BlendMode == ElilToonBlendMode::Cutout;
				// The Outline pass of a queue is drawn after that queue's blended passes, so only a
				// lower queue puts the outline before every non-opaque depth writer.
				if (Fact.bOutlineOccluder && Fact.Queue < MaxOccluderQueue)
				{
					Plan->OutlineOccluders[MeshIndex] = true;
					Plan->bHasOutlineOccluders = true;
				}
			}
		}
	}
	return Plan->bHasOccluders ? Plan : nullptr;
}

/**
 * How far the outline's vertex stage moves a vertex off its mesh, in world units. The offset is the
 * width times a direction it does not normalize: the normal, a vertex color mapped to [-1, 1], or
 * a normal map sample whose xy were scaled. Masks and the distance fade only shorten it, and the Z
 * bias moves along the view ray.
 */
double GetOutlineReach(const FlilToonMaterialRenderParameters& Parameters, const FPrimitiveSceneProxy& Proxy)
{
	const double VectorScale = FMath::Max(FMath::Abs(Parameters.Shader.OutlineControls.W), 1.0f);
	return FMath::Abs(Parameters.Shader.FeatureControls1.Y) * FMath::Sqrt(2.0 * VectorScale * VectorScale + 1.0) *
		Proxy.GetLocalToWorld().GetMaximumAxisScale();
}

/**
 * Scene-pixel rect that contains every occluder, so the full-screen passes only shade there.
 * A rect that is too small only leaves early depth out; it never puts it in the wrong place.
 */
FIntRect GetOccluderSceneRect(
	const FViewInfo& View,
	const FlilToonViewRenderContext& Context,
	const FlilToonEarlySceneDepthPlan& Plan)
{
	const FMatrix WorldToClip = View.ViewMatrices.GetWorldToClip();
	const FVector2D ViewMin(View.ViewRect.Min);
	const FVector2D ViewSize(View.ViewRect.Size());
	FBox2D PixelBounds(ForceInit);
	for (int32 MeshIndex = 0; MeshIndex < Context.ResolvedMeshes.Num(); ++MeshIndex)
	{
		const EEarlySceneDepthClass Class = Plan.Classes[MeshIndex];
		if (Class != EEarlySceneDepthClass::Occluder && Class != EEarlySceneDepthClass::StencilReadingOccluder)
		{
			continue;
		}
		const FPrimitiveSceneProxy* Proxy = Context.ResolvedMeshes[MeshIndex].Mesh.PrimitiveSceneProxy;
		if (!Proxy)
		{
			return View.ViewRect;
		}
		const FBoxSphereBounds& Bounds = Proxy->GetBounds();
		// The bounds hold the mesh, not the outline around it.
		const FVector Extent = Bounds.BoxExtent + FVector(Plan.OutlineOccluders[MeshIndex]
			? GetOutlineReach(*Context.ResolvedMeshes[MeshIndex].Mesh.RenderParameters, *Proxy)
			: 0.0);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Offset(
				(Corner & 1) ? Extent.X : -Extent.X,
				(Corner & 2) ? Extent.Y : -Extent.Y,
				(Corner & 4) ? Extent.Z : -Extent.Z);
			const FVector4 Clip = WorldToClip.TransformFVector4(FVector4(Bounds.Origin + Offset, 1.0));
			if (Clip.W <= UE_KINDA_SMALL_NUMBER)
			{
				// The box crosses the camera plane and has no bounded projection.
				return View.ViewRect;
			}
			PixelBounds += ViewMin + FVector2D(
				(0.5 + 0.5 * Clip.X / Clip.W) * ViewSize.X,
				(0.5 - 0.5 * Clip.Y / Clip.W) * ViewSize.Y);
		}
	}
	if (!PixelBounds.bIsValid)
	{
		return View.ViewRect;
	}
	// Room for projection jitter and rounding.
	constexpr int32 Padding = 4;
	FIntRect Rect(
		FMath::FloorToInt32(PixelBounds.Min.X) - Padding,
		FMath::FloorToInt32(PixelBounds.Min.Y) - Padding,
		FMath::CeilToInt32(PixelBounds.Max.X) + Padding,
		FMath::CeilToInt32(PixelBounds.Max.Y) + Padding);
	Rect.Clip(View.ViewRect);
	return Rect;
}

bool OverlapsAnotherView(const FlilToonGraphViewResources& State, const FViewInfo& View, FRDGTextureRef SceneDepth)
{
	for (const FSceneView* Other : State.Views)
	{
		if (Other == &View || !Other || !Other->bIsViewInfo)
		{
			continue;
		}
		const FViewInfo& OtherView = static_cast<const FViewInfo&>(*Other);
		// A custom render pass may share these scene textures, but it is rendered and copied out
		// before the main views' base pass and gets no early depth of its own.
		if (OtherView.CustomRenderPass)
		{
			continue;
		}
		const FSceneTextures* OtherTextures = OtherView.GetSceneTexturesChecked();
		if (OtherTextures && OtherTextures->Depth.Target == SceneDepth && OtherView.ViewRect.Intersect(View.ViewRect))
		{
			return true;
		}
	}
	return false;
}

/**
 * Brings an HZB that the engine built before the base pass up to date with early depth.
 * The engine's HZB builder is not exported, so these are the plugin's own reduction passes.
 */
void AddEarlySceneDepthHZBPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef SceneDepth)
{
	if (!View.HZB)
	{
		// The engine builds this view's HZB after the base pass and reads the early depth itself.
		return;
	}

	static const TConsoleVariableData<int32>* UseUpperBoundViewRect =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.HZB.UseUpperBoundViewRect"));
	const FIntRect HZBViewRect = UseUpperBoundViewRect && UseUpperBoundViewRect->GetValueOnRenderThread() != 0
		? View.UpperBoundViewRect
		: View.ViewRect;
	// Mip 0 halves the view rect rounded up to a power of two. Leave any other layout alone.
	const FIntPoint ExpectedExtent(
		FMath::Max<int32>(FMath::RoundUpToPowerOfTwo(HZBViewRect.Width()) >> 1, 1),
		FMath::Max<int32>(FMath::RoundUpToPowerOfTwo(HZBViewRect.Height()) >> 1, 1));

	TShaderMapRef<FlilToonEarlySceneDepthHZBReduceCS> ComputeShader(View.ShaderMap);
	const auto AddReduction = [&](FRDGTextureRef HZB, const bool bClosest)
	{
		// The reduction reads the block's current value back from the output mip.
		if (!HZB || HZB->Desc.Extent != ExpectedExtent ||
			!EnumHasAnyFlags(HZB->Desc.Flags, TexCreate_UAV) ||
			!UE::PixelFormat::HasCapabilities(HZB->Desc.Format, EPixelFormatCapabilities::TypedUAVLoad))
		{
			return;
		}
		for (int32 Mip = 0; Mip < HZB->Desc.NumMips; ++Mip)
		{
			const FIntPoint OutputSize(
				FMath::Max(ExpectedExtent.X >> Mip, 1),
				FMath::Max(ExpectedExtent.Y >> Mip, 1));
			auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthHZBReduceCS::FParameters>();
			if (Mip == 0)
			{
				Parameters->HZBSource = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(SceneDepth));
				Parameters->HZBSourceRect = FIntVector4(
					HZBViewRect.Min.X, HZBViewRect.Min.Y, HZBViewRect.Max.X, HZBViewRect.Max.Y);
				Parameters->HZBSourceMaxTexel = SceneDepth->Desc.Extent - FIntPoint(1, 1);
			}
			else
			{
				const FIntPoint ParentSize(
					FMath::Max(ExpectedExtent.X >> (Mip - 1), 1),
					FMath::Max(ExpectedExtent.Y >> (Mip - 1), 1));
				Parameters->HZBSource = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(HZB, Mip - 1));
				Parameters->HZBSourceRect = FIntVector4(0, 0, ParentSize.X, ParentSize.Y);
				Parameters->HZBSourceMaxTexel = ParentSize - FIntPoint(1, 1);
			}
			Parameters->HZBOutput = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(HZB, Mip));
			Parameters->HZBOutputSize = OutputSize;
			Parameters->bHZBClosest = bClosest ? 1u : 0u;
			Parameters->bHZBFromSceneDepth = Mip == 0 ? 1u : 0u;
			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("lilToon.EarlySceneDepth.HZB(%s mip=%d) %dx%d",
					bClosest ? TEXT("Closest") : TEXT("Furthest"), Mip, OutputSize.X, OutputSize.Y),
				ComputeShader,
				Parameters,
				FComputeShaderUtils::GetGroupCount(OutputSize, 8));
		}
	};
	AddReduction(View.HZB, false);
	AddReduction(View.ClosestHZB, true);
}
}

namespace lilToon::Renderer::Internal
{
bool WilllilToonCompositeBeforeTranslucency(
	const FlilToonGraphViewResources* State,
	const FViewInfo& View,
	FRDGTextureRef SceneColor,
	FRDGTextureRef SceneDepth)
{
	if (!SceneColor || !SceneDepth || !IslilToonPreTranslucencyCompositeActive() ||
		IslilToonUserSceneTextureExportOnly(View))
	{
		return false;
	}
	// The renderer delegate is global: only views that activated this extension take part.
	// Multisampled UE scene color needs a separate composite shader and keeps the legacy path.
	if (!State || !State->Views.Contains(&View) || State->PreTranslucencyCompositeViews.Contains(&View) ||
		SceneColor->Desc.NumSamples != 1 || SceneDepth->Desc.NumSamples != 1 ||
		!ShouldRender_lilToonView(View))
	{
		return false;
	}
	const FRDGTextureMSAA& Depth = View.GetSceneTextures().Depth;
	return !Depth.IsSeparate() ||
		EnumHasAnyFlags(Depth.Resolve->Desc.Flags, TexCreate_DepthStencilTargetable);
}

TOptional<FIntPoint> GetlilToonEarlySceneDepthErosionRadius(
	const uint32 CompositeAAMode,
	const FIntPoint lilViewSize,
	const FIntPoint SceneViewSize,
	const bool bFractionalEdgeCoverage)
{
	if (lilViewSize.X <= 0 || lilViewSize.Y <= 0 || SceneViewSize.X <= 0 || SceneViewSize.Y <= 0)
	{
		return {};
	}
	// The composite takes one bilinear tap of lilToon color. At equal resolution that tap is a
	// texel center, and the depth and Base shaders rasterize identical invariant positions, so
	// the candidate coverage is the color coverage. FXAA adds taps up to four texels away.
	// Alpha to coverage thins the samples of a band around a cutout edge that the depth shader
	// still covers completely; two texels clear that band at every tested resolution.
	const bool bTexelsMatchPixels = lilViewSize == SceneViewSize;
	const int32 Reach = CompositeAAMode == static_cast<uint32>(ElilToonAAType::FXAA) ? 5
		: bFractionalEdgeCoverage ? 2
		: bTexelsMatchPixels ? 0 : 1;
	FIntPoint Radius(Reach, Reach);
	// Above scene resolution several lilToon texels map to one scene pixel; all of them must lie
	// inside the footprint, both for the bilinear tap and for the NoRestore depth seed.
	if (lilViewSize.X > SceneViewSize.X)
	{
		Radius.X = FMath::Max(Radius.X, FMath::DivideAndRoundUp(lilViewSize.X, SceneViewSize.X));
	}
	if (lilViewSize.Y > SceneViewSize.Y)
	{
		Radius.Y = FMath::Max(Radius.Y, FMath::DivideAndRoundUp(lilViewSize.Y, SceneViewSize.Y));
	}
	return Radius.GetMax() <= MaxErosionRadius ? TOptional<FIntPoint>(Radius) : TOptional<FIntPoint>();
}
}

void AddlilToonEarlySceneDepthInstallBeforeBasePass(FRDGBuilder& GraphBuilder)
{
	if (CVarEarlySceneDepthAfterBasePass.GetValueOnRenderThread() != 0)
	{
		return;
	}
	// The mobile renderer calls this hook too, and a graph without lilToon views has no state.
	FlilToonGraphViewResources* State = GraphBuilder.Blackboard.GetMutable<FlilToonGraphViewResources>();
	if (!State || State->Views.IsEmpty())
	{
		return;
	}
	// The hook names no family. A graph that holds views of several families keeps the later
	// install rather than guessing whose base pass is about to run.
	const FSceneViewFamily* Family = nullptr;
	for (const FSceneView* View : State->Views)
	{
		if (!View || !View->bIsViewInfo || !View->Family || (Family && View->Family != Family))
		{
			return;
		}
		Family = View->Family;
	}
	const FScene* Scene = Family->Scene ? Family->Scene->GetRenderScene() : nullptr;
	// The candidate is tested against UE depth and Restore puts back what it saved here, so every
	// opaque UE surface must be in scene depth already. With a partial prepass the base pass
	// still adds depth.
	if (!Scene || (Scene->EarlyZPassMode != DDM_AllOpaque && Scene->EarlyZPassMode != DDM_AllOpaqueNoVelocity) ||
		!DoesBasePassClearGBuffer(*Family))
	{
		return;
	}
	for (FSceneView* View : State->Views)
	{
		FViewInfo& ViewInfo = static_cast<FViewInfo&>(*View);
		// A custom render pass has run its own base pass already.
		if (!ViewInfo.CustomRenderPass)
		{
			AddlilToonEarlySceneDepthInstall(GraphBuilder, ViewInfo, nullptr);
		}
	}
}

void AddlilToonEarlySceneDepthInstall(
	FRDGBuilder& GraphBuilder,
	FViewInfo& View,
	const FRenderTargetBindingSlots* BasePassTargets)
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const ElilToonEarlySceneDepthMode Mode = Settings.EarlySceneDepthMode;
	if (Mode == ElilToonEarlySceneDepthMode::Disabled ||
		!Settings.bCopySceneDepthTolilDepth ||
		Settings.GetDebugViewValue() != 0u ||
		!View.Family ||
		!lilToon::Platform::AllowsEarlySceneDepth(View.GetShaderPlatform()) ||
		IsForwardShadingEnabled(View.GetShaderPlatform()))
	{
		return;
	}
	// Single Layer Water traces against this frame's scene color, taken before the composite:
	// early depth there would pair character depth with background color.
	const FEngineShowFlags& ShowFlags = View.Family->EngineShowFlags;
	if (ShowFlags.PathTracing || ShowFlags.HitProxies || ShowFlags.VisualizeVolumetricLightmap ||
		View.IsInstancedStereo() || View.bIsReflectionCapture || View.bIsPlanarReflection ||
		View.bIsSceneCaptureCube || View.bHasSingleLayerWaterMaterial)
	{
		return;
	}
	// Hair strands patch their own depth into scene depth before PostOpaque. The restore puts
	// back every saved pixel and would erase hair that is in front of the character.
	if (Mode == ElilToonEarlySceneDepthMode::Restore && !View.HairStrandsMeshElements.IsEmpty())
	{
		return;
	}

	const FSceneTextures* SceneTextures = View.GetSceneTexturesChecked();
	FRDGTextureRef SceneDepth = SceneTextures ? SceneTextures->Depth.Target : nullptr;
	// Restore puts the saved value back bit for bit, and NoRestore must never round the shell
	// toward the camera: both need float depth.
	if (!SceneDepth || SceneTextures->Depth.IsSeparate() || !SceneDepth->HasBeenProduced() ||
		(BasePassTargets && BasePassTargets->DepthStencil.GetTexture() != SceneDepth) ||
		GPixelFormats[SceneDepth->Desc.Format].bIs24BitUnormDepthStencil)
	{
		return;
	}

	FlilToonGraphViewResources* State = GraphBuilder.Blackboard.GetMutable<FlilToonGraphViewResources>();
	if (!WilllilToonCompositeBeforeTranslucency(State, View, SceneTextures->Color.Target, SceneDepth) ||
		State->EarlySceneDepthViews.Contains(&View) ||
		State->EarlySceneDepthInstalledViews.Contains(&View) ||
		OverlapsAnotherView(*State, View, SceneDepth))
	{
		return;
	}
	const FlilToonReferenceEnvironmentSettings Reference = AlilToonReferenceEnvironment::GetForScene(View.Family->Scene);
	if (Reference.bEnabled && Reference.bUseBackground)
	{
		return;
	}

	// Resolving the meshes here leaves lights and the pass policy to the late preparation.
	const FlilToonViewRenderContext& Context = GetlilToonGraphMeshContext(GraphBuilder, View);
	const uint8 SampleCount = GetlilToonMSAASampleCount(View.GetFeatureLevel());
	const FlilToonEarlySceneDepthPlan* Plan =
		BuildEarlySceneDepthPlan(GraphBuilder, View, Context, Mode);
	if (!Plan)
	{
		return;
	}

	const FlilToonResolutionInfo Resolution = Get_lilToonResolutionInfo(View);
	const TOptional<FIntPoint> ErosionRadius = GetlilToonEarlySceneDepthErosionRadius(
		GetlilToonCompositeResolveAAMode(View),
		Resolution.ViewRect.Size(),
		View.ViewRect.Size(),
		SampleCount > 1 && Plan->bHasAlphaToCoverageOccluders);
	if (!ErosionRadius.IsSet())
	{
		return;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "lilToon Early Scene Depth%s", BasePassTargets ? TEXT(" (After Base Pass)") : TEXT(""));

	// The same description as lilToon.Depth, released within the hook: the render target pool
	// hands the late pass the same texture, and a transient heap frees the range before Lumen.
	FRDGTextureRef Candidate = GraphBuilder.CreateTexture(
		GetlilToonDepthTargetDesc(SceneDepth->Desc, Resolution.TextureExtent, SampleCount),
		TEXT("lilToon.EarlySceneDepth.Candidate"));
	AddClearDepthStencilPass(GraphBuilder, Candidate, true, 0.0f, true, 0);

	// The candidate must rasterize exactly where the late depth and color passes will.
	FlilToonViewResources CandidateResources;
	CandidateResources.bTemporalIntegration = ResolvelilToonTemporalIntegration(View, SceneTextures->Velocity, Context);
	CandidateResources.SceneViewRect = View.ViewRect;
	CandidateResources.lilTextureExtent = Resolution.TextureExtent;
	CandidateResources.lilViewRect = Resolution.ViewRect;
	CandidateResources.lilDepthMSAA = FRDGTextureMSAA(Candidate);
	// The view uniform takes its sample count from the color target.
	CandidateResources.lilColorMSAA = FRDGTextureMSAA(Candidate);

	const auto AddMeshPass = [&](
		const TCHAR* Name,
		const ElilToonEarlySceneDepthDraw Draw,
		const EEarlySceneDepthClass First,
		const EEarlySceneDepthClass Second)
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthMeshParameters>();
		Parameters->View = MakelilToonPassViewShaderParameters(View, CandidateResources);
		Parameters->InstanceCullingDrawParams.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
		Parameters->InstanceCullingDrawParams.InstanceCulling =
			FInstanceCullingContext::CreateDummyInstanceCullingUniformBuffer(GraphBuilder);
		Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
			Candidate, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad,
			GetlilToonEarlySceneDepthDrawAccess(Draw));

		FMeshPassProcessorRenderState DrawState;
		DrawState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
		DrawState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
		AddDrawDynamicMeshPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon.EarlySceneDepth.%s", Name),
			Parameters,
			View,
			Resolution.ViewRect,
			[&View, &Context, Plan, DrawState, Draw, First, Second](FDynamicPassMeshDrawListContext* DrawContext)
			{
				FlilToonViewLightParameters Lights;
				Lights.EarlySceneDepthDraw = Draw;
				const FScene* Scene = View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
				FlilToonDepthMeshProcessor Processor(
					Scene, View.GetFeatureLevel(), &View, DrawState, Lights, false, false, DrawContext);
				// An outline is drawn with its mesh, in the same state: only occluders have one here.
				FlilToonOutlineMeshProcessor OutlineProcessor(
					Scene, View.GetFeatureLevel(), &View, DrawState, Lights, DrawContext);
				for (int32 MeshIndex = 0; MeshIndex < Context.ResolvedMeshes.Num(); ++MeshIndex)
				{
					const EEarlySceneDepthClass Class = Plan->Classes[MeshIndex];
					if (Class == First || Class == Second)
					{
						Processor.AddResolvedMeshBatch(Context.ResolvedMeshes[MeshIndex].Mesh, ~0ull);
						if (Plan->OutlineOccluders[MeshIndex])
						{
							OutlineProcessor.AddResolvedMeshBatch(Context.ResolvedMeshes[MeshIndex].Mesh, ~0ull);
						}
					}
				}
			});
	};

	if (Mode == ElilToonEarlySceneDepthMode::NoRestore && Plan->bHasStencilReadingOccluders)
	{
		// Where a stencil reader fails, the late pass shows the writer behind it. The shell
		// must not be in front of that writer, so readers only fill samples no other occluder has.
		AddMeshPass(TEXT("Occluders"), ElilToonEarlySceneDepthDraw::MarkingOccluder,
			EEarlySceneDepthClass::Occluder, EEarlySceneDepthClass::Occluder);
		AddMeshPass(TEXT("StencilReadingOccluders"), ElilToonEarlySceneDepthDraw::UnmarkedOccluder,
			EEarlySceneDepthClass::StencilReadingOccluder, EEarlySceneDepthClass::StencilReadingOccluder);
	}
	else
	{
		AddMeshPass(TEXT("Occluders"), ElilToonEarlySceneDepthDraw::Occluder,
			EEarlySceneDepthClass::Occluder, EEarlySceneDepthClass::StencilReadingOccluder);
	}
	if (Plan->bHasHazards)
	{
		AddMeshPass(TEXT("Hazards"), ElilToonEarlySceneDepthDraw::Hazard,
			EEarlySceneDepthClass::Hazard, EEarlySceneDepthClass::Hazard);
	}

	// Mark samples that UE geometry hides: the late pass will not draw lilToon color there.
	AddlilToonSceneDepthAtLilResolutionPass(
		GraphBuilder,
		View,
		CandidateResources,
		SceneDepth,
		FDepthStencilBinding(
			Candidate,
			ERenderTargetLoadAction::ELoad,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthRead_StencilWrite),
		TStaticDepthStencilState<
			false, CF_DepthNear,
			true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
			true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
			0xff, EarlySceneDepthClearStencilBit>::GetRHI(),
		EarlySceneDepthClearStencilBit,
		RDG_EVENT_NAME("lilToon.EarlySceneDepth.SceneOccludedMark"));
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthClearPS::FParameters>();
		Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
			Candidate,
			ERenderTargetLoadAction::ELoad,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilRead);
		TShaderMapRef<FlilToonEarlySceneDepthClearPS> PixelShader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("lilToon.EarlySceneDepth.MarkedClear"),
			PixelShader,
			Parameters,
			Resolution.ViewRect,
			nullptr,
			nullptr,
			TStaticDepthStencilState<
				true, CF_Always,
				true, CF_Equal, SO_Keep, SO_Keep, SO_Keep,
				true, CF_Equal, SO_Keep, SO_Keep, SO_Keep,
				EarlySceneDepthClearStencilBit, 0x00>::GetRHI(),
			EarlySceneDepthClearStencilBit);
	}

	const FIntRect InstallRect = GetOccluderSceneRect(View, Context, *Plan);
	if (InstallRect.Area() <= 0)
	{
		return;
	}
	const auto SetCandidateParameters = [&](FlilToonEarlySceneDepthCandidateParameters& Parameters)
	{
		const FScreenPassTextureViewport SceneViewport(SceneDepth, View.ViewRect);
		const FScreenPassTextureViewport lilViewport(Candidate, Resolution.ViewRect);
		Parameters.SvPositionToLilTextureUV =
			FScreenTransform::ChangeTextureBasisFromTo(SceneViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
			FScreenTransform::ChangeTextureBasisFromTo(lilViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		Parameters.LilTextureExtent = FVector2f(Resolution.TextureExtent);
		Parameters.LilViewRect = FIntVector4(
			Resolution.ViewRect.Min.X, Resolution.ViewRect.Min.Y,
			Resolution.ViewRect.Max.X, Resolution.ViewRect.Max.Y);
		Parameters.ErosionRadius = ErosionRadius.GetValue();
		Parameters.InstallDepthScale = Mode == ElilToonEarlySceneDepthMode::NoRestore ? NoRestoreDepthScale : 1.0f;
		if (SampleCount > 1)
		{
			Parameters.CandidateDepthMS = Candidate;
		}
		else
		{
			Parameters.CandidateDepth = Candidate;
		}
	};

	FRDGTextureRef Backup = nullptr;
	if (Mode == ElilToonEarlySceneDepthMode::Restore)
	{
		FRDGTextureRef& SharedBackup = State->EarlySceneDepthBackups.FindOrAdd(SceneDepth);
		if (!SharedBackup)
		{
			const FLinearColor NotInstalled(-1.0f, -1.0f, -1.0f, -1.0f);
			SharedBackup = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(
					SceneDepth->Desc.Extent, PF_R32_FLOAT, FClearValueBinding(NotInstalled),
					TexCreate_RenderTargetable | TexCreate_ShaderResource),
				TEXT("lilToon.EarlySceneDepth.Backup"));
			AddClearRenderTargetPass(GraphBuilder, SharedBackup, NotInstalled);
		}
		Backup = SharedBackup;

		auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthBackupPS::FParameters>();
		SetCandidateParameters(Parameters->Candidate);
		Parameters->SceneDepthTexture = SceneDepth;
		Parameters->RenderTargets[0] = FRenderTargetBinding(Backup, ERenderTargetLoadAction::ELoad);
		FlilToonEarlySceneDepthBackupPS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonEarlySceneDepthBackupPS::FSamples>(SampleCount);
		TShaderMapRef<FlilToonEarlySceneDepthBackupPS> PixelShader(View.ShaderMap, Permutation);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("lilToon.EarlySceneDepth.Backup"),
			PixelShader,
			Parameters,
			InstallRect);
	}
	{
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthInstallPS::FParameters>();
		SetCandidateParameters(Parameters->Candidate);
		Parameters->BackupTexture = Backup;
		Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
			SceneDepth,
			ERenderTargetLoadAction::ELoad,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilNop);
		FlilToonEarlySceneDepthInstallPS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonEarlySceneDepthInstallPS::FSamples>(SampleCount);
		Permutation.Set<FlilToonEarlySceneDepthInstallPS::FUseBackup>(Backup != nullptr);
		TShaderMapRef<FlilToonEarlySceneDepthInstallPS> PixelShader(View.ShaderMap, Permutation);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("lilToon.EarlySceneDepth.Install"),
			PixelShader,
			Parameters,
			InstallRect,
			TStaticBlendState<CW_NONE>::GetRHI(),
			nullptr,
			// The backup pass already selected exactly the pixels in front of UE depth.
			Backup
				? TStaticDepthStencilState<true, CF_Always>::GetRHI()
				: TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI(),
			0);
		AddResummarizeHTilePass(GraphBuilder, SceneDepth);
	}
	State->EarlySceneDepthInstalledViews.Add(&View);

	AddEarlySceneDepthHZBPasses(GraphBuilder, View, SceneDepth);

	if (Backup)
	{
		FlilToonEarlySceneDepthView& Pending = State->EarlySceneDepthViews.Add(&View);
		Pending.Backup = Backup;
		Pending.Rect = InstallRect;
	}
}

void AddlilToonEarlySceneDepthShadowPages(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	if (CVarEarlySceneDepthShadowPages.GetValueOnRenderThread() == 0)
	{
		return;
	}
	const FlilToonGraphViewResources* State = GraphBuilder.Blackboard.Get<FlilToonGraphViewResources>();
	const FlilToonEarlySceneDepthView* Pending = State ? State->EarlySceneDepthViews.Find(&View) : nullptr;
	// The backup names exactly the pixels early depth wrote.
	if (!Pending || !Pending->Backup || Pending->Rect.Area() <= 0)
	{
		return;
	}
	// Elsewhere nothing reads the pages, and an Unlit G-buffer keeps UE's lighting off these pixels.
	if (!WilllilToonReadEngineVirtualShadowMaps(View))
	{
		return;
	}
	// The adaptive Substrate G-buffer is not the legacy layout this pass writes.
	if (Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(View.GetShaderPlatform()))
	{
		return;
	}
	const FSceneTextures* SceneTextures = View.GetSceneTexturesChecked();
	FRDGTextureRef SceneDepth = SceneTextures ? SceneTextures->Depth.Target : nullptr;
	if (!SceneDepth || !SceneTextures->GBufferA || !SceneTextures->GBufferB ||
		SceneDepth->Desc.NumSamples != 1 || SceneTextures->GBufferA->Desc.NumSamples != 1 ||
		SceneTextures->GBufferB->Desc.NumSamples != 1 ||
		SceneDepth->Desc.Extent != Pending->Backup->Desc.Extent)
	{
		return;
	}

	auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthShadowPagePS::FParameters>();
	Parameters->View = View.ViewUniformBuffer;
	Parameters->EarlyDepthTexture = SceneDepth;
	Parameters->BackupTexture = Pending->Backup;
	Parameters->RenderTargets[0] = FRenderTargetBinding(SceneTextures->GBufferA, ERenderTargetLoadAction::ELoad);
	Parameters->RenderTargets[1] = FRenderTargetBinding(SceneTextures->GBufferB, ERenderTargetLoadAction::ELoad);
	TShaderMapRef<FlilToonEarlySceneDepthShadowPagePS> PixelShader(View.ShaderMap);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("lilToon.EarlySceneDepth.ShadowPages"),
		PixelShader,
		Parameters,
		Pending->Rect,
		// All of GBufferB: a roughness the base pass left at zero would make Lumen trace reflections here.
		TStaticBlendStateWriteMask<CW_RGBA, CW_RGBA>::GetRHI(),
		nullptr,
		TStaticDepthStencilState<false, CF_Always>::GetRHI(),
		0);
}

void AddlilToonEarlySceneDepthRestore(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef CurrentSceneDepth)
{
	FlilToonGraphViewResources* State = GraphBuilder.Blackboard.GetMutable<FlilToonGraphViewResources>();
	FlilToonEarlySceneDepthView Pending;
	if (!State || !State->EarlySceneDepthViews.RemoveAndCopyValue(&View, Pending))
	{
		return;
	}
	if (!CurrentSceneDepth)
	{
		const FSceneTextures* SceneTextures = View.GetSceneTexturesChecked();
		CurrentSceneDepth = SceneTextures ? SceneTextures->Depth.Target : nullptr;
	}
	// The engine may have replaced the depth texture since the hook. The backup addresses pixels,
	// so any single-sample depth target of the same extent takes it.
	if (!ensure(CurrentSceneDepth && Pending.Backup &&
		CurrentSceneDepth->Desc.NumSamples == 1 &&
		CurrentSceneDepth->Desc.Extent == Pending.Backup->Desc.Extent &&
		EnumHasAnyFlags(CurrentSceneDepth->Desc.Flags, TexCreate_DepthStencilTargetable)))
	{
		return;
	}

	auto* Parameters = GraphBuilder.AllocParameters<FlilToonEarlySceneDepthRestorePS::FParameters>();
	Parameters->BackupTexture = Pending.Backup;
	Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		CurrentSceneDepth,
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilNop);
	TShaderMapRef<FlilToonEarlySceneDepthRestorePS> PixelShader(View.ShaderMap);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("lilToon.EarlySceneDepth.Restore"),
		PixelShader,
		Parameters,
		Pending.Rect,
		TStaticBlendState<CW_NONE>::GetRHI(),
		nullptr,
		TStaticDepthStencilState<true, CF_Always>::GetRHI(),
		0);
	AddResummarizeHTilePass(GraphBuilder, CurrentSceneDepth);
}
