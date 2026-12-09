#include "lilToonCompiledMaterial.h"

#include "CoreGlobals.h"
#include "RenderingThread.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectIterator.h"
#include "lilToonSkeletalMeshComponent.h"

struct FlilToonCompiledMaterialTracker
{
	static void ReleasePayload(const FlilToonCompiledMaterialSnapshot& Snapshot)
	{
		Snapshot.ReleasePayloadAfterRenderingQuiesced();
	}
};

namespace
{
const IlilToonMaterialCompiler* GlilToonMaterialCompiler = nullptr;
TAtomic<uint64> GlilToonMaterialCompilerGeneration = 1;
TArray<TWeakPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>> GlilToonTrackedPayloadSnapshots;

void DirtySkeletalSceneProxies()
{
	if (!GIsRunning || !UObjectInitialized() || IsEngineExitRequested())
	{
		return;
	}

	for (TObjectIterator<UlilToonSkeletalMeshComponent> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject) && It->IsRegistered())
		{
			It->MarkRenderStateDirty();
		}
	}
}

void ReleaseTrackedPayloads()
{
	for (int32 Index = GlilToonTrackedPayloadSnapshots.Num() - 1; Index >= 0; --Index)
	{
		if (const TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot =
			GlilToonTrackedPayloadSnapshots[Index].Pin())
		{
			FlilToonCompiledMaterialTracker::ReleasePayload(*Snapshot);
		}
		GlilToonTrackedPayloadSnapshots.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	}
}

void TrackPayloadSnapshot(
	const TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>& Snapshot)
{
	if (!Snapshot->GetPayloadData())
	{
		return;
	}
	if (GlilToonTrackedPayloadSnapshots.Num() >= 1024 &&
		(GlilToonTrackedPayloadSnapshots.Num() & 255) == 0)
	{
		GlilToonTrackedPayloadSnapshots.RemoveAllSwap(
			[](const TWeakPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>& WeakSnapshot)
			{
				return !WeakSnapshot.IsValid();
			},
			EAllowShrinking::No);
	}
	GlilToonTrackedPayloadSnapshots.Add(Snapshot);
}
}

FlilToonCompiledMaterialSnapshot::FlilToonCompiledMaterialSnapshot(
	const FlilToonCompiledMaterialDescriptor& InDescriptor,
	const uint64 InCompilerGeneration)
	: FlilToonCompiledMaterialSnapshot(InDescriptor, InCompilerGeneration, {})
{
}

FlilToonCompiledMaterialSnapshot::FlilToonCompiledMaterialSnapshot(
	const FlilToonCompiledMaterialDescriptor& InDescriptor,
	uint64 InCompilerGeneration,
	const FlilToonCompiledMaterialPayload& InPayload)
	: Descriptor(InDescriptor)
	, CompilerGeneration(InCompilerGeneration)
	, PayloadType(InPayload.Type)
	, PayloadAbiFingerprint(InPayload.AbiFingerprint)
	, PayloadData(InPayload.Data)
	, DestroyPayload(InPayload.Destroy)
{
	checkf(!PayloadData || DestroyPayload, TEXT("A compiled lilToon payload must provide a destroy function."));
}

FlilToonCompiledMaterialSnapshot::~FlilToonCompiledMaterialSnapshot()
{
	ReleasePayloadAfterRenderingQuiesced();
}

void FlilToonCompiledMaterialSnapshot::ReleasePayloadAfterRenderingQuiesced() const
{
	const void* Data = PayloadData;
	void (*Destroy)(const void*) = DestroyPayload;
	PayloadData = nullptr;
	DestroyPayload = nullptr;
	if (Data && Destroy)
	{
		Destroy(Data);
	}
}

