#pragma once

#include "ScreenPass.h"
#include "ShaderParameterStruct.h"

class FViewInfo;
struct FlilToonViewResources;
struct FlilToonViewRenderContext;

// Scalars only: the pass declares texture dependencies explicitly. No persistent RDG references.
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonAttenuationExportUniform, )
	SHADER_PARAMETER(FMatrix44f, LilClipToTranslatedWorld)
	SHADER_PARAMETER(FMatrix44f, SceneClipToTranslatedWorld)
	SHADER_PARAMETER(FMatrix44f, TranslatedWorldToSceneClip)
	SHADER_PARAMETER(FVector4f, LilRect)
	SHADER_PARAMETER(FVector4f, SceneRect)
	SHADER_PARAMETER(FVector2f, OutputInvSize)
	SHADER_PARAMETER(FVector2f, RasterSampleOffset)
	SHADER_PARAMETER(float, Strength)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

// A native-resolution raster pass scatters directly into the published R8 image.
// Separate from the read-only export constants used by the full-screen background pass.
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonAttenuationOutputUniform, )
	SHADER_PARAMETER(FUintVector2, Size)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<UNORM float>, Texture)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

void AddlilToonShadowAttenuationPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context);
