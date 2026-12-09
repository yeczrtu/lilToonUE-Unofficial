#pragma once

#include "CoreMinimal.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonTypes.h"

enum class ElilToonRayTracedSoftCutoutUnsupportedFeature : uint16
{
	None = 0,
	LayerDecal = 1u << 4,
	IDMaskVertexID = 1u << 7,
	VertexUDIMDiscard = 1u << 10,
	IDMaskUV4ToUV7 = 1u << 11,
};
ENUM_CLASS_FLAGS(ElilToonRayTracedSoftCutoutUnsupportedFeature)

enum class ElilToonMaterialPassMask : uint16
{
	None = 0,
	Depth = 1u << 0,
	SceneShadowDepth = 1u << 1,
	RayTracedSoftReceiver = 1u << 2,
	FakeShadow = 1u << 3,
	Opaque = 1u << 4,
	Outline = 1u << 5,
	Overlay = 1u << 6,
	Fur = 1u << 7,
	TransparentPre = 1u << 8,
	Transparent = 1u << 9,
	FurPre = 1u << 10,
};
ENUM_CLASS_FLAGS(ElilToonMaterialPassMask)

enum class ElilToonMaterialFeatureMask : uint64
{
	None = 0,
	Shadow = 1ull << 0,
	Main2nd = 1ull << 1,
	Main3rd = 1ull << 2,
	Normal = 1ull << 3,
	Normal2nd = 1ull << 4,
	RimShade = 1ull << 5,
	Backlight = 1ull << 6,
	Reflection = 1ull << 7,
	MatCap = 1ull << 8,
	MatCap2nd = 1ull << 9,
	Rim = 1ull << 10,
	Emission = 1ull << 11,
	Emission2nd = 1ull << 12,
	Parallax = 1ull << 13,
	POM = 1ull << 14,
	Anisotropy = 1ull << 15,
	Glitter = 1ull << 16,
	AudioLink = 1ull << 17,
	Gem = 1ull << 18,
	Dissolve = 1ull << 19,
	IDMask = 1ull << 20,
	UDIM = 1ull << 21,
	Dither = 1ull << 22,
	AlphaMaskTexture = 1ull << 23,
	ShadowStrengthTexture = 1ull << 24,
	ShadowBlurTexture = 1ull << 25,
	ShadowBorderTexture = 1ull << 26,
	DistanceFade = 1ull << 29,
	Tessellation = 1ull << 30,
};
ENUM_CLASS_FLAGS(ElilToonMaterialFeatureMask)

enum class ElilToonShaderTier : uint8
{
	Core = 0,
	Standard = 1,
	Full = 2,
};

/**
 * Small, renderer-independent facts which are useful to scene proxies without
 * retaining the authoring object or its texture UObjects.
 */
struct LILTOONRUNTIME_API FlilToonCompiledMaterialDescriptor
{
	uint64 Revision = 0;
	ElilToonShaderProfile ShaderProfile = ElilToonShaderProfile::Full;
	ElilToonMaterialRole MaterialRole = ElilToonMaterialRole::Surface;
	ElilToonBlendMode BlendMode = ElilToonBlendMode::Opaque;
	bool bInvisible = false;
	bool bAsOverlay = false;
	bool bUsesOutline = false;
	bool bUsesFur = false;
	bool bUsesTessellation = false;
	ElilToonMaterialPassMask PassMask = ElilToonMaterialPassMask::None;
	ElilToonMaterialFeatureMask FeatureMask = ElilToonMaterialFeatureMask::None;
	ElilToonShaderTier ShaderTier = ElilToonShaderTier::Core;
	uint64 StructuralSignature = 0;
	uint64 RenderStateSignature = 0;
	uint64 GeometryGenerationSignature = 0;
	uint64 BoundsPolicySignature = 0;
	uint64 RayTracingPolicySignature = 0;
	ElilToonRayTracedSoftCutoutUnsupportedFeature RayTracedSoftCutoutUnsupportedFeatures =
		ElilToonRayTracedSoftCutoutUnsupportedFeature::None;

	bool RequiresDedicatedStaticRaster() const { return bUsesFur || BlendMode == ElilToonBlendMode::Gem; }

	bool SupportsRayTracedSoftCutoutSilhouette() const
	{
		return RayTracedSoftCutoutUnsupportedFeatures ==
			ElilToonRayTracedSoftCutoutUnsupportedFeature::None;
	}
};

/**
 * Type-erased renderer payload transferred to Runtime ownership. Runtime
 * destroys (or explicitly releases) the payload while its producing module is
 * still loaded, so snapshots retained by tools or Live Coding cannot keep a
 * renderer-DLL vtable/destructor alive.
 */
struct LILTOONRUNTIME_API FlilToonCompiledMaterialPayload
{
	FName Type = NAME_None;
	uint64 AbiFingerprint = 0;
	const void* Data = nullptr;
	void (*Destroy)(const void*) = nullptr;
};

