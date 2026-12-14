#include "lilToonEnvironmentBindings.h"

#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneShaderData.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "StereoRendering.h"
#include "SystemTextures.h"
#include "lilToonFilmLUT.h"
#include "lilToonLookLUT.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonEnvironmentShaderParameters, "lilToonEnvironment");

// UE's distant sky light LUT (View.DistantSkyLightLutBufferSRV), read for height
// fog over a Sky Atmosphere: UE 5.8 views it as a structured buffer, UE 5.9 as a
// typed float4 buffer. The atlas pass declares the matching type, since binding
// one kind of view to the other kind of shader resource is undefined.
#define LIL_FOG_SKY_TYPED_BUFFER (!UE_VERSION_OLDER_THAN(5, 9, 0))

class FlilToonPrepareEnvironmentAtlasCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonPrepareEnvironmentAtlasCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonPrepareEnvironmentAtlasCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FIntPoint, AtlasSize)
		SHADER_PARAMETER(FIntVector4, ReferenceAtlasRect)
		SHADER_PARAMETER(FVector4f, SkyColorAndEnabled)
		SHADER_PARAMETER(FVector4f, SkyColorAndEnabledISR)
		SHADER_PARAMETER_SRV(StructuredBuffer<float4>, SkySH)
		SHADER_PARAMETER_SRV(StructuredBuffer<float4>, SkySHISR)
#if LIL_FOG_SKY_TYPED_BUFFER
		SHADER_PARAMETER_SRV(Buffer<float4>, FogSky)
		SHADER_PARAMETER_SRV(Buffer<float4>, FogSkyISR)
#else
		SHADER_PARAMETER_SRV(StructuredBuffer<float4>, FogSky)
		SHADER_PARAMETER_SRV(StructuredBuffer<float4>, FogSkyISR)
#endif
		SHADER_PARAMETER(FVector2f, FogSkyEnabled)
		SHADER_PARAMETER(FIntVector, EyeTextureSize)
		SHADER_PARAMETER(FIntPoint, EyeAtlasOrigin)
		SHADER_PARAMETER(uint32, EyeTilesPerRow)
		SHADER_PARAMETER(FIntVector, EyeISRTextureSize)
		SHADER_PARAMETER(FIntPoint, EyeISRAtlasOrigin)
		SHADER_PARAMETER(uint32, EyeISRTilesPerRow)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, EyeHistory0)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, EyeHistory1)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, EyeISRHistory0)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, EyeISRHistory1)
		SHADER_PARAMETER(FIntVector, FogTextureSize)
		SHADER_PARAMETER(FIntPoint, FogAtlasOrigin)
		SHADER_PARAMETER(uint32, FogTilesPerRow)
		SHADER_PARAMETER(FIntVector, FogISRTextureSize)
		SHADER_PARAMETER(FIntPoint, FogISRAtlasOrigin)
		SHADER_PARAMETER(uint32, FogISRTilesPerRow)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, FogVolume)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, FogISRVolume)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReferenceShadowAtlas)
		SHADER_PARAMETER(int32, FilmLUTSize)
		SHADER_PARAMETER(FIntPoint, FilmLUTAtlasOrigin)
		SHADER_PARAMETER(uint32, FilmLUTTilesPerRow)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, FilmLUT)
		SHADER_PARAMETER(int32, LookLUTSize)
		SHADER_PARAMETER(int32, LookLUTDepth)
		SHADER_PARAMETER(FIntPoint, LookLUTAtlasOrigin)
		SHADER_PARAMETER(uint32, LookLUTTilesPerRow)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LookLUT)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWEnvironmentAtlas)
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform) &&
			IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LIL_FOG_SKY_TYPED_BUFFER"), LIL_FOG_SKY_TYPED_BUFFER ? 1 : 0);
	}
};
IMPLEMENT_GLOBAL_SHADER(FlilToonPrepareEnvironmentAtlasCS,
	"/Plugin/lilToonUE/Private/lilToonEnvironmentAtlas.usf", "MainCS", SF_Compute);