void lilToon::CompiledMaterial::ApplyBlendModePreset(
	FlilToonMaterialDefinition& Definition, const ElilToonBlendMode BlendMode)
{
	// Values follow the lilToon 2.3.4 shader property defaults of each mode
	// (lts, lts_cutout, lts_trans, lts_ref, lts_ref_blur, lts_gem, lts_fur,
	// lts_fur_cutout).
	auto& State = Definition.RenderState;
	const bool bGem = BlendMode == ElilToonBlendMode::Gem;
	const bool bTransparent = BlendMode == ElilToonBlendMode::Transparent ||
		BlendMode == ElilToonBlendMode::Refraction || BlendMode == ElilToonBlendMode::RefractionBlur ||
		bGem || BlendMode == ElilToonBlendMode::Fur;
	const bool bAlphaTested = BlendMode == ElilToonBlendMode::Cutout ||
		BlendMode == ElilToonBlendMode::FurCutout;
	State.BlendMode = BlendMode;
	Definition.Import.UnityRenderQueue = bGem ? 2900 : -1;
	State.CullMode = bGem ? ElilToonCullMode::Off : ElilToonCullMode::Back;
	// Only Gem disables depth writes; Transparent, Refraction and Fur keep _ZWrite 1.
	State.bZWrite = !bGem;
	State.ZTest = ElilToonZTest::LessEqual;
	State.bZClip = true;
	State.OffsetFactor = 0.0f;
	State.OffsetUnits = 0.0f;
	State.ColorMask = 15;
	State.bAlphaToMask = bAlphaTested;
	State.SrcBlend = ElilToonRenderBlendFactor::One;
	State.DstBlend = bGem ? ElilToonRenderBlendFactor::One
		: (BlendMode == ElilToonBlendMode::Refraction || BlendMode == ElilToonBlendMode::RefractionBlur) ? ElilToonRenderBlendFactor::Zero
		: bTransparent ? ElilToonRenderBlendFactor::OneMinusSrcAlpha
		: ElilToonRenderBlendFactor::Zero;
	State.SrcBlendAlpha = ElilToonRenderBlendFactor::One;
	State.DstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	State.BlendOp = ElilToonRenderBlendOperation::Add;
	State.BlendOpAlpha = ElilToonRenderBlendOperation::Add;
	// Only the Transparent shaders (lts_trans, lts_onetrans, lts_twotrans) blend the outline.
	const bool bTransparentOutline = BlendMode == ElilToonBlendMode::Transparent;
	Definition.Outline.OutlineSrcBlend = bTransparentOutline ? ElilToonRenderBlendFactor::SrcAlpha : ElilToonRenderBlendFactor::One;
	Definition.Outline.OutlineDstBlend = bTransparentOutline ? ElilToonRenderBlendFactor::OneMinusSrcAlpha : ElilToonRenderBlendFactor::Zero;
	// _BlendOpFA / _OutlineBlendOpFA / _FurBlendOpFA are Max in every mode.
	Definition.Lighting.AdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Lighten;
	Definition.Outline.OutlineAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Lighten;

	if (BlendMode != ElilToonBlendMode::Fur && BlendMode != ElilToonBlendMode::FurCutout)
	{
		return;
	}
	// FORWARD_FUR shells: Fur blends without depth writes, FurCutout writes
	// depth and resolves coverage like Cutout.
	auto& Fur = Definition.Fur;
	Fur.FurCullMode = ElilToonCullMode::Off;
	Fur.FurSrcBlend = bAlphaTested ? ElilToonRenderBlendFactor::One : ElilToonRenderBlendFactor::SrcAlpha;
	Fur.FurDstBlend = bAlphaTested ? ElilToonRenderBlendFactor::Zero : ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	Fur.FurSrcBlendAlpha = ElilToonRenderBlendFactor::One;
	Fur.FurDstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	Fur.FurBlendOp = ElilToonRenderBlendOperation::Add;
	Fur.FurBlendOpAlpha = ElilToonRenderBlendOperation::Add;
	Fur.bFurZWrite = bAlphaTested;
	Fur.FurZTest = ElilToonZTest::LessEqual;
	Fur.bFurZClip = true;
	Fur.FurOffsetFactor = 0.0f;
	Fur.FurOffsetUnits = 0.0f;
	Fur.bFurAlphaToMask = bAlphaTested;
	Fur.FurColorMask = 15;
	Fur.FurAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Lighten;
}

void lilToon::CompiledMaterial::NormalizeDefinition(FlilToonMaterialDefinition& Definition)
{
	Definition.Outline.OutlineVertexR2Width = static_cast<ElilToonOutlineVertexColorMode>(
		FMath::Clamp(static_cast<int32>(Definition.Outline.OutlineVertexR2Width), 0, 2));
	for (ElilToonAdditionalLightBlendMode* Mode : {
		&Definition.Lighting.AdditionalLightBlendMode,
		&Definition.Outline.OutlineAdditionalLightBlendMode,
		&Definition.Fur.FurAdditionalLightBlendMode })
	{
		if (static_cast<uint8>(*Mode) > static_cast<uint8>(ElilToonAdditionalLightBlendMode::Disabled))
		{
			*Mode = ElilToonAdditionalLightBlendMode::Lighten;
		}
	}
	if (static_cast<uint8>(Definition.Import.RenderPipeline) > 3u)
	{
		Definition.Import.RenderPipeline = ElilToonMaterialRenderPipeline::ProjectDefault;
	}
	Definition.Import.ShaderProfile = static_cast<ElilToonShaderProfile>(
		FMath::Clamp(static_cast<int32>(Definition.Import.ShaderProfile), 0, 1));
	Definition.Import.GemShaderVariant = static_cast<ElilToonGemShaderVariant>(
		FMath::Clamp(static_cast<int32>(Definition.Import.GemShaderVariant), 0, 1));
	if (Definition.RenderState.BlendMode == ElilToonBlendMode::Gem)
	{
		Definition.Import.ShaderProfile = ElilToonShaderProfile::Full;
		Definition.RenderState.MaterialRole = ElilToonMaterialRole::Surface;
	}
	Definition.Import.UnityRenderQueue = FMath::Clamp(
		Definition.Import.UnityRenderQueue,
		-1,
		5000);
	Definition.Tessellation.TessEdge = FMath::Clamp(Definition.Tessellation.TessEdge, 1.0f, 100.0f);
	Definition.Tessellation.TessStrength = FMath::Clamp(Definition.Tessellation.TessStrength, 0.0f, 1.0f);
	Definition.Tessellation.TessShrink = FMath::Clamp(Definition.Tessellation.TessShrink, 0.0f, 1.0f);
	Definition.Tessellation.TessFactorMax = static_cast<float>(FMath::Clamp(
		FMath::RoundToInt(Definition.Tessellation.TessFactorMax),
		1,
		8));
}

