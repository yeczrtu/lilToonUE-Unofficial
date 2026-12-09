#include "lilToonLookLUT.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderResource.h"
#include "RendererInterface.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonCompositePass.h"
#include "lilToonFilmLUT.h"
#include "lilToonPipelineOutput.h"
#include "lilToonPlatformSupport.h"
#include "lilToonRendererSettingsSnapshot.h"

namespace
{
constexpr int32 LookLUTGroupSize = 4;

// The Toon Look table reaches mesh shaders through the environment atlas
// (lilToonEnvironmentBindings.cpp), so the passes are only needed where that atlas exists;
// the composite reads the inverse of the film curve directly.
bool ShouldCompileLookLUTShader(const FGlobalShaderPermutationParameters& Parameters)
{
	return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
		!IsMobilePlatform(Parameters.Platform) &&
		IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
}

void SetLookLUTCompilationEnvironment(FShaderCompilerEnvironment& OutEnvironment)
{
	OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), LookLUTGroupSize);
}
}

/** Display color -> film curve input, with the solver's residual in alpha. */
class FlilToonLookInverseCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonLookInverseCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonLookInverseCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER(uint32, LookLUTSize)
		SHADER_PARAMETER(float, LookLUTInvSizeMinusOne)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, RWLookLUT)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileLookLUTShader(Parameters);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		SetLookLUTCompilationEnvironment(OutEnvironment);
	}
};

/** Authored display color -> look target at the reference exposure. */
class FlilToonLookTargetCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonLookTargetCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonLookTargetCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER(FVector3f, LookParameters)
		SHADER_PARAMETER(uint32, LookLUTSize)
		SHADER_PARAMETER(float, LookLUTInvSizeMinusOne)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LookInverseLUT)
		SHADER_PARAMETER_SAMPLER(SamplerState, LookInverseLUTSampler)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, RWLookLUT)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileLookLUTShader(Parameters);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		SetLookLUTCompilationEnvironment(OutEnvironment);
	}
};

/** Authored display color -> film curve input, per exposure region. */
class FlilToonLookComposeCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonLookComposeCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonLookComposeCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER(FVector4f, LookExposures)
		SHADER_PARAMETER(uint32, LookLUTSize)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LookInverseLUT)
		SHADER_PARAMETER_SAMPLER(SamplerState, LookInverseLUTSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, LookTargetLUT)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, RWLookLUT)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileLookLUTShader(Parameters);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		SetLookLUTCompilationEnvironment(OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonLookInverseCS, "/Plugin/lilToonUE/Private/lilToonLookLUT.usf", "InverseCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonLookTargetCS, "/Plugin/lilToonUE/Private/lilToonLookLUT.usf", "TargetCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FlilToonLookComposeCS, "/Plugin/lilToonUE/Private/lilToonLookLUT.usf", "ComposeCS", SF_Compute);

namespace lilToon::Renderer::Private
{
namespace
{
// Texels per axis. The tables are smooth in sqrt(color); at this size their interpolation
// error stays below a just noticeable difference.
constexpr int32 LookLUTSize = 32;
// Exposure regions of the composed table (lilToonLookLUT.h).
constexpr int32 LookLUTRegions = 3;

// What the inverse table depends on. Only 4-byte members, so it compares as memory.
struct FLookFilmKey
{
	float FilmSlope = 0.0f;
	float FilmToe = 0.0f;
	float FilmShoulder = 0.0f;
	float FilmBlackClip = 0.0f;
	float FilmWhiteClip = 0.0f;
	float BlueCorrection = 0.0f;
	float ExpandGamut = 0.0f;
	float ToneCurveAmount = 0.0f;
	int32 FilmLUTSize = 0;

