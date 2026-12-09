#pragma once
#include "RenderGraphFwd.h"

class FRDGBuilder;
class FViewInfo;
struct FlilToonViewResources;

enum class ElilToonGrabPassKind : uint8
{
	/** Shared background read at mip zero only (Gem, Refraction, BRP/URP RefractionBlur). */
	Named,
	/** Shared background with the mip pyramid sampled by HDRP RefractionBlur. */
	NamedMipChain,
	/** BRP RefractionBlur horizontal-pass snapshot; its vertical pass reads RGB only. */
	Anonymous,
};

// An Anonymous capture may overwrite the view's previous snapshot (Target) instead of allocating.
FRDGTextureRef AddlilToonGrabPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FlilToonViewResources& Resources, ElilToonGrabPassKind Kind, FRDGTextureRef Target = nullptr);

void AddlilToonGemCoverageResolvePass(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, FlilToonViewResources& Resources);

// Convert a draw destination per sample, or the final resolved reference color after MSAA averaging.
// Both paths preserve alpha.
void AddlilToonGemColorSpacePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FlilToonViewResources& Resources, bool bToGamma, bool bResolved = false);
