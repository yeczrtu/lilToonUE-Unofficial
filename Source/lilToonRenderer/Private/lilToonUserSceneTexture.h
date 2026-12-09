#pragma once

#include "ScreenPass.h"

class FSceneView;
class FViewInfo;
bool ShouldExportlilToonShadowAttenuation(const FSceneView& View);
void RegisterlilToonUserSceneTexture(const FViewInfo& View, FRDGTextureRef Texture, FName Name, bool bOptionalOutput = false);

bool ShouldExportlilToonUserSceneTexture(const FSceneView& View);
bool IslilToonUserSceneTextureExportOnly(const FSceneView& View);

/** Publish only inside this view's post process chain, before its material consumers. */
void AddlilToonUserSceneTexturePass(FRDGBuilder& GraphBuilder, const FSceneView& View, FScreenPassTexture Source);