	bool operator==(const FLookFilmKey& Other) const
	{
		return FMemory::Memcmp(this, &Other, sizeof(FLookFilmKey)) == 0;
	}
};

// Tables kept across frames, per film curve. A few entries cover views with different film
// curves, such as editor viewports and scene captures.
class FLookLUTCache : public FRenderResource
{
public:
	struct FEntry
	{
		FLookFilmKey Film;
		TRefCountPtr<IPooledRenderTarget> Inverse;
		// Look settings the target table was baked with: white intensity, punch, vibrance.
		FVector3f Look = FVector3f::ZeroVector;
		TRefCountPtr<IPooledRenderTarget> Target;
		// Exposures the composed table was made for.
		FVector3f Exposures = FVector3f::ZeroVector;
		TRefCountPtr<IPooledRenderTarget> Composed;
		uint64 LastUsedFrame = 0;
		bool bAssigned = false;
	};

	static constexpr int32 Capacity = 4;
	FEntry Entries[Capacity];

	FEntry* Find(const FLookFilmKey& Film)
	{
		for (FEntry& Entry : Entries)
		{
			if (Entry.bAssigned && Entry.Film == Film) return &Entry;
		}
		return nullptr;
	}

	/**
	 * A free entry, or the least recently used one. Null when every entry was used this
	 * frame: a render graph of this frame may still be about to store its tables in them.
	 */
	FEntry* Assign(const FLookFilmKey& Film, uint64 Frame)
	{
		FEntry* Chosen = nullptr;
		for (FEntry& Entry : Entries)
		{
			if (!Entry.bAssigned)
			{
				Chosen = &Entry;
				break;
			}
			if (Entry.LastUsedFrame != Frame && (!Chosen || Entry.LastUsedFrame < Chosen->LastUsedFrame))
			{
				Chosen = &Entry;
			}
		}
		if (Chosen)
		{
			*Chosen = FEntry();
			Chosen->Film = Film;
			Chosen->bAssigned = true;
		}
		return Chosen;
	}

	virtual void ReleaseRHI() override
	{
		for (FEntry& Entry : Entries)
		{
			Entry = FEntry();
		}
	}
};

TGlobalResource<FLookLUTCache> GLookLUTCache;

// Tables already resolved in this render graph. A table made in this graph reaches the
// cache only when the graph executes, so later requests of the same graph reuse its texture.
struct FLookLUTGraphCache
{
	// Per film curve.
	struct FFilmEntry
	{
		FLookFilmKey Film;
		FRDGTextureRef Inverse = nullptr;
		FLookLUTCache::FEntry* Persistent = nullptr;
		// Baked in this graph: tables the cache made from the previous inverse are stale.
		bool bBakedInverse = false;
	};

	// Per film curve and look settings.
	struct FEntry
	{
		FLookFilmKey Film;
		FVector3f Look = FVector3f::ZeroVector;
		FRDGTextureRef Inverse = nullptr;
		FRDGTextureRef Target = nullptr;
		FLookLUTCache::FEntry* Persistent = nullptr;
		// The composed table of this graph is newer than the one the cache holds.
		bool bComposedInGraph = false;
		TArray<TPair<FVector3f, FRDGTextureRef>, TInlineAllocator<2>> Composed;
	};

