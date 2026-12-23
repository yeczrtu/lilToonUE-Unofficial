#pragma once

#include "RenderGraphFwd.h"
#include "ShaderParameterStruct.h"

class FViewInfo;

// The film LUT, bound under the names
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
 */
FRDGTextureRef GetlilToonFilmLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View);

/** The resolution of that volume. */
int32 GetlilToonFilmLUTSize();

void SetlilToonFilmLUTParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FlilToonFilmLUTParameters& OutParameters);
}
