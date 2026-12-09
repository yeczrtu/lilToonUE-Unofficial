#pragma once

#include "lilToonEnvironmentParameters.h"
#include "RenderGraphFwd.h"

class FViewInfo;

namespace lilToon::Renderer::Private
{
TRDGUniformBufferRef<FlilToonEnvironmentShaderParameters> CreatelilToonEnvironmentUniformBuffer(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef ReferenceShadowAtlas,
	bool bPrepareEnvironment,
	bool bNeedFilmLUT = false);
}