	TArray<FFilmEntry, TInlineAllocator<2>> Films;
	TArray<FEntry, TInlineAllocator<2>> Entries;
};

FRDGTextureRef CreateLookLUTTexture(FRDGBuilder& GraphBuilder, int32 Depth, const TCHAR* Name)
{
	return GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create3D(FIntVector(LookLUTSize, LookLUTSize, Depth), PF_FloatRGBA, FClearValueBinding::None,
			TexCreate_ShaderResource | TexCreate_UAV),
		Name);
}

FIntVector GetLookLUTGroupCount(int32 Depth)
{
	return FIntVector(
		FMath::DivideAndRoundUp(LookLUTSize, LookLUTGroupSize),
		FMath::DivideAndRoundUp(LookLUTSize, LookLUTGroupSize),
		FMath::DivideAndRoundUp(Depth, LookLUTGroupSize));
}

FRHISamplerState* GetLookLUTSampler()
{
	return TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
}

FlilToonTonemapCompensationInputs GatherLookLUTInputs(const FViewInfo& View)
{
	return GatherlilToonTonemapCompensationInputs(
		View, GetlilToonRendererSettingsSnapshot_RenderThread().CompositeLocation);
}

// The inputs of the forward model the tables are solved against.
FLookFilmKey GetLookFilmKey(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FlilToonTonemapCompensationInputs& Inputs)
{
	const FPostProcessSettings& Settings = View.FinalPostProcessSettings;
	FLookFilmKey Film;
	Film.FilmSlope = Settings.FilmSlope;
	Film.FilmToe = Settings.FilmToe;
	Film.FilmShoulder = Settings.FilmShoulder;
	Film.FilmBlackClip = Settings.FilmBlackClip;
	Film.FilmWhiteClip = Settings.FilmWhiteClip;
	Film.BlueCorrection = Inputs.BlueCorrection;
	Film.ExpandGamut = Inputs.ExpandGamut;
	Film.ToneCurveAmount = Inputs.ToneCurveAmount;
	Film.FilmLUTSize = GetlilToonFilmLUT(GraphBuilder, View)->Desc.Depth;
	return Film;
}

// The inverse table of a film curve: the one this graph already resolved, the one the cache
// holds, or a new bake. Returned by value: the graph's entries move when one is added.
FLookLUTGraphCache::FFilmEntry GetFilmInverseLUT(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, const FLookFilmKey& Film)
{
	FLookLUTGraphCache& GraphCache = GraphBuilder.Blackboard.GetOrCreate<FLookLUTGraphCache>();
	for (const FLookLUTGraphCache::FFilmEntry& Entry : GraphCache.Films)
	{
		if (Entry.Film == Film) return Entry;
	}

	FLookLUTGraphCache::FFilmEntry& Entry = GraphCache.Films.AddDefaulted_GetRef();
	Entry.Film = Film;

	const uint64 Frame = GFrameCounterRenderThread;
	FLookLUTCache::FEntry* Persistent = GLookLUTCache.Find(Film);
	if (!Persistent) Persistent = GLookLUTCache.Assign(Film, Frame);
	if (Persistent) Persistent->LastUsedFrame = Frame;
	Entry.Persistent = Persistent;

	if (Persistent && Persistent->Inverse.IsValid())
	{
		Entry.Inverse = GraphBuilder.RegisterExternalTexture(Persistent->Inverse, TEXT("lilToon.LookInverseLUT"));
		return Entry;
	}

	Entry.Inverse = CreateLookLUTTexture(GraphBuilder, LookLUTSize, TEXT("lilToon.LookInverseLUT"));
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonLookInverseCS::FParameters>();
	SetlilToonFilmLUTParameters(GraphBuilder, View, Parameters->FilmLUT);
	Parameters->LookLUTSize = LookLUTSize;
	Parameters->LookLUTInvSizeMinusOne = 1.0f / static_cast<float>(LookLUTSize - 1);
	Parameters->RWLookLUT = GraphBuilder.CreateUAV(Entry.Inverse);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilToon LookLUT Inverse %d", LookLUTSize),
		TShaderMapRef<FlilToonLookInverseCS>(View.ShaderMap),
		Parameters,
		GetLookLUTGroupCount(LookLUTSize));
	if (Persistent) GraphBuilder.QueueTextureExtraction(Entry.Inverse, &Persistent->Inverse);
	Entry.bBakedInverse = true;
	return Entry;
}
}
}

RDG_REGISTER_BLACKBOARD_STRUCT(lilToon::Renderer::Private::FLookLUTGraphCache);

namespace lilToon::Renderer::Private
{
// The passes are compiled where ShouldCompileLookLUTShader holds.
static bool SupportsLookLUT(const FViewInfo& View)
{
	const EShaderPlatform Platform = View.GetShaderPlatform();
	return lilToon::Platform::SupportsDedicatedRendering(Platform) && !IsMobilePlatform(Platform) &&
		View.GetFeatureLevel() >= ERHIFeatureLevel::SM5;
}

FRDGTextureRef GetlilToonFilmInverseLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	if (!SupportsLookLUT(View))
	{
		return nullptr;
	}
	return GetFilmInverseLUT(GraphBuilder, View, GetLookFilmKey(GraphBuilder, View, GatherLookLUTInputs(View))).Inverse;
}