namespace lilToon::Renderer::Private
{
namespace
{
struct FEnvironmentEyeSources
{
	FlilToonEnvironmentEyeShaderParameters Parameters;
	FRDGTextureRef History0 = nullptr;
	FRDGTextureRef History1 = nullptr;
	FRDGTextureRef FogVolume = nullptr;
	FRHIShaderResourceView* SkySH = nullptr;
	FRHIShaderResourceView* FogSky = nullptr;
	FVector4f SkyColorAndEnabled = FVector4f(0, 0, 0, 0);

	bool Matches(const FEnvironmentEyeSources& Other) const
	{
		return History0 == Other.History0 && History1 == Other.History1 && FogVolume == Other.FogVolume &&
			SkySH == Other.SkySH && FogSky == Other.FogSky &&
			SkyColorAndEnabled == Other.SkyColorAndEnabled && Parameters.VolumeEnabled == Other.Parameters.VolumeEnabled;
	}
};

struct FEnvironmentAtlasCacheEntry
{
	const FViewInfo* View = nullptr;
	bool bPrepared = false;
	bool bDirectFog = false;
	FRDGTextureRef FilmLUT = nullptr;
	FRDGTextureRef LookLUT = nullptr;
	FEnvironmentEyeSources Eye;
	FEnvironmentEyeSources EyeISR;
	FRDGTextureRef ReferenceShadowAtlas = nullptr;
	TRDGUniformBufferRef<FlilToonEnvironmentShaderParameters> UniformBuffer = nullptr;
};

struct FEnvironmentAtlasGraphCache
{
	TArray<FEnvironmentAtlasCacheEntry> Entries;
};
}
}

RDG_REGISTER_BLACKBOARD_STRUCT(lilToon::Renderer::Private::FEnvironmentAtlasGraphCache);

