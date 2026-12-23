#pragma once

#include "CoreMinimal.h"
#include "MeshPassProcessor.h"
#include "lilToonCoreShaders.h"
#include "lilToonRenderState.h"

namespace lilToon::Core
{
/** Render state of one pass (surface or outline) of a lilToon material. */
struct FPassState
{
	bool bEnabled = false;
	bool bDepthWrite = true;
	ElilToonZTest ZTest = ElilToonZTest::LessEqual;
	ElilToonCullMode Cull = ElilToonCullMode::Back;
	ElilToonRenderBlendFactor SourceBlend = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor DestinationBlend = ElilToonRenderBlendFactor::Zero;
	ElilToonRenderBlendOperation BlendOperation = ElilToonRenderBlendOperation::Add;
	uint8 ColorMask = 0xF;
	uint8 StencilRef = 0;
	uint8 StencilReadMask = 0xFF;
	uint8 StencilWriteMask = 0xFF;
	ElilToonStencilCompare StencilCompare = ElilToonStencilCompare::Always;
	ElilToonStencilOperation StencilPass = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation StencilFail = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation StencilZFail = ElilToonStencilOperation::Keep;

	bool TestsStencil() const
	{
		return StencilCompare != ElilToonStencilCompare::Always && StencilCompare != ElilToonStencilCompare::Disabled;
	}
	bool UsesStencil() const
	{
		return StencilCompare != ElilToonStencilCompare::Disabled && (TestsStencil() || (StencilWriteMask != 0 &&
			(StencilPass != ElilToonStencilOperation::Keep || StencilFail != ElilToonStencilOperation::Keep || StencilZFail != ElilToonStencilOperation::Keep)));
	}
};

/** What the mesh pass needs to know about a material before it draws it. */
struct FMaterialState
{
	bool bFakeShadow = false;
	bool bReceivesShadow = false;
	ElilToonCoreClass Class = ElilToonCoreClass::Engine;
	uint16 Queue = 2000;
	FPassState Surface;
	FPassState Outline;
};

/** Reads the state from the material's parameters. False for a material that is not lilToon's. Render thread. */
bool GetMaterialState(const FMaterialRenderProxy* Proxy, ERHIFeatureLevel::Type FeatureLevel, FMaterialState& OutState);

struct FDraw
{
	const FMeshBatch* Mesh = nullptr;
	const FPrimitiveSceneProxy* Proxy = nullptr;
	int32 StaticMeshId = INDEX_NONE;
	uint32 LocalLightMask = 0u;
	/** Within a render queue. */
	uint32 Order = 0u;
	FMaterialState State;
};

enum class EMeshPass : uint8
{
	/** Colors, in Unity's queue order. */
	Color,
	/** Default Lit normals under surfaces that receive shadows, for virtual shadow map page requests. */
	ShadowPages
};

class FMeshProcessor final : public FMeshPassProcessor
{
public:
	FMeshProcessor(const FScene* Scene, ERHIFeatureLevel::Type FeatureLevel, const FSceneView* View, EMeshPass InPass, bool bInVelocityTarget, FMeshPassDrawListContext* DrawListContext);

	void AddDraw(const FDraw& Draw);
	virtual void AddMeshBatch(const FMeshBatch&, uint64, const FPrimitiveSceneProxy*, int32) override {}

	/** Pipeline states of a material for one vertex factory, with the targets of the color pass. */
	void CollectPSOInitializers(
		const FMaterial& Material, const FMaterialState& State, const FPSOPrecacheVertexFactoryData& VertexFactory,
		const FPSOPrecacheParams& Params, const FGraphicsPipelineRenderTargetsInfo& Targets, TArray<FPSOPrecacheData>& OutInitializers);

private:
	bool TryDrawShadowPages(const FDraw& Draw, const FMaterialRenderProxy& MaterialProxy, const FMaterial& Material);
	bool TryDraw(const FDraw& Draw, const FMaterialRenderProxy& MaterialProxy, const FMaterial& Material, bool bOutline);
	void SetState(const FMaterialState& State, bool bOutline, FMeshPassProcessorRenderState& OutState) const;
	static ERasterizerCullMode GetCullMode(ERasterizerCullMode MeshCullMode, ElilToonCullMode Cull);
	bool WritesVelocity(const FMaterialState& State, bool bOutline) const;

	const EMeshPass Pass;
	const bool bVelocityTarget;
};
}
