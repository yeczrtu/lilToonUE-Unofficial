#pragma once

#include "CoreMinimal.h"
#include "lilToonTypes.h"

struct FlilToonMaterialDefinition;

/** Renderer-independent byte-packed copy of one authored lilToon raster state. */
struct LILTOONRUNTIME_API FlilToonPSOPrecachePassState
{
	ElilToonCullMode CullMode = ElilToonCullMode::Back;
	ElilToonZTest ZTest = ElilToonZTest::LessEqual;
	ElilToonRenderBlendFactor SrcBlend = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor DstBlend = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	ElilToonRenderBlendFactor SrcBlendAlpha = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor DstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	ElilToonRenderBlendOperation BlendOp = ElilToonRenderBlendOperation::Add;
	ElilToonRenderBlendOperation BlendOpAlpha = ElilToonRenderBlendOperation::Add;
	ElilToonStencilCompare StencilCompare = ElilToonStencilCompare::Always;
	ElilToonStencilOperation StencilPass = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation StencilFail = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation StencilZFail = ElilToonStencilOperation::Keep;
	uint8 ColorMask = 15u;
	uint8 StencilRef = 0u;
	uint8 StencilReadMask = 255u;
	uint8 StencilWriteMask = 255u;
	uint8 bZWrite = 1u;
	uint8 bAlphaToMask = 0u;

	bool operator==(const FlilToonPSOPrecachePassState& Other) const;
};

/** Compact material-specific state referenced through FPSOPrecacheParams::Unused. */
struct LILTOONRUNTIME_API FlilToonPSOPrecacheState
{
	float MainOffsetFactor = 0.0f;
	float MainOffsetUnits = 0.0f;
	float PreOffsetFactor = 0.0f;
	float PreOffsetUnits = 0.0f;
	float OutlineOffsetFactor = 0.0f;
	float OutlineOffsetUnits = 0.0f;
	float FurOffsetFactor = 0.0f;
	float FurOffsetUnits = 0.0f;
	FlilToonPSOPrecachePassState Main;
	FlilToonPSOPrecachePassState Pre;
	FlilToonPSOPrecachePassState Outline;
	FlilToonPSOPrecachePassState Fur;
	uint16 PassMask = 0u;
	ElilToonBlendMode BlendMode = ElilToonBlendMode::Opaque;
	ElilToonShaderProfile ShaderProfile = ElilToonShaderProfile::Full;
	ElilToonMaterialRole MaterialRole = ElilToonMaterialRole::Surface;
	uint8 bOutlineDeleteMesh = 0u;
	uint8 bTessellation = 0u;
	uint8 bFurZClip = 1u;
	/** The material receives ambient occlusion at a strength other than 1, so it is drawn into the receive mask. */
	uint8 bAmbientOcclusionReceiveMask = 0u;

	bool operator==(const FlilToonPSOPrecacheState& Other) const;
};

namespace lilToon::PSOPrecacheState
{
	static constexpr uint16 DefaultStateId = 0u;
	static constexpr uint16 MaxStateId = (1u << 14u) - 1u;

	/** Builds the compact state used by the material PSO collector. */
	LILTOONRUNTIME_API FlilToonPSOPrecacheState Build(const FlilToonMaterialDefinition& Definition);

	/** Append-only, deduplicating registration. Returns zero only if the registry is exhausted. */
	LILTOONRUNTIME_API uint16 Register(const FlilToonPSOPrecacheState& State);
	LILTOONRUNTIME_API uint16 Register(const FlilToonMaterialDefinition& Definition);

	/** Copies a registered state. ID zero returns the exact schema-default state. */
	LILTOONRUNTIME_API bool Find(uint16 StateId, FlilToonPSOPrecacheState& OutState);
}
