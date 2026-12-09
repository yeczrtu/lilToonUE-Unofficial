#pragma once

#include "lilToonMeshPassProcessorInternal.h"

// Apply identical rasterizer state to a generated draw command and its precached PSO.
class FlilToonRasterizerDrawListContext final : public FMeshPassDrawListContext
{
public:
	FlilToonRasterizerDrawListContext(
		FMeshPassDrawListContext& InInner,
		const float InOffsetFactor,
		const float InOffsetUnits,
		const bool bInZClip)
		: Inner(InInner)
		, OffsetFactor(InOffsetFactor)
		, OffsetUnits(InOffsetUnits)
		, bZClip(bInZClip)
	{
	}

	virtual FMeshDrawCommand& AddCommand(
		FMeshDrawCommand& Initializer,
		const uint32 NumElements) override
	{
		return Inner.AddCommand(Initializer, NumElements);
	}

	virtual void FinalizeCommand(
		const FMeshBatch& MeshBatch,
		const int32 BatchElementIndex,
		const FMeshDrawCommandPrimitiveIdInfo& IdInfo,
		const ERasterizerFillMode MeshFillMode,
		const ERasterizerCullMode MeshCullMode,
		const FMeshDrawCommandSortKey SortKey,
		const EFVisibleMeshDrawCommandFlags Flags,
		const FGraphicsMinimalPipelineStateInitializer& PipelineState,
		const FMeshProcessorShaders* ShadersForDebugging,
		FMeshDrawCommand& MeshDrawCommand) override
	{
		FGraphicsMinimalPipelineStateInitializer RasterizerPipelineState(PipelineState);
		const bool bHasPrecacheHash = RasterizerPipelineState.StatePrecachePSOHash != 0u;
		RasterizerPipelineState.RasterizerState = GetlilToonRasterizerState(
			MeshFillMode,
			MeshCullMode,
			OffsetFactor,
			OffsetUnits,
			bZClip);
		RasterizerPipelineState.StatePrecachePSOHash = 0u;
		if (bHasPrecacheHash)
		{
			RasterizerPipelineState.ComputeStatePrecachePSOHash();
		}
		Inner.FinalizeCommand(
			MeshBatch,
			BatchElementIndex,
			IdInfo,
			MeshFillMode,
			MeshCullMode,
			SortKey,
			Flags,
			RasterizerPipelineState,
			ShadersForDebugging,
			MeshDrawCommand);
	}

private:
	FMeshPassDrawListContext& Inner;
	float OffsetFactor;
	float OffsetUnits;
	bool bZClip;
};