ElilToonRayTracedSoftCutoutUnsupportedFeature
lilToon::CompiledMaterial::GetRayTracedSoftCutoutUnsupportedFeatures(
	const FlilToonMaterialDefinition& Definition)
{
	ElilToonRayTracedSoftCutoutUnsupportedFeature Result =
		ElilToonRayTracedSoftCutoutUnsupportedFeature::None;
	const bool bHasIDMaskFlags =
		Definition.Dissolve.bIDMask1 || Definition.Dissolve.bIDMask2 ||
		Definition.Dissolve.bIDMask3 || Definition.Dissolve.bIDMask4 ||
		Definition.Dissolve.bIDMask5 || Definition.Dissolve.bIDMask6 ||
		Definition.Dissolve.bIDMask7 || Definition.Dissolve.bIDMask8 ||
		Definition.Dissolve.bIDMaskPrior1 || Definition.Dissolve.bIDMaskPrior2 ||
		Definition.Dissolve.bIDMaskPrior3 || Definition.Dissolve.bIDMaskPrior4 ||
		Definition.Dissolve.bIDMaskPrior5 || Definition.Dissolve.bIDMaskPrior6 ||
		Definition.Dissolve.bIDMaskPrior7 || Definition.Dissolve.bIDMaskPrior8;
	const bool bUsesIDMask = Definition.Dissolve.bIDMaskCompile || bHasIDMaskFlags;
	if (bUsesIDMask && Definition.Dissolve.IDMaskFrom == ElilToonIDMaskSource::VertexID)
	{
		// UE's generated material any-hit graph does not expose the primitive's
		// original vertex ID. Keep that source on its own explicit fallback.
		EnumAddFlags(Result, ElilToonRayTracedSoftCutoutUnsupportedFeature::IDMaskVertexID);
	}
	if (bUsesIDMask)
	{
		switch (Definition.Dissolve.IDMaskFrom)
		{
		case ElilToonIDMaskSource::UV4:
		case ElilToonIDMaskSource::UV5:
		case ElilToonIDMaskSource::UV6:
		case ElilToonIDMaskSource::UV7:
			// The dedicated renderer targets skeletal meshes. UE 5.8's GPUSkin
			// vertex factory exposes at most UV0-UV3, so accepting a higher channel
			// would make the RT Cutout silhouette disagree with the raster mesh.
			EnumAddFlags(Result, ElilToonRayTracedSoftCutoutUnsupportedFeature::IDMaskUV4ToUV7);
			break;
		default:
			break;
		}
	}
	if (Definition.Main.bUseUDIMDiscard &&
		Definition.Main.UDIMDiscardMode == ElilToonUDIMDiscardMode::Vertex)
	{
		// Material any-hit can evaluate interpolated pixel UVs, but cannot remove
		// an entire primitive from a vertex-stage discard contract.
		EnumAddFlags(Result, ElilToonRayTracedSoftCutoutUnsupportedFeature::VertexUDIMDiscard);
	}

	const auto AccumulateLayerFeatures = [&Result](
		const bool bUseLayer,
		const ElilToonLayerAlphaMode AlphaMode,
		const bool bIsDecal)
	{
		// Decal atlas/copy behavior still depends on mesh handedness metadata
		// which UE's material any-hit graph does not expose. All other advanced
		// layer alpha operations are evaluated by the generated opacity graph.
		if (!bUseLayer || AlphaMode == ElilToonLayerAlphaMode::None)
		{
			return;
		}
		if (bIsDecal)
		{
			EnumAddFlags(Result, ElilToonRayTracedSoftCutoutUnsupportedFeature::LayerDecal);
		}
	};

	AccumulateLayerFeatures(
		Definition.Main.bUseMain2ndTex,
		Definition.Main.Main2ndTexAlphaMode,
		Definition.Main.bMain2ndTexIsDecal);
	AccumulateLayerFeatures(
		Definition.Main.bUseMain3rdTex,
		Definition.Main.Main3rdTexAlphaMode,
		Definition.Main.bMain3rdTexIsDecal);

	return Result;
}

