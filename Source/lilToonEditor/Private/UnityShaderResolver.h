#pragma once

#include "CoreMinimal.h"

struct FUnityMaterialData;
struct FlilToonUnityPackageImportContext;

/**
 * Resolves Material.ShaderGuid from the package, then the configured Unity project folders,
 * then Unity's built-in shaders, and records what the resolved shader declares.
 */
void ResolveUnityMaterialShader(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material);
