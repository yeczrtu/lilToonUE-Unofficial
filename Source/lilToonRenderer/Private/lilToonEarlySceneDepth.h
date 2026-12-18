#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"

class FRDGBuilder;
class FViewInfo;
struct FRenderTargetBindingSlots;
struct FlilToonGraphViewResources;

/**
 * Early scene depth for Scene Integrated.
 *
 * The dedicated renderer composites after UE's opaque stage, so Lumen screen traces, SSR and the
 * other screen-space passes of that stage never see lilToon depth. This writes the depth of
 * opaque lilToon surfaces, and of the opaque outlines around them, into scene depth and brings an
 * HZB that was built earlier up to date.
 *
 * It does so right before the UE base pass where the view allows it. The base pass then rejects
 * the background behind the character, the G-buffer there keeps its cleared state, which is
 * Unlit, and the lighting passes skip those pixels. Views that cannot take that path get early
 * depth right after the base pass instead, where the opaque stage lights the background
 * G-buffer at the character's depth.
 *
 * Either way the pixel under early depth does not show the scene behind the character. Only the
 * composite hides that, so early depth goes exclusively to pixels the composite covers with
 * alpha one.
 *
 * The engine requests virtual shadow map pages from depth and G-buffer, skipping Unlit pixels. Where
 * lilToon reads those maps, AddlilToonEarlySceneDepthShadowPages makes the early depth pixels lit so
 * the character requests its own pages.
 */
namespace lilToon::Renderer::Internal
{
/** Candidate stencil: the sample is hidden by UE geometry or vetoed by a hazard and gets cleared. */
inline constexpr uint8 EarlySceneDepthClearStencilBit = 0x01;
/** Candidate stencil: an occluder that does not read stencil covers the sample (NoRestore only). */
inline constexpr uint8 EarlySceneDepthOccluderStencilBit = 0x02;

/**
 * True when this view's lilToon color will be composited before UE translucency this frame.
 * The base-pass hook and the PostOpaque composite share it: early depth without that composite
 * would leave character depth under background color for the next frame's screen traces.
 */
bool WilllilToonCompositeBeforeTranslucency(
	const FlilToonGraphViewResources* State,
	const FViewInfo& View,
	FRDGTextureRef SceneColor,
	FRDGTextureRef SceneDepth);

/**
 * How far, in lilToon texels, early depth must stay inside the occluder coverage so the
 * composite's resolve footprint never reaches an uncovered texel. Zero when lilToon texels and
 * scene pixels coincide and nothing filters coverage. Unset when no bounded radius can
 * guarantee it.
 *
 * @param bFractionalEdgeCoverage The candidate can cover a texel that the color pass covers
 *        only partly (alpha to coverage under MSAA).
 */
TOptional<FIntPoint> GetlilToonEarlySceneDepthErosionRadius(
	uint32 CompositeAAMode,
	FIntPoint lilViewSize,
	FIntPoint SceneViewSize,
	bool bFractionalEdgeCoverage);
}

/**
 * Call from the hook before the base pass. That hook names no view: views it cannot attribute,
 * and views whose base pass would not start from a cleared G-buffer or a complete depth
 * prepass, are left to the hook after the base pass.
 */
void AddlilToonEarlySceneDepthInstallBeforeBasePass(FRDGBuilder& GraphBuilder);

/**
 * Call from the deferred hook after the base pass. Adds nothing when the view does not qualify
 * or already holds early depth. BasePassTargets is null from the hook before the base pass.
 */
void AddlilToonEarlySceneDepthInstall(
	FRDGBuilder& GraphBuilder,
	FViewInfo& View,
	const FRenderTargetBindingSlots* BasePassTargets);

/**
 * Call from the deferred hook after the base pass, after the install (r.lilToon.EarlySceneDepth.ShadowPages).
 * The engine requests virtual shadow map pages only for pixels whose G-buffer is not Unlit. Where
 * this view's lilToon surfaces read the engine's virtual shadow maps, this gives the pixels early
 * depth wrote a Default Lit G-buffer, so the character gets pages of its own; UE lights those pixels
 * too. Elsewhere the G-buffer stays as it is. Restore mode only: its backup names the pixels.
 */
void AddlilToonEarlySceneDepthShadowPages(FRDGBuilder& GraphBuilder, const FViewInfo& View);

/**
 * Restore mode: puts the original UE depth back before the dedicated renderer reads scene depth.
 * Does nothing for a view without a pending restore, so every late entry point may call it.
 */
void AddlilToonEarlySceneDepthRestore(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef CurrentSceneDepth);
