#pragma once

#include "CoreMinimal.h"

struct FUnityMaterialData;
struct FlilToonMaterialDefinition;
struct FlilToonUnityPackageImportContext;

/** Reads the name, property names and property defaults a ShaderLab source declares. */
void ParseUnityShaderDeclarations(const FString& Source, FUnityMaterialData& Material);

/** Translates a lilToon material in full; a material of any other shader keeps its base texture and color. */
FlilToonMaterialDefinition BuildUnityMaterialDefinition(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material);