FlilToonCompiledMaterialDescriptor lilToon::CompiledMaterial::BuildDescriptor(
	const FlilToonMaterialDefinition& Definition,
	const uint64 Revision)
{
	const auto IsTransparentLike = [](const ElilToonBlendMode BlendMode)
	{
		return BlendMode == ElilToonBlendMode::Transparent ||
			BlendMode == ElilToonBlendMode::Refraction ||
			BlendMode == ElilToonBlendMode::RefractionBlur ||
			BlendMode == ElilToonBlendMode::Gem ||
			BlendMode == ElilToonBlendMode::Fur;
	};
	const auto IsOpaqueOrCutout = [](const ElilToonBlendMode BlendMode)
	{
		return BlendMode == ElilToonBlendMode::Opaque ||
			BlendMode == ElilToonBlendMode::Cutout ||
			BlendMode == ElilToonBlendMode::FurCutout;
	};
	const auto AddFeature = [](ElilToonMaterialFeatureMask& Mask, const bool bEnabled, const ElilToonMaterialFeatureMask Feature)
	{
		if (bEnabled)
		{
			EnumAddFlags(Mask, Feature);
		}
	};
	const auto MixSignature = [](uint64& Signature, const uint64 Value)
	{
		Signature ^= Value;
		Signature *= 1099511628211ull;
	};
	const auto FloatBits = [](const float Value)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		return static_cast<uint64>(Bits);
	};

	FlilToonCompiledMaterialDescriptor Descriptor;
	Descriptor.Revision = Revision;
	Descriptor.ShaderProfile = Definition.RenderState.BlendMode == ElilToonBlendMode::Gem
		? ElilToonShaderProfile::Full : Definition.Import.ShaderProfile;
	Descriptor.MaterialRole = Definition.RenderState.MaterialRole;
	Descriptor.BlendMode = Definition.RenderState.BlendMode;
	Descriptor.bInvisible = Definition.Main.bInvisible;
	Descriptor.bAsOverlay = Definition.RenderState.bAsOverlay && Descriptor.BlendMode != ElilToonBlendMode::Gem;
	const bool bSurfaceMaterial = Descriptor.MaterialRole == ElilToonMaterialRole::Surface;
	const bool bFurOnlyMaterial = Descriptor.MaterialRole == ElilToonMaterialRole::FurOnly;
	const bool bFurBlendMode = Descriptor.BlendMode == ElilToonBlendMode::Fur ||
		Descriptor.BlendMode == ElilToonBlendMode::FurCutout;
	const bool bFurFamily = (bSurfaceMaterial || bFurOnlyMaterial) && bFurBlendMode;
	Descriptor.bUsesOutline = bSurfaceMaterial && !bFurFamily && Descriptor.BlendMode != ElilToonBlendMode::Gem && Definition.Outline.bUseOutline;
	Descriptor.bUsesFur = bFurFamily;
	Descriptor.bUsesTessellation = bSurfaceMaterial && !bFurFamily && Definition.Tessellation.bEnabled;

	AddFeature(Descriptor.FeatureMask, Definition.Lighting.bUseShadow, ElilToonMaterialFeatureMask::Shadow);
	AddFeature(Descriptor.FeatureMask, Definition.Main.bUseMain2ndTex, ElilToonMaterialFeatureMask::Main2nd);
	AddFeature(Descriptor.FeatureMask, Definition.Main.bUseMain3rdTex, ElilToonMaterialFeatureMask::Main3rd);
	AddFeature(Descriptor.FeatureMask, Definition.Normal.bUseBumpMap, ElilToonMaterialFeatureMask::Normal);
	AddFeature(Descriptor.FeatureMask, Definition.Normal.bUseBump2ndMap, ElilToonMaterialFeatureMask::Normal2nd);
	AddFeature(Descriptor.FeatureMask, Definition.Lighting.bUseRimShade, ElilToonMaterialFeatureMask::RimShade);
	AddFeature(Descriptor.FeatureMask, Definition.Lighting.bUseBacklight, ElilToonMaterialFeatureMask::Backlight);
	AddFeature(Descriptor.FeatureMask, Definition.Reflection.bUseReflection, ElilToonMaterialFeatureMask::Reflection);
	AddFeature(Descriptor.FeatureMask, Definition.MatCap.bUseMatCap, ElilToonMaterialFeatureMask::MatCap);
	AddFeature(Descriptor.FeatureMask, Definition.MatCap.bUseMatCap2nd, ElilToonMaterialFeatureMask::MatCap2nd);
	AddFeature(Descriptor.FeatureMask, Definition.Rim.bUseRim, ElilToonMaterialFeatureMask::Rim);
	AddFeature(Descriptor.FeatureMask, Definition.Emission.bUseEmission, ElilToonMaterialFeatureMask::Emission);
	AddFeature(Descriptor.FeatureMask, Definition.Emission.bUseEmission2nd, ElilToonMaterialFeatureMask::Emission2nd);
	AddFeature(Descriptor.FeatureMask, Definition.Normal.bUseParallax, ElilToonMaterialFeatureMask::Parallax);
	AddFeature(Descriptor.FeatureMask, Definition.Normal.bUsePOM, ElilToonMaterialFeatureMask::POM);
	AddFeature(Descriptor.FeatureMask, Definition.Reflection.bUseAnisotropy, ElilToonMaterialFeatureMask::Anisotropy);
	AddFeature(Descriptor.FeatureMask, Definition.Glitter.bUseGlitter, ElilToonMaterialFeatureMask::Glitter);
	AddFeature(Descriptor.FeatureMask, Definition.AudioLink.bUseAudioLink, ElilToonMaterialFeatureMask::AudioLink);
	AddFeature(Descriptor.FeatureMask, Definition.RenderState.BlendMode == ElilToonBlendMode::Gem, ElilToonMaterialFeatureMask::Gem);
	AddFeature(Descriptor.FeatureMask, Definition.Dissolve.DissolveMode != ElilToonDissolveMode::None, ElilToonMaterialFeatureMask::Dissolve);
	AddFeature(Descriptor.FeatureMask, Definition.Dissolve.bIDMaskCompile, ElilToonMaterialFeatureMask::IDMask);
	AddFeature(Descriptor.FeatureMask, Definition.Main.bUseUDIMDiscard, ElilToonMaterialFeatureMask::UDIM);
	AddFeature(Descriptor.FeatureMask, Definition.Main.bUseDither, ElilToonMaterialFeatureMask::Dither);
	AddFeature(Descriptor.FeatureMask, Definition.Main.AlphaMask != nullptr, ElilToonMaterialFeatureMask::AlphaMaskTexture);
	AddFeature(Descriptor.FeatureMask, Definition.Lighting.ShadowStrengthMask != nullptr, ElilToonMaterialFeatureMask::ShadowStrengthTexture);
	AddFeature(Descriptor.FeatureMask, Definition.Lighting.ShadowBlurMask != nullptr, ElilToonMaterialFeatureMask::ShadowBlurTexture);
	AddFeature(Descriptor.FeatureMask, Definition.Lighting.ShadowBorderMask != nullptr, ElilToonMaterialFeatureMask::ShadowBorderTexture);
	// lilToon has no distance fade toggle; _DistanceFade.z == 0 leaves it inactive.
	AddFeature(Descriptor.FeatureMask, Definition.Lighting.DistanceFade.B > 0.0f, ElilToonMaterialFeatureMask::DistanceFade);
	AddFeature(Descriptor.FeatureMask, Descriptor.bUsesTessellation, ElilToonMaterialFeatureMask::Tessellation);

	const ElilToonMaterialFeatureMask FullFeatures =
		ElilToonMaterialFeatureMask::Parallax |
		ElilToonMaterialFeatureMask::POM |
		ElilToonMaterialFeatureMask::Anisotropy |
		ElilToonMaterialFeatureMask::Glitter |
		ElilToonMaterialFeatureMask::AudioLink |
		ElilToonMaterialFeatureMask::Gem |
		ElilToonMaterialFeatureMask::Tessellation;
	const ElilToonMaterialFeatureMask StandardFeatures =
		ElilToonMaterialFeatureMask::Shadow |
		ElilToonMaterialFeatureMask::Main2nd |
		ElilToonMaterialFeatureMask::Main3rd |
		ElilToonMaterialFeatureMask::Normal |
		ElilToonMaterialFeatureMask::Normal2nd |
		ElilToonMaterialFeatureMask::RimShade |
		ElilToonMaterialFeatureMask::Backlight |
		ElilToonMaterialFeatureMask::Reflection |
		ElilToonMaterialFeatureMask::MatCap |
		ElilToonMaterialFeatureMask::MatCap2nd |
		ElilToonMaterialFeatureMask::Rim |
		ElilToonMaterialFeatureMask::Emission |
		ElilToonMaterialFeatureMask::Emission2nd |
		ElilToonMaterialFeatureMask::DistanceFade;
	const ElilToonMaterialFeatureMask CoreCoverageFeatures =
		ElilToonMaterialFeatureMask::Dissolve |
		ElilToonMaterialFeatureMask::IDMask |
		ElilToonMaterialFeatureMask::UDIM |
		ElilToonMaterialFeatureMask::Dither |
		ElilToonMaterialFeatureMask::AlphaMaskTexture;
	// These bindings are inert unless Shadow is set, so assigning a dormant
	// texture must not evict an otherwise Core material from the minimal tier.
	const ElilToonMaterialFeatureMask ShadowTextureFeatures =
		ElilToonMaterialFeatureMask::ShadowStrengthTexture |
		ElilToonMaterialFeatureMask::ShadowBlurTexture |
		ElilToonMaterialFeatureMask::ShadowBorderTexture;
	const uint64 ClassifiedFeatureBits = static_cast<uint64>(
		FullFeatures | StandardFeatures | CoreCoverageFeatures | ShadowTextureFeatures);
	const bool bHasUnclassifiedFeature =
		(static_cast<uint64>(Descriptor.FeatureMask) & ~ClassifiedFeatureBits) != 0ull;
	const bool bFullTier =
		Definition.RenderState.BlendMode == ElilToonBlendMode::Gem ||
		Definition.RenderState.BlendMode == ElilToonBlendMode::Refraction ||
		Definition.RenderState.BlendMode == ElilToonBlendMode::RefractionBlur ||
		EnumHasAnyFlags(Descriptor.FeatureMask, FullFeatures) ||
		bHasUnclassifiedFeature;
	Descriptor.ShaderTier = bFullTier
		? ElilToonShaderTier::Full
		: EnumHasAnyFlags(Descriptor.FeatureMask, StandardFeatures)
			? ElilToonShaderTier::Standard
			: ElilToonShaderTier::Core;

	if (!Descriptor.bInvisible)
	{
		const bool bOpaqueOrCutout = IsOpaqueOrCutout(Descriptor.BlendMode);
		const bool bTransparentLike = IsTransparentLike(Descriptor.BlendMode);
		if (bSurfaceMaterial && !Descriptor.bAsOverlay)
		{
			if (bOpaqueOrCutout || bFurFamily)
			{
				EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Depth);
			}
			if (bOpaqueOrCutout)
			{
				EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Opaque);
			}
			if (bOpaqueOrCutout || bTransparentLike)
			{
				EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::SceneShadowDepth);
			}
			if (Descriptor.BlendMode == ElilToonBlendMode::Opaque ||
				Descriptor.BlendMode == ElilToonBlendMode::Cutout ||
				Descriptor.BlendMode == ElilToonBlendMode::FurCutout)
			{
				EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::RayTracedSoftReceiver);
			}
			if (bTransparentLike)
			{
				EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Transparent);
				if (!bFurFamily && (Descriptor.BlendMode == ElilToonBlendMode::Gem ||
					Definition.RenderState.TransparentPassMode == ElilToonTransparentPassMode::TwoPass))
				{
					EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::TransparentPre);
				}
			}
		}
		else if (bSurfaceMaterial && (bOpaqueOrCutout || bTransparentLike))
		{
			EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Overlay);
		}

		const bool bAllowsFakeShadow =
			(Descriptor.MaterialRole == ElilToonMaterialRole::Surface && !bFurFamily) ||
			Descriptor.MaterialRole == ElilToonMaterialRole::FakeShadowOnly;
		// lil_pass_forward_fakeshadow.hlsl draws whatever _Color.a is: the
		// default DstColor Zero blend multiplies by the colour alone. It also
		// draws whatever _FakeShadowVector.w is: a negative w shifts toward the
		// light and 0 does not shift.
		if (bAllowsFakeShadow && Descriptor.BlendMode != ElilToonBlendMode::Gem && Definition.Lighting.bUseFakeShadow)
		{
			EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::FakeShadow);
		}
		if (Descriptor.bUsesOutline &&
			(bOpaqueOrCutout || bTransparentLike) &&
			Definition.Outline.OutlineWidth > UE_SMALL_NUMBER &&
			Definition.Outline.OutlineColor.A > UE_SMALL_NUMBER)
		{
			EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Outline);
		}
		if (Descriptor.bUsesFur)
		{
			if (Definition.RenderState.TransparentPassMode == ElilToonTransparentPassMode::TwoPass)
			{
				EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::FurPre);
			}
			EnumAddFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Fur);
		}
	}

	Descriptor.RayTracedSoftCutoutUnsupportedFeatures =
		GetRayTracedSoftCutoutUnsupportedFeatures(Definition);

	Descriptor.RenderStateSignature = 1469598103934665603ull;
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.CullMode));
	MixSignature(Descriptor.RenderStateSignature, Definition.RenderState.bZWrite);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.ZTest));
	MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.RenderState.OffsetFactor));
	MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.RenderState.OffsetUnits));
	MixSignature(Descriptor.RenderStateSignature, Definition.RenderState.bAlphaToMask);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.ColorMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.SrcBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.DstBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.SrcBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.DstBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.BlendOp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.BlendOpAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilRef));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilReadMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilWriteMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilComp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilPass));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.StencilZFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreCullMode));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreSrcBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreDstBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreSrcBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreDstBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreBlendOp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreBlendOpAlpha));
	MixSignature(Descriptor.RenderStateSignature, Definition.RenderState.bPreZWrite);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreZTest));
	MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.RenderState.PreOffsetFactor));
	MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.RenderState.PreOffsetUnits));
	MixSignature(Descriptor.RenderStateSignature, Definition.RenderState.bPreAlphaToMask);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreColorMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilRef));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilReadMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilWriteMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilComp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilPass));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.RenderState.PreStencilZFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineCullMode));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineSrcBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineDstBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineSrcBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineDstBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineBlendOp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineBlendOpAlpha));
	MixSignature(Descriptor.RenderStateSignature, Definition.Outline.bOutlineZWrite);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineZTest));
	MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.Outline.OutlineOffsetFactor));
	MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.Outline.OutlineOffsetUnits));
	MixSignature(Descriptor.RenderStateSignature, Definition.Outline.bOutlineAlphaToMask);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineColorMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilRef));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilReadMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilWriteMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilComp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilPass));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Outline.OutlineStencilZFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurCullMode));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurSrcBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurDstBlend));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurSrcBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurDstBlendAlpha));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurBlendOp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurBlendOpAlpha));
	MixSignature(Descriptor.RenderStateSignature, Definition.Fur.bFurZWrite);
	if (Descriptor.bUsesFur)
	{
		MixSignature(Descriptor.RenderStateSignature, Definition.Fur.bFurZClip);
		MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.Fur.FurOffsetFactor));
		MixSignature(Descriptor.RenderStateSignature, FloatBits(Definition.Fur.FurOffsetUnits));
	}
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurZTest));
	MixSignature(Descriptor.RenderStateSignature, Definition.Fur.bFurAlphaToMask);
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurColorMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilRef));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilReadMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilWriteMask));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilComp));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilPass));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilFail));
	MixSignature(Descriptor.RenderStateSignature, static_cast<uint64>(Definition.Fur.FurStencilZFail));

	Descriptor.GeometryGenerationSignature = 1469598103934665603ull;
	if (!bSurfaceMaterial)
	{
		MixSignature(Descriptor.GeometryGenerationSignature, static_cast<uint64>(Descriptor.MaterialRole));
	}
	MixSignature(Descriptor.GeometryGenerationSignature, Descriptor.bUsesTessellation);
	if (Descriptor.bUsesTessellation)
	{
		MixSignature(Descriptor.GeometryGenerationSignature, FloatBits(Definition.Tessellation.TessEdge));
		MixSignature(Descriptor.GeometryGenerationSignature, FloatBits(Definition.Tessellation.TessStrength));
		MixSignature(Descriptor.GeometryGenerationSignature, FloatBits(Definition.Tessellation.TessShrink));
		MixSignature(Descriptor.GeometryGenerationSignature, FloatBits(Definition.Tessellation.TessFactorMax));
	}

	Descriptor.BoundsPolicySignature = 1469598103934665603ull;
	MixSignature(Descriptor.BoundsPolicySignature, Descriptor.GeometryGenerationSignature);
	MixSignature(Descriptor.BoundsPolicySignature, Definition.AudioLink.bUseAudioLink);
	MixSignature(Descriptor.BoundsPolicySignature, Definition.AudioLink.bAudioLink2Vertex);
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.AudioLink.AudioLinkVertexStrength.R));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.AudioLink.AudioLinkVertexStrength.G));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.AudioLink.AudioLinkVertexStrength.B));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.AudioLink.AudioLinkVertexStrength.A));
	MixSignature(Descriptor.BoundsPolicySignature, Descriptor.bUsesOutline);
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Outline.OutlineWidth));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Outline.OutlineZBias));
	MixSignature(Descriptor.BoundsPolicySignature, Descriptor.bUsesFur);
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Fur.FurVector.A));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Fur.FurRandomize));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Fur.FurGravity));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Fur.FurTouchStrength));
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Fur.FurCutoutLength));
	MixSignature(Descriptor.BoundsPolicySignature, Definition.Lighting.bUseFakeShadow);
	MixSignature(Descriptor.BoundsPolicySignature, FloatBits(Definition.Lighting.FakeShadowVector.A));

	Descriptor.RayTracingPolicySignature = 1469598103934665603ull;
	MixSignature(Descriptor.RayTracingPolicySignature, static_cast<uint64>(Descriptor.BlendMode));
	if (!bSurfaceMaterial)
	{
		MixSignature(Descriptor.RayTracingPolicySignature, static_cast<uint64>(Descriptor.MaterialRole));
	}
	MixSignature(Descriptor.RayTracingPolicySignature, Descriptor.bInvisible);
	MixSignature(Descriptor.RayTracingPolicySignature, Descriptor.bAsOverlay);
	MixSignature(Descriptor.RayTracingPolicySignature, Descriptor.bUsesFur);
	MixSignature(Descriptor.RayTracingPolicySignature, Descriptor.GeometryGenerationSignature);
	MixSignature(Descriptor.RayTracingPolicySignature, static_cast<uint64>(Descriptor.RayTracedSoftCutoutUnsupportedFeatures));
	MixSignature(Descriptor.RayTracingPolicySignature, Definition.Main.MainTex != nullptr);
	MixSignature(Descriptor.RayTracingPolicySignature, Definition.Main.AlphaMask != nullptr);

	Descriptor.StructuralSignature = 1469598103934665603ull;
	MixSignature(Descriptor.StructuralSignature, static_cast<uint64>(Descriptor.ShaderProfile));
	if (!bSurfaceMaterial)
	{
		MixSignature(Descriptor.StructuralSignature, static_cast<uint64>(Descriptor.MaterialRole));
	}
	MixSignature(Descriptor.StructuralSignature, static_cast<uint64>(Descriptor.PassMask));
	MixSignature(Descriptor.StructuralSignature, Descriptor.GeometryGenerationSignature);
	MixSignature(Descriptor.StructuralSignature, Descriptor.RenderStateSignature);
	MixSignature(Descriptor.StructuralSignature, Descriptor.BoundsPolicySignature);
	MixSignature(Descriptor.StructuralSignature, Descriptor.RayTracingPolicySignature);
	return Descriptor;
}