bool UseslilToonFilmInverseLUT(const FViewInfo& View)
{
	const uint32 Mode = GatherLookLUTInputs(View).Mode;
	return Mode == static_cast<uint32>(ElilToonPreTonemapCompositeMode::AdaptiveOkLCh) ||
		Mode == static_cast<uint32>(ElilToonPreTonemapCompositeMode::ToonLook);
}

FRDGTextureRef GetlilToonLookLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	const FlilToonTonemapCompensationInputs Inputs = GatherLookLUTInputs(View);
	if (Inputs.Mode != static_cast<uint32>(ElilToonPreTonemapCompositeMode::ToonLook) || !SupportsLookLUT(View))
	{
		return nullptr;
	}

	const FLookFilmKey Film = GetLookFilmKey(GraphBuilder, View, Inputs);
	const FVector3f Look(Inputs.LookWhiteIntensity, Inputs.LookPunch, Inputs.LookVibrance);

	// Exposure of each region relative to the exposure its shading assumed, as the mesh
	// shaders define it (lilToonPipelineOutput.ush), followed by the configured amount.
	const float BuiltInShadingExposure = FMath::Exp2(-GetlilToonReferenceIlluminanceOffsetEV(View));
	const float HDRPShadingExposure = GetlilToonCameraExposureScale(View);
	const auto FollowedExposure = [&Inputs](float ShadingExposure)
	{
		const float Relative = Inputs.GlobalExposure / FMath::Max(ShadingExposure, 1.0e-8f);
		return FMath::Pow(FMath::Clamp(Relative, 1.0e-8f, 1.0e8f), Inputs.LookExposureFollow);
	};
	const FVector3f Exposures(
		FollowedExposure(BuiltInShadingExposure), FollowedExposure(1.0f), FollowedExposure(HDRPShadingExposure));

	FLookLUTGraphCache& GraphCache = GraphBuilder.Blackboard.GetOrCreate<FLookLUTGraphCache>();
	FLookLUTGraphCache::FEntry* GraphEntry = nullptr;
	for (FLookLUTGraphCache::FEntry& Entry : GraphCache.Entries)
	{
		if (Entry.Film == Film && Entry.Look == Look)
		{
			GraphEntry = &Entry;
			break;
		}
	}

	if (!GraphEntry)
	{
		// Inverse of the film curve.
		const FLookLUTGraphCache::FFilmEntry FilmEntry = GetFilmInverseLUT(GraphBuilder, View, Film);
		const bool bBakedInverse = FilmEntry.bBakedInverse;
		FLookLUTCache::FEntry* Persistent = FilmEntry.Persistent;

		GraphEntry = &GraphCache.Entries.AddDefaulted_GetRef();
		GraphEntry->Film = Film;
		GraphEntry->Look = Look;
		GraphEntry->Persistent = Persistent;
		GraphEntry->Inverse = FilmEntry.Inverse;

		// Look target at the reference exposure.
		if (Persistent && !bBakedInverse && Persistent->Target.IsValid() && Persistent->Look == Look)
		{
			GraphEntry->Target = GraphBuilder.RegisterExternalTexture(Persistent->Target, TEXT("lilToon.LookTargetLUT"));
		}
		else
		{
			GraphEntry->Target = CreateLookLUTTexture(GraphBuilder, LookLUTSize, TEXT("lilToon.LookTargetLUT"));
			auto* Parameters = GraphBuilder.AllocParameters<FlilToonLookTargetCS::FParameters>();
			SetlilToonFilmLUTParameters(GraphBuilder, View, Parameters->FilmLUT);
			Parameters->LookParameters = Look;
			Parameters->LookLUTSize = LookLUTSize;
			Parameters->LookLUTInvSizeMinusOne = 1.0f / static_cast<float>(LookLUTSize - 1);
			Parameters->LookInverseLUT = GraphEntry->Inverse;
			Parameters->LookInverseLUTSampler = GetLookLUTSampler();
			Parameters->RWLookLUT = GraphBuilder.CreateUAV(GraphEntry->Target);
			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("lilToon LookLUT Target %d", LookLUTSize),
				TShaderMapRef<FlilToonLookTargetCS>(View.ShaderMap),
				Parameters,
				GetLookLUTGroupCount(LookLUTSize));
			if (Persistent)
			{
				GraphBuilder.QueueTextureExtraction(GraphEntry->Target, &Persistent->Target);
				Persistent->Look = Look;
				// The composed table the cache holds was made from the previous target.
				Persistent->Composed.SafeRelease();
			}
		}
	}

	// Composed table for this view's exposures.
	for (const TPair<FVector3f, FRDGTextureRef>& Composed : GraphEntry->Composed)
	{
		if (Composed.Key == Exposures) return Composed.Value;
	}

	FLookLUTCache::FEntry* Persistent = GraphEntry->Persistent;
	FRDGTextureRef Composed = nullptr;
	if (Persistent && !GraphEntry->bComposedInGraph && Persistent->Composed.IsValid() && Persistent->Exposures == Exposures)
	{
		Composed = GraphBuilder.RegisterExternalTexture(Persistent->Composed, TEXT("lilToon.LookLUT"));
	}
	else
	{
		const int32 Depth = LookLUTSize * LookLUTRegions;
		Composed = CreateLookLUTTexture(GraphBuilder, Depth, TEXT("lilToon.LookLUT"));
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonLookComposeCS::FParameters>();
		SetlilToonFilmLUTParameters(GraphBuilder, View, Parameters->FilmLUT);
		Parameters->LookExposures = FVector4f(Exposures.X, Exposures.Y, Exposures.Z, 1.0f);
		Parameters->LookLUTSize = LookLUTSize;
		Parameters->LookInverseLUT = GraphEntry->Inverse;
		Parameters->LookInverseLUTSampler = GetLookLUTSampler();
		Parameters->LookTargetLUT = GraphEntry->Target;
		Parameters->RWLookLUT = GraphBuilder.CreateUAV(Composed);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("lilToon LookLUT Compose"),
			TShaderMapRef<FlilToonLookComposeCS>(View.ShaderMap),
			Parameters,
			GetLookLUTGroupCount(Depth));
		if (Persistent)
		{
			GraphBuilder.QueueTextureExtraction(Composed, &Persistent->Composed);
			Persistent->Exposures = Exposures;
			GraphEntry->bComposedInGraph = true;
		}
	}
	GraphEntry->Composed.Emplace(Exposures, Composed);
	return Composed;
}

