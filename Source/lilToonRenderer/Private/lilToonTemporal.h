#pragma once

#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"

class FViewInfo;
struct FlilToonViewResources;
struct FlilToonViewRenderContext;

// Replay is always single-sample. With MSAA color, the viewport is translated
// to sample zero and velocity interpolation is corrected back to pixel center.
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonTemporalUniform, )
	SHADER_PARAMETER(FVector2f, SampleOffset)
	SHADER_PARAMETER(uint32, ResetHistory)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

bool IslilToonTemporalIntegrationEnabled(const FViewInfo& View);
bool HaslilToonTemporalSurfaces(const FlilToonViewRenderContext& Context);
// Whether this view's lilToon passes keep UE's jitter and write velocity. Valid before the
// view render context is prepared: the early scene depth candidate must use the same projection.
bool ResolvelilToonTemporalIntegration(const FViewInfo& View, FRDGTextureRef SceneVelocity,
	const FlilToonViewRenderContext& Context);
// Use the same scene-depth initialization as the private color renderer.
void AddlilToonTemporalDepthSeed(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FlilToonViewResources& Resources, FRDGTextureRef Destination);
void AddlilToonTemporalPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context,
	FRDGTextureRef SceneVelocity);