void lilToon::CompiledMaterial::RegisterCompiler(const IlilToonMaterialCompiler* Compiler)
{
	check(IsInGameThread());
	check(Compiler);
	checkf(
		!GlilToonMaterialCompiler || GlilToonMaterialCompiler == Compiler,
		TEXT("Only one lilToon material compiler may be registered at a time."));
	GlilToonMaterialCompiler = Compiler;
	++GlilToonMaterialCompilerGeneration;
	// A reload first installs descriptor-only proxies while the old compiler is
	// absent. Recreate them now so they compile payloads for the new generation.
	DirtySkeletalSceneProxies();
}

void lilToon::CompiledMaterial::UnregisterCompiler(const IlilToonMaterialCompiler* Compiler)
{
	check(IsInGameThread());
	if (GlilToonMaterialCompiler == Compiler)
	{
		GlilToonMaterialCompiler = nullptr;
		// Make every old payload ineligible before rebuilding scene proxies. New
		// proxies compile descriptor-only snapshots while the renderer is absent.
		++GlilToonMaterialCompilerGeneration;
		DirtySkeletalSceneProxies();

		// The renderer DLL still exists here. Finish every draw and scene-proxy
		// replacement before invoking its payload destructor callbacks.
		FlushRenderingCommands();
		ReleaseTrackedPayloads();
	}
}

