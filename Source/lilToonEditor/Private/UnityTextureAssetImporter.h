#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

struct FUnityMaterialData;

/** A Unity texture file that UTextureFactory imports. */
bool IsTextureExtension(const FString& Extension);
/** A texture file or asset Unity imports that Unreal has no reader for (reported, not imported). */
bool IsUnityTextureExtensionUnsupportedByUnreal(const FString& Extension);
bool ImportTextureAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);
