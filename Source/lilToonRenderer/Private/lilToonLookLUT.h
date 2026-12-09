#pragma once

#include "RenderGraphFwd.h"
#include "ShaderParameterStruct.h"

class FViewInfo;

// The inverse of the film LUT for the composite-style passes, bound under the names their
// shaders declare for it (LIL_TONEMAP_COMP_SAMPLE_FILM_INVERSE_LUT). A size of 0: the engine's
// approximate inverse stands in.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonFilmInverseLUTParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, TonemapCompFilmInverseLUT)
	SHADER_PARAMETER_SAMPLER(SamplerState, TonemapCompFilmInverseLUTSampler)
	SHADER_PARAMETER(float, TonemapCompFilmInverseLUTSize)
END_SHADER_PARAMETER_STRUCT()

// The Toon Look table's entry for authored white in the view's exposure region, for the
// passes that cancel the tone curve or bring scene colors into the lilToon color target
// (lilToonTonemapCompensation.ush, LIL_TONEMAP_COMP_LOOK_WHITE).
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonLookWhiteParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, TonemapCompLookLUT)
	SHADER_PARAMETER(FIntVector4, TonemapCompLookWhiteTexel)
END_SHADER_PARAMETER_STRUCT()

namespace lilToon::Renderer::Private
{
/**
 * The inverse of the view's film LUT (lilToonFilmLUT.h): for each display color (axes
 * sqrt(color)), the film curve input that shows it, with the solver's residual in alpha.
 * For a color the film curve cannot show, it holds the closest color the curve can show.
 * Null where the platform has no shader for it.
 *
 * Depends only on the view's film curve; baked when that changes and kept across frames.
 */
FRDGTextureRef GetlilToonFilmInverseLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View);

/**
 * Whether the view's composite inverts the film curve through that table: Scene Integrated
 * with the Adaptive OkLCh or the Toon Look mode.
 */
bool UseslilToonFilmInverseLUT(const FViewInfo& View);

/**
 * Binds the inverse of the film LUT where the view's composite uses it, or where bForce asks
 * for it (the tonemap debug views); a black volume of size 0 elsewhere.
 */
void SetlilToonFilmInverseLUTParameters(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, bool bForce, FlilToonFilmInverseLUTParameters& OutParameters);

/**
 * The Toon Look table of the tonemap compensation: for each authored display color up to
 * authored white (axes sqrt(color)), the look's display target, which the mesh shaders
 * write, and in alpha the film curve input that shows it (largest channel), which gives the
 * composite the white level. Null unless the view composites Scene Integrated with the Toon
 * Look mode.
 *
 * The texture stacks three Size^3 tables along Z, one per exposure a material of the view
 * can be relative to (lilToonPipelineOutput.ush, Get_lilToon_LookRegion):
 *   0  Built-in / URP with physical light conversion
 *   1  Built-in / URP with explicit Unity reference lighting
 *   2  HDRP, whose shading already contains the camera exposure
 *
 * Two tables behind it, the inverse above and the look target, depend only on the view's
 * film curve and the look settings, and are baked when those change. The stacked table is composed from them when an exposure
 * changes; a frame that changes nothing adds no pass.
 */
FRDGTextureRef GetlilToonLookLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View);

/**
 * The Toon Look table region of the view: the exposure that the materials of the project's
 * render pipeline shade with, 2 for HDRP and 0 otherwise. Its entry for authored white is the
 * view's white level (SetlilToonLookWhiteParameters, and LookLUTViewWhiteTexel of the mesh
 * shaders' environment).
 */
int32 GetlilToonViewLookRegion();

/**
 * Binds the Toon Look table's entry for authored white in the view's region
 * (GetlilToonViewLookRegion). Without the table, a black volume and w = 0.
 */
void SetlilToonLookWhiteParameters(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, FlilToonLookWhiteParameters& OutParameters);
}