uint64 lilToon::CompiledMaterial::GetCompilerGeneration()
{
	return GlilToonMaterialCompilerGeneration.Load();
}

TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> lilToon::CompiledMaterial::Compile(
	const FlilToonMaterialDefinition& Definition,
	const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	check(IsInGameThread());
	const uint64 CompilerGeneration = GlilToonMaterialCompilerGeneration.Load();
	if (GlilToonMaterialCompiler)
	{
		const FlilToonCompiledMaterialPayload Payload = GlilToonMaterialCompiler->Compile(Definition, Descriptor);
		TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot =
			MakeShareable(new FlilToonCompiledMaterialSnapshot(
				Descriptor,
				CompilerGeneration,
				Payload));
		TrackPayloadSnapshot(Snapshot);
		return Snapshot;
	}

	return MakeShared<FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>(
		Descriptor,
		CompilerGeneration);
}

TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> lilToon::CompiledMaterial::GetOrCompile(
	const FlilToonMaterialDefinition& Definition,
	const uint64 Revision,
	uint64& InOutCompiledRevision,
	uint64& InOutCompilerGeneration,
	TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>& InOutSnapshot)
{
	check(IsInGameThread());
	const uint64 CurrentCompilerGeneration = GetCompilerGeneration();
	if (!InOutSnapshot ||
		InOutCompiledRevision != Revision ||
		InOutCompilerGeneration != CurrentCompilerGeneration)
	{
		const FlilToonCompiledMaterialDescriptor Descriptor = BuildDescriptor(Definition, Revision);
		InOutSnapshot = Compile(Definition, Descriptor);
		InOutCompiledRevision = Revision;
		InOutCompilerGeneration = CurrentCompilerGeneration;
	}
	return InOutSnapshot.ToSharedRef();
}
