#pragma once

#include "UnityPackageImportContext.h"

/**
 * Creates one UlilToonSecondaryMotionAsset per prefab and skeleton that has secondary motion
 * components, under <prefab folder>/SecondaryMotion. Runs after the FBX stage.
 */
bool ImportUnitySecondaryMotionAssets(FlilToonUnityPackageImportContext& Context, FlilToonImportProgress EnterProgress);