class FlilToonCompiledMaterialSnapshot;
struct FlilToonCompiledMaterialTracker;
namespace lilToon::CompiledMaterial
{
	/** Applies the single canonical alpha/blend normalization policy in place. */
	LILTOONRUNTIME_API void ApplyBlendModePreset(FlilToonMaterialDefinition& Definition, ElilToonBlendMode BlendMode);

	LILTOONRUNTIME_API void NormalizeDefinition(FlilToonMaterialDefinition& Definition);

	LILTOONRUNTIME_API ElilToonRayTracedSoftCutoutUnsupportedFeature
		GetRayTracedSoftCutoutUnsupportedFeatures(const FlilToonMaterialDefinition& Definition);

	LILTOONRUNTIME_API FlilToonCompiledMaterialDescriptor BuildDescriptor(
		const FlilToonMaterialDefinition& Definition,
		uint64 Revision);

	/** Creates a renderer payload, or a descriptor-only snapshot when no compiler is registered. */
	LILTOONRUNTIME_API TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Compile(
		const FlilToonMaterialDefinition& Definition,
		const FlilToonCompiledMaterialDescriptor& Descriptor);

	/** Shared revision/compiler-generation cache used by asset and dynamic materials. */
	LILTOONRUNTIME_API TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> GetOrCompile(
		const FlilToonMaterialDefinition& Definition,
		uint64 Revision,
		uint64& InOutCompiledRevision,
		uint64& InOutCompilerGeneration,
		TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>& InOutSnapshot);
}

/**
 * Immutable data owned jointly by a material and any scene proxies which use
 * it. The concrete object and destructor live in Runtime; renderer-specific
 * storage is held as an opaque payload with explicit generation and ABI tags.
 */
class LILTOONRUNTIME_API FlilToonCompiledMaterialSnapshot
{
public:
	explicit FlilToonCompiledMaterialSnapshot(
		const FlilToonCompiledMaterialDescriptor& InDescriptor,
		uint64 InCompilerGeneration = 0);
	~FlilToonCompiledMaterialSnapshot();

	FlilToonCompiledMaterialSnapshot(const FlilToonCompiledMaterialSnapshot&) = delete;
	FlilToonCompiledMaterialSnapshot& operator=(const FlilToonCompiledMaterialSnapshot&) = delete;

	const FlilToonCompiledMaterialDescriptor& GetDescriptor() const
	{
		return Descriptor;
	}

	FName GetPayloadType() const
	{
		return PayloadType;
	}

	uint64 GetCompilerGeneration() const
	{
		return CompilerGeneration;
	}

	uint64 GetPayloadAbiFingerprint() const
	{
		return PayloadAbiFingerprint;
	}

	const void* GetPayloadData() const
	{
		return PayloadData;
	}

private:
	FlilToonCompiledMaterialSnapshot(
		const FlilToonCompiledMaterialDescriptor& InDescriptor,
		uint64 InCompilerGeneration,
		const FlilToonCompiledMaterialPayload& InPayload);
	friend TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> lilToon::CompiledMaterial::Compile(
		const FlilToonMaterialDefinition& Definition,
		const FlilToonCompiledMaterialDescriptor& Descriptor);
	friend struct FlilToonCompiledMaterialTracker;
	/** Runtime tracker calls this only after all renderer work has been flushed. */
	void ReleasePayloadAfterRenderingQuiesced() const;
	const FlilToonCompiledMaterialDescriptor Descriptor;
	const uint64 CompilerGeneration = 0;
	const FName PayloadType = NAME_None;
	const uint64 PayloadAbiFingerprint = 0;
	mutable const void* PayloadData = nullptr;
	mutable void (*DestroyPayload)(const void*) = nullptr;
};

/**
 * Game-thread compiler supplied by lilToonRenderer. Compilation is performed
 * once per material revision; the returned object must not retain UObjects.
 */
class LILTOONRUNTIME_API IlilToonMaterialCompiler
{
public:
	virtual ~IlilToonMaterialCompiler() = default;

	virtual FlilToonCompiledMaterialPayload Compile(
		const FlilToonMaterialDefinition& Definition,
		const FlilToonCompiledMaterialDescriptor& Descriptor) const = 0;
};

namespace lilToon::CompiledMaterial
{
	/** Register during renderer module startup. Registration is game-thread only. */
	LILTOONRUNTIME_API void RegisterCompiler(const IlilToonMaterialCompiler* Compiler);

	/** Unregister before destroying the renderer module's compiler. */
	LILTOONRUNTIME_API void UnregisterCompiler(const IlilToonMaterialCompiler* Compiler);

	/** Changes whenever the active compiler is registered or removed. */
	LILTOONRUNTIME_API uint64 GetCompilerGeneration();
}
