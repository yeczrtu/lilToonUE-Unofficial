#pragma once

#include "RenderGraphFwd.h"
#include "ShaderParameterStruct.h"

class FViewInfo;

// The film LUT for the composite-style passes, bound under the names
// lilToonTonemapCompensation.ush declares for them.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonFilmLUTParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, TonemapCompFilmLUT)
	SHADER_PARAMETER_SAMPLER(SamplerState, TonemapCompFilmLUTSampler)
	SHADER_PARAMETER(float, TonemapCompFilmLUTSize)
END_SHADER_PARAMETER_STRUCT()

namespace lilToon::Renderer::Private
{
/**
 * The display response of the view's film tone curve with neutral color grading: a
 * volume of linear display colors, addressed like the view's own tonemapping LUT
 * (log-encoded scene color, GammaCorrectionCommon.ush LinToLog). The engine's
 * CombineLUTs compute shader builds it, once per view and render graph.
 *
 * Passes that read it per pixel (bPerPixel) take a half-float copy, which filters much
 * faster. The table builds and the environment atlas take the float one: the solvers'
 * results for colors the film curve cannot show move with half-float rounding.
 */
FRDGTextureRef GetlilToonFilmLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View, bool bPerPixel = false);

void SetlilToonFilmLUTParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FlilToonFilmLUTParameters& OutParameters,
	bool bPerPixel = false);
}
