#pragma once

#include "lilToonRenderPasses.h"
#include "lilToonRenderPassesInternal.h"
#include "lilToonMeshPassProcessor.h"

enum class ElilToonViewPassBucket : uint8
{
	Depth,
	FakeShadowReceiverDepth,
	SceneShadowDepth,
	RayTracedSoftReceiver,
	/** Meshes whose normals the cavity of the ambient occlusion needs; drawn by the receiver prepass like the bucket above. */
	AmbientOcclusionNormal,
	FakeShadow,
	Opaque,
	LateFakeShadow,
	Outline,
	Overlay,
	FurPre,
	Fur,
	TransparentPre,
	Transparent,
	Count,
};

static_assert(static_cast<uint8>(ElilToonViewPassBucket::Count) <= 16u);

constexpr uint16 GetlilToonViewPassBucketBit(const ElilToonViewPassBucket Bucket)
{
	return static_cast<uint16>(1u << static_cast<uint8>(Bucket));
}

struct FlilToonResolvedViewMesh
{
	FlilToonResolvedMeshBatch Mesh;
	uint16 BucketMask = 0u;
	int32 RenderQueue = 2000;
};

struct FlilToonViewRenderContext
{
	bool bPrepared = false;
	FlilToonViewLightParameters LightParameters;
	FlilToonSceneShadowBackendDecision ShadowBackend;
	TArray<FlilToonResolvedViewMesh, TInlineAllocator<8>> ResolvedMeshes;
	lilToon::Renderer::Internal::FlilToonForwardPassSchedule ForwardPassSchedule;
	lilToon::Renderer::Internal::FlilToonFakeShadowDepthWriteState FakeShadowDepthWriteState;
	uint16 PresentBucketMask = 0u;
	bool bFuseOpaqueDepthIntoBase = false;
	bool bQueueOrderedOpaqueDepthIntoBase = false;
	bool bUsesDedicatedFakeShadowReceiverDepth = false;

	bool HasBucket(const ElilToonViewPassBucket Bucket) const
	{
		return (PresentBucketMask & GetlilToonViewPassBucketBit(Bucket)) != 0u;
	}

	bool HasAnyPass() const
	{
		return PresentBucketMask != 0u;
	}
};