namespace lilToon::Renderer::Private
{
namespace
{

bool IslilToonLumenGIRequested(const FViewInfo& View)
{
	if (!View.Family ||
		View.FinalPostProcessSettings.DynamicGlobalIlluminationMethod != EDynamicGlobalIlluminationMethod::Lumen)
	{
		return false;
	}
	const FEngineShowFlags& Flags = View.Family->EngineShowFlags;
	return Flags.Lighting && Flags.GlobalIllumination && Flags.LumenGlobalIllumination &&
		!Flags.PathTracing && !Flags.RayTracingDebug;
}

const FViewInfo& GetlilToonLumenVolumeOwner(const FViewInfo& View)
{
	// The main getter calls non-exported ShouldUseStereoLumenOptimizations.
	// UE 5.8 implements that policy with this public CVar and primary getter.
	if (View.bIsInstancedStereoEnabled && IStereoRendering::IsASecondaryPass(View.StereoPass))
	{
		// This is an FAutoConsoleVariableRef, not owned TConsoleVariableData.
		// GetInt reads the registered render-thread-safe reference value.
		const IConsoleVariable* StereoOptimizations =
			IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.StereoOptimizations"));
		if (StereoOptimizations && StereoOptimizations->GetInt() != 0)
		{
			if (const FViewInfo* PrimaryView = View.GetPrimaryView()) return *PrimaryView;
		}
	}
	return View;
}

// No GI volume, fog volume or sky: what a pass that does not consume the environment sees.
FEnvironmentEyeSources GetlilToonEmptyEnvironmentEyeSources()
{
	FEnvironmentEyeSources Sources;
	auto& Parameters = Sources.Parameters;
	FMemory::Memzero(Parameters);
	Parameters.TranslatedWorldToVolumeClip = FMatrix44f::Identity;
	Parameters.ScreenToResourceUV = FVector2f(1.0f, 1.0f);
	Parameters.ScreenToResourceMaxUV = FVector2f(1.0f, 1.0f);
	Parameters.VolumeTilesPerRow = 1;
	Parameters.Fog.TranslatedWorldToClip = FMatrix44f::Identity;
	Parameters.Fog.TilesPerRow = 1;
	Sources.SkySH = GIdentityPrimitiveBuffer.SkyIrradianceEnvironmentMapSRV;
	return Sources;
}

FEnvironmentEyeSources GetlilToonEnvironmentEyeSources(const FViewInfo& ReceiverView)
{
	FEnvironmentEyeSources Sources = GetlilToonEmptyEnvironmentEyeSources();
	auto& Parameters = Sources.Parameters;
	if (ReceiverView.CachedViewUniformShaderParameters)
	{
		const auto& ViewParameters = *ReceiverView.CachedViewUniformShaderParameters;
		// Fog is independent of Lumen and must use this eye's current-frame
		// integrated scattering. Preserve the original view mapping before the
		// lilToon raster view changes resolution or MSAA.
		FRDGTextureRef FogVolume = ReceiverView.VolumetricFogResources.IntegratedLightScatteringTexture;
		if (FogVolume && FogVolume->Desc.Extent.X > 0 && FogVolume->Desc.Extent.Y > 0 &&
			FogVolume->Desc.Depth > 0 && ViewParameters.VolumetricFogInvGridSize.Z > 0.0f &&
			ViewParameters.VolumetricFogMaxDistance > 0.0f)
		{
			Sources.FogVolume = FogVolume;
			auto& Fog = Parameters.Fog;
			Fog.Enabled = 1.0f;
			Fog.TranslatedWorldToClip = FMatrix44f(ReceiverView.ViewMatrices.GetTranslatedViewMatrix() *
				ReceiverView.ViewMatrices.ComputeProjectionNoAAMatrix());
			Fog.GridZParams = ViewParameters.VolumetricFogGridZParams;
			Fog.InvGridSizeZ = ViewParameters.VolumetricFogInvGridSize.Z;
			Fog.ScreenToResourceUV = ViewParameters.VolumetricFogScreenToResourceUV;
			Fog.UVMax = ViewParameters.VolumetricFogUVMax;
			Fog.TextureSize = FIntVector(FogVolume->Desc.Extent.X, FogVolume->Desc.Extent.Y, FogVolume->Desc.Depth);
			Fog.MaxDistance = ViewParameters.VolumetricFogMaxDistance;
			Fog.StartDistance = ReceiverView.VolumetricFogStartDistance;
			Fog.OneOverPreExposure = ViewParameters.OneOverPreExposure;
		}
		Sources.FogSky = ViewParameters.DistantSkyLightLutBufferSRV;
		if (ViewParameters.SkyIrradianceEnvironmentMap) Sources.SkySH = ViewParameters.SkyIrradianceEnvironmentMap;
		const FLinearColor Color = ViewParameters.SkyLightColor;
		// With no SkyLight UE's identity SRV may contain uninitialized values.
		// The GPU must branch before reading it, not multiply those values by zero.
		if (ViewParameters.SkyIrradianceEnvironmentMap &&
			Sources.SkySH != GIdentityPrimitiveBuffer.SkyIrradianceEnvironmentMapSRV.GetReference() &&
			ViewParameters.SkyLightAffectGlobalIlluminationFlag > 0.0f &&
			FMath::IsFinite(Color.R) && FMath::IsFinite(Color.G) && FMath::IsFinite(Color.B) &&
			(Color.R > 0.0f || Color.G > 0.0f || Color.B > 0.0f))
		{
			Sources.SkyColorAndEnabled = FVector4f(
				FMath::Max(Color.R, 0.0f), FMath::Max(Color.G, 0.0f), FMath::Max(Color.B, 0.0f), 1.0f);
		}
	}
	if (!IslilToonLumenGIRequested(ReceiverView)) return Sources;
	Parameters.VolumeEnabled = -1.0f;
	const FViewInfo& OwnerView = GetlilToonLumenVolumeOwner(ReceiverView);
	if (!IslilToonLumenGIRequested(OwnerView)) return Sources;
	// The own-volume getter is non-const; this does not modify its contents.
	const FLumenTranslucencyGIVolume& Volume =
		const_cast<FViewInfo&>(OwnerView).GetOwnLumenTranslucencyGIVolume();
	if (!Volume.HistoryTexture0 || !Volume.HistoryTexture1 ||
		Volume.GridSize.X <= 0 || Volume.GridSize.Y <= 0 || Volume.GridSize.Z <= 0) return Sources;
	const auto& Desc = Volume.HistoryTexture0->Desc;
	const auto& Desc1 = Volume.HistoryTexture1->Desc;
	if (Desc.Extent != Desc1.Extent || Desc.Depth != Desc1.Depth ||
		Desc.Extent.X <= 0 || Desc.Extent.Y <= 0 || Desc.Depth == 0) return Sources;
	Parameters.VolumeEnabled = 1.0f;
	// Volume cells use the owner's original no-AA view, not lilToon's resized
	// raster view. Positions arrive translated by the receiving eye.
	Parameters.TranslatedWorldToVolumeClip = FMatrix44f(
		OwnerView.ViewMatrices.GetTranslatedViewMatrix() * OwnerView.ViewMatrices.ComputeProjectionNoAAMatrix());
	Parameters.TranslatedWorldOffset = FVector3f(
		OwnerView.ViewMatrices.GetPreViewTranslation() - ReceiverView.ViewMatrices.GetPreViewTranslation());
	Parameters.GridZParams = FVector3f(Volume.GridZParams);
	Parameters.GridSize = Volume.GridSize;
	Parameters.ScreenToResourceUV = Volume.ScreenToResourceUV;
	Parameters.ScreenToResourceMaxUV = Volume.ScreenToResourceMaxUV;
	Parameters.HistoryTextureSize = FIntVector(Desc.Extent.X, Desc.Extent.Y, Desc.Depth);
	// These histories contain this frame's filtered, already un-preexposed SH.
	// A valid black volume is valid lighting and never selects Sky instead.
	Sources.History0 = Volume.HistoryTexture0;
	Sources.History1 = Volume.HistoryTexture1;
	return Sources;
}

int32 LayoutlilToonVolume(FEnvironmentEyeSources& Sources, int32 Width, int32 CursorY)
{
	if (!Sources.History0) return CursorY;
	auto& Parameters = Sources.Parameters;
	const FIntVector Size = Parameters.HistoryTextureSize;
	Parameters.VolumeAtlasOrigin = FIntPoint(0, CursorY);
	Parameters.VolumeTilesPerRow = FMath::Min(Size.Z, Width / (2 * Size.X));
	check(Parameters.VolumeTilesPerRow > 0);
	return CursorY + FMath::DivideAndRoundUp(Size.Z, static_cast<int32>(Parameters.VolumeTilesPerRow)) * Size.Y;
}

int32 LayoutlilToonFogVolume(FEnvironmentEyeSources& Sources, int32 Width, int32 CursorY)
{
	if (!Sources.FogVolume) return CursorY;
	auto& Fog = Sources.Parameters.Fog;
	Fog.AtlasOrigin = FIntPoint(0, CursorY);
	Fog.TilesPerRow = FMath::Min(Fog.TextureSize.Z, Width / Fog.TextureSize.X);
	check(Fog.TilesPerRow > 0);
	return CursorY + FMath::DivideAndRoundUp(Fog.TextureSize.Z, static_cast<int32>(Fog.TilesPerRow)) * Fog.TextureSize.Y;
}

// One Size x Size tile per slice of a table with Depth slices; returns the cursor below it.
int32 LayoutlilToonLUT(int32 Size, int32 Depth, FIntPoint& OutOrigin, uint32& OutTilesPerRow, int32 Width, int32 CursorY)
{
	if (Size <= 0 || Depth <= 0) return CursorY;
	OutOrigin = FIntPoint(0, CursorY);
	OutTilesPerRow = FMath::Min(Depth, Width / Size);
	check(OutTilesPerRow > 0);
	return CursorY + FMath::DivideAndRoundUp(Depth, static_cast<int32>(OutTilesPerRow)) * Size;
}
}

TRDGUniformBufferRef<FlilToonEnvironmentShaderParameters> CreatelilToonEnvironmentUniformBuffer(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef ReferenceShadowAtlas, bool bPrepareEnvironment,
	bool bNeedFilmLUT)
{
	// Every color pass needs the film LUT for tonemap compensation; it lives in the atlas.
	const bool bHasAtlas = View.GetFeatureLevel() > ERHIFeatureLevel::ES3_1;
	FRDGTextureRef FilmLUT = bHasAtlas && (bPrepareEnvironment || bNeedFilmLUT)
		? GetlilToonFilmLUT(GraphBuilder, View) : nullptr;
	// The Toon Look table accompanies the film LUT while that compensation mode is selected.
	// The inverse of the film curve is the composite's alone (lilToonLookLUT.h).
	FRDGTextureRef LookLUT = FilmLUT ? GetlilToonLookLUT(GraphBuilder, View) : nullptr;
	if (!bPrepareEnvironment && !FilmLUT)
	{
		// Depth/caster/receiver passes never consume the pixel environment.
		auto* Disabled = GraphBuilder.AllocParameters<FlilToonEnvironmentShaderParameters>();
		FMemory::Memzero(*Disabled);
		Disabled->Atlas = GSystemTextures.GetBlackDummy(GraphBuilder);
		Disabled->DirectFogVolume = GSystemTextures.GetVolumetricBlackDummy(GraphBuilder);
		Disabled->AtlasInvSize = FVector2f(1, 1);
		Disabled->HistorySampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		return GraphBuilder.CreateUniformBuffer(Disabled);
	}
	// Without the environment only the tonemap compensation tables go into the atlas.
	if (!bPrepareEnvironment) ReferenceShadowAtlas = nullptr;
	FEnvironmentEyeSources Eye = bPrepareEnvironment
		? GetlilToonEnvironmentEyeSources(View) : GetlilToonEmptyEnvironmentEyeSources();
	const FViewInfo* InstancedView = bPrepareEnvironment && View.IsInstancedStereo() && IStereoRendering::IsAPrimaryView(View)
		? View.GetInstancedView() : nullptr;
	FEnvironmentEyeSources EyeISR = InstancedView ? GetlilToonEnvironmentEyeSources(*InstancedView) : Eye;
	// Keep every stereo path on the existing per-eye atlas, including non-instanced
	// stereo. Only non-stereo desktop views bind the native integrated volume.
	const bool bDirectFog = bPrepareEnvironment && !IsMobilePlatform(View.GetShaderPlatform()) &&
		View.GetFeatureLevel() >= ERHIFeatureLevel::SM5 &&
		!IStereoRendering::IsStereoEyeView(View) && !View.IsInstancedStereo();
	auto& Cache = GraphBuilder.Blackboard.GetOrCreate<FEnvironmentAtlasGraphCache>();
	for (const auto& Entry : Cache.Entries)
	{
		if (Entry.View == &View && Entry.bPrepared == bPrepareEnvironment && Entry.bDirectFog == bDirectFog &&
			Entry.FilmLUT == FilmLUT && Entry.LookLUT == LookLUT && Entry.ReferenceShadowAtlas == ReferenceShadowAtlas &&
			Entry.Eye.Matches(Eye) && Entry.EyeISR.Matches(EyeISR)) return Entry.UniformBuffer;
	}
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonEnvironmentShaderParameters>();
	Parameters->DirectFogEnabled = bDirectFog && Eye.FogVolume ? 1u : 0u;
	Parameters->DirectFogVolume = Parameters->DirectFogEnabled
		? Eye.FogVolume : GSystemTextures.GetVolumetricBlackDummy(GraphBuilder);
	Parameters->HistorySampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->ReferenceAtlasRect = FIntVector4(0, 0, 0, 0);
	Parameters->FilmLUTAtlasOrigin = FIntPoint::ZeroValue;
	Parameters->FilmLUTTilesPerRow = 1;
	Parameters->FilmLUTSize = FilmLUT ? FilmLUT->Desc.Depth : 0;
	Parameters->LookLUTAtlasOrigin = FIntPoint::ZeroValue;
	Parameters->LookLUTViewWhiteTexel = FIntPoint::ZeroValue;
	Parameters->LookLUTTilesPerRow = 1;
	// One Size^3 table per exposure region, stacked along Z.
	Parameters->LookLUTSize = LookLUT ? LookLUT->Desc.Extent.X : 0;
	const int32 LookLUTDepth = LookLUT ? LookLUT->Desc.Depth : 0;
	if (!bHasAtlas)
	{
		// Mobile uses its existing Sky SH array and separate reference shadow.
		Parameters->Atlas = GSystemTextures.GetBlackDummy(GraphBuilder);
		Parameters->AtlasInvSize = FVector2f(1, 1);
	}
	else
	{
		const FIntPoint ReferenceSize = ReferenceShadowAtlas ? ReferenceShadowAtlas->Desc.Extent : FIntPoint::ZeroValue;
		const bool SharedVolume = Eye.History0 == EyeISR.History0 && Eye.History1 == EyeISR.History1;
		const bool SharedFog = Eye.FogVolume == EyeISR.FogVolume;
		int32 Width = FMath::Max(8, ReferenceSize.X);
		if (Eye.History0 || EyeISR.History0 || (!bDirectFog && (Eye.FogVolume || EyeISR.FogVolume))) Width = FMath::Max(Width, 1024);
		Width = FMath::Max(Width, 2 * FMath::Max(Eye.Parameters.HistoryTextureSize.X, EyeISR.Parameters.HistoryTextureSize.X));
		if (!bDirectFog) Width = FMath::Max(Width, FMath::Max(Eye.Parameters.Fog.TextureSize.X, EyeISR.Parameters.Fog.TextureSize.X));
		// Room for every slice of the film LUT and of the Toon Look table, in one row.
		Width = FMath::Max(Width, Parameters->FilmLUTSize * Parameters->FilmLUTSize);
		Width = FMath::Max(Width, Parameters->LookLUTSize * Parameters->LookLUTSize);
		int32 VolumeEndY;
		int32 Height;
		const int32 MaxDimension = static_cast<int32>(GMaxTextureDimensions);
		do
		{
			VolumeEndY = LayoutlilToonVolume(Eye, Width, 2);
			if (SharedVolume)
			{
				EyeISR.Parameters.VolumeAtlasOrigin = Eye.Parameters.VolumeAtlasOrigin;
				EyeISR.Parameters.VolumeTilesPerRow = Eye.Parameters.VolumeTilesPerRow;
			}
			else VolumeEndY = LayoutlilToonVolume(EyeISR, Width, VolumeEndY);
			if (!bDirectFog)
			{
				VolumeEndY = LayoutlilToonFogVolume(Eye, Width, VolumeEndY);
				if (SharedFog)
				{
					EyeISR.Parameters.Fog.AtlasOrigin = Eye.Parameters.Fog.AtlasOrigin;
					EyeISR.Parameters.Fog.TilesPerRow = Eye.Parameters.Fog.TilesPerRow;
				}
				else VolumeEndY = LayoutlilToonFogVolume(EyeISR, Width, VolumeEndY);
			}
			VolumeEndY = LayoutlilToonLUT(Parameters->FilmLUTSize, Parameters->FilmLUTSize,
				Parameters->FilmLUTAtlasOrigin, Parameters->FilmLUTTilesPerRow, Width, VolumeEndY);
			VolumeEndY = LayoutlilToonLUT(Parameters->LookLUTSize, LookLUTDepth,
				Parameters->LookLUTAtlasOrigin, Parameters->LookLUTTilesPerRow, Width, VolumeEndY);
			Height = VolumeEndY + ReferenceSize.Y;
			if (Height <= MaxDimension || Width >= MaxDimension) break;
			Width = FMath::Min(Width * 2, MaxDimension);
		} while (true);
		checkf(Width <= MaxDimension && Height <= MaxDimension,
			TEXT("lilToon environment atlas exceeds the RHI texture extent (%d x %d)."), Width, Height);
		const FIntPoint AtlasSize(Width, Height);
		Parameters->ReferenceAtlasRect = FIntVector4(0, VolumeEndY, ReferenceSize.X, ReferenceSize.Y);
		Parameters->AtlasInvSize = FVector2f(1.0f / Width, 1.0f / Height);
		if (Parameters->LookLUTSize >= 2)
		{
			// Authored white is the last texel of each axis of the view's region; its slice sits
			// at tile (Slice mod TilesPerRow, Slice / TilesPerRow), as LayoutlilToonLUT placed it.
			const int32 Size = Parameters->LookLUTSize;
			const int32 Slice = GetlilToonViewLookRegion() * Size + Size - 1;
			const int32 TilesPerRow = static_cast<int32>(Parameters->LookLUTTilesPerRow);
			Parameters->LookLUTViewWhiteTexel = Parameters->LookLUTAtlasOrigin +
				FIntPoint(Slice % TilesPerRow, Slice / TilesPerRow) * Size + FIntPoint(Size - 1, Size - 1);
		}
		Parameters->Atlas = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(AtlasSize,
			PF_A32B32G32R32F, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV),
			TEXT("lilToon.EnvironmentAtlas"));
		auto* Copy = GraphBuilder.AllocParameters<FlilToonPrepareEnvironmentAtlasCS::FParameters>();
		Copy->AtlasSize = AtlasSize;
		Copy->ReferenceAtlasRect = Parameters->ReferenceAtlasRect;
		Copy->SkyColorAndEnabled = Eye.SkyColorAndEnabled;
		Copy->SkyColorAndEnabledISR = EyeISR.SkyColorAndEnabled;
		Copy->SkySH = Eye.SkySH;
		Copy->SkySHISR = EyeISR.SkySH;
		// A missing eye binds a view of the declared kind; FogSkyEnabled keeps it unread.
#if LIL_FOG_SKY_TYPED_BUFFER
		FRHIShaderResourceView* FogSkyFallback = GUniformBlockDummyBuffer->GetSRV(PF_A32B32G32R32F);
#else
		FRHIShaderResourceView* FogSkyFallback = GIdentityPrimitiveBuffer.SkyIrradianceEnvironmentMapSRV.GetReference();
#endif
		Copy->FogSky = Eye.FogSky ? Eye.FogSky : FogSkyFallback;
		Copy->FogSkyISR = EyeISR.FogSky ? EyeISR.FogSky : FogSkyFallback;
		Copy->FogSkyEnabled = FVector2f(Eye.FogSky ? 1.0f : 0.0f, EyeISR.FogSky ? 1.0f : 0.0f);
		Copy->EyeTextureSize = Eye.Parameters.HistoryTextureSize;
		Copy->EyeAtlasOrigin = Eye.Parameters.VolumeAtlasOrigin;
		Copy->EyeTilesPerRow = Eye.Parameters.VolumeTilesPerRow;
		Copy->EyeISRTextureSize = EyeISR.Parameters.HistoryTextureSize;
		Copy->EyeISRAtlasOrigin = EyeISR.Parameters.VolumeAtlasOrigin;
		Copy->EyeISRTilesPerRow = EyeISR.Parameters.VolumeTilesPerRow;
		FRDGTextureRef BlackVolume = FRDGSystemTextures::Get(GraphBuilder).VolumetricBlack;
		Copy->EyeHistory0 = Eye.History0 ? Eye.History0 : BlackVolume;
		Copy->EyeHistory1 = Eye.History1 ? Eye.History1 : BlackVolume;
		Copy->EyeISRHistory0 = EyeISR.History0 ? EyeISR.History0 : BlackVolume;
		Copy->EyeISRHistory1 = EyeISR.History1 ? EyeISR.History1 : BlackVolume;
		// Preserve receiver coordinates but suppress all mono fog copy work and
		// dependencies. Only the material pass reads the original volume via its UB.
		Copy->FogTextureSize = bDirectFog ? FIntVector::ZeroValue : Eye.Parameters.Fog.TextureSize;
		Copy->FogAtlasOrigin = Eye.Parameters.Fog.AtlasOrigin;
		Copy->FogTilesPerRow = Eye.Parameters.Fog.TilesPerRow;
		Copy->FogISRTextureSize = bDirectFog ? FIntVector::ZeroValue : EyeISR.Parameters.Fog.TextureSize;
		Copy->FogISRAtlasOrigin = EyeISR.Parameters.Fog.AtlasOrigin;
		Copy->FogISRTilesPerRow = EyeISR.Parameters.Fog.TilesPerRow;
		Copy->FogVolume = !bDirectFog && Eye.FogVolume ? Eye.FogVolume : BlackVolume;
		Copy->FogISRVolume = !bDirectFog && EyeISR.FogVolume ? EyeISR.FogVolume : BlackVolume;
		Copy->ReferenceShadowAtlas = ReferenceShadowAtlas ? ReferenceShadowAtlas : GSystemTextures.GetWhiteDummy(GraphBuilder);
		Copy->FilmLUTSize = Parameters->FilmLUTSize;
		Copy->FilmLUTAtlasOrigin = Parameters->FilmLUTAtlasOrigin;
		Copy->FilmLUTTilesPerRow = Parameters->FilmLUTTilesPerRow;
		Copy->FilmLUT = FilmLUT ? FilmLUT : BlackVolume;
		Copy->LookLUTSize = Parameters->LookLUTSize;
		Copy->LookLUTDepth = LookLUTDepth;
		Copy->LookLUTAtlasOrigin = Parameters->LookLUTAtlasOrigin;
		Copy->LookLUTTilesPerRow = Parameters->LookLUTTilesPerRow;
		Copy->LookLUT = LookLUT ? LookLUT : BlackVolume;
		Copy->RWEnvironmentAtlas = GraphBuilder.CreateUAV(Parameters->Atlas);
		TShaderMapRef<FlilToonPrepareEnvironmentAtlasCS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("lilToon Prepare Environment Atlas %dx%d", Width, Height),
			Shader, Copy, FComputeShaderUtils::GetGroupCount(AtlasSize, FIntPoint(8, 8)));
	}
	Parameters->Eye = Eye.Parameters;
	Parameters->EyeISR = EyeISR.Parameters;
	FEnvironmentAtlasCacheEntry& Entry = Cache.Entries.AddDefaulted_GetRef();
	Entry.View = &View;
	Entry.bPrepared = bPrepareEnvironment;
	Entry.bDirectFog = bDirectFog;
	Entry.FilmLUT = FilmLUT;
	Entry.LookLUT = LookLUT;
	Entry.Eye = Eye;
	Entry.EyeISR = EyeISR;
	Entry.ReferenceShadowAtlas = ReferenceShadowAtlas;
	Entry.UniformBuffer = GraphBuilder.CreateUniformBuffer(Parameters);
	return Entry.UniformBuffer;
}
}
