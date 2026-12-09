#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"

class FViewInfo;
struct FlilToonViewResources;

namespace lilToon::Renderer::Internal
{
inline constexpr int32 MaxFallbackWarningViewCount = 256;

uint8 GetlilToonMSAASampleCount(ERHIFeatureLevel::Type FeatureLevel);

/**
 * Description of a depth target at the dedicated lilToon resolution, derived from UE scene depth.
 * The color renderer and the early scene depth candidate share it, so the render target pool can
 * hand both the same texture.
 */
FRDGTextureDesc GetlilToonDepthTargetDesc(
	const FRDGTextureDesc& SceneDepthDesc,
	FIntPoint lilTextureExtent,
	uint8 NumSamples);

/**
 * Draws UE scene depth over a lilToon-resolution depth target with the pixel mapping of the seed
 * copy. The pixel shader outputs depth; the caller chooses what the depth/stencil state does with it.
 */
void AddlilToonSceneDepthAtLilResolutionPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FRDGTextureRef SourceDepthTexture,
	const FDepthStencilBinding& DestinationBinding,
	FRHIDepthStencilState* DepthStencilState,
	uint32 StencilRef,
	FRDGEventName&& EventName);

bool MarkFallbackWarningView(
	TMap<uint32, uint32>& WarnedViewFrames,
	uint32 ViewKey,
	uint32 FrameNumber);
}
