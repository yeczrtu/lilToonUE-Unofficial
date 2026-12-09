#pragma once

#include "ScreenPass.h"

class FSceneView;
class FRDGBuilder;

// Input's ViewRect must cover its whole texture: CMAA2 treats the texture border as the
// image edge. The result goes to OverrideOutput when it is valid, otherwise to a texture
// with OutputViewport's extent and rect.
FScreenPassTexture AddlilToonCMAA2Pass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FScreenPassTexture& Input,
	const FScreenPassTextureViewport& OutputViewport,
	const FScreenPassRenderTarget& OverrideOutput);
