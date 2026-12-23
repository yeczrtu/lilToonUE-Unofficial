#pragma once

#include "CoreMinimal.h"

class UMaterialInstanceConstant;
struct FlilToonMaterialDefinition;

namespace lilToon::Host
{
/**
 * Writes lilToon material values into an instance of the plugin's host materials: parent, blend mode, static
 * switches and parameters. OutDropped names what the material uses and this renderer does not draw.
 */
void WriteMaterialInstance(const FlilToonMaterialDefinition& Definition, UMaterialInstanceConstant& Instance, TArray<FString>* OutDropped = nullptr);
}