void SetlilToonFilmInverseLUTParameters(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, bool bForce, FlilToonFilmInverseLUTParameters& OutParameters)
{
	FRDGTextureRef LUT = bForce || UseslilToonFilmInverseLUT(View) ? GetlilToonFilmInverseLUT(GraphBuilder, View) : nullptr;
	OutParameters.TonemapCompFilmInverseLUT = LUT ? LUT : FRDGSystemTextures::Get(GraphBuilder).VolumetricBlack;
	OutParameters.TonemapCompFilmInverseLUTSampler = GetLookLUTSampler();
	OutParameters.TonemapCompFilmInverseLUTSize = LUT ? static_cast<float>(LUT->Desc.Depth) : 0.0f;
}

int32 GetlilToonViewLookRegion()
{
	// The regions follow Get_lilToon_LookRegion; a view's materials shade with its project pipeline.
	return GetlilToonRendererSettingsSnapshot_RenderThread().RenderPipeline == ElilToonRenderPipeline::HDRP ? 2 : 0;
}

void SetlilToonLookWhiteParameters(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, FlilToonLookWhiteParameters& OutParameters)
{
	FRDGTextureRef LUT = GetlilToonLookLUT(GraphBuilder, View);
	if (!LUT)
	{
		OutParameters.TonemapCompLookLUT = FRDGSystemTextures::Get(GraphBuilder).VolumetricBlack;
		OutParameters.TonemapCompLookWhiteTexel = FIntVector4(0, 0, 0, 0);
		return;
	}
	// Authored white is the last texel of each axis of its region (axes sqrt(color)).
	const int32 Size = LUT->Desc.Extent.X;
	const int32 Region = GetlilToonViewLookRegion();
	OutParameters.TonemapCompLookLUT = LUT;
	OutParameters.TonemapCompLookWhiteTexel = FIntVector4(Size - 1, Size - 1, Region * Size + Size - 1, 1);
}
}
