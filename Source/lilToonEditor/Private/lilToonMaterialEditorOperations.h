#pragma once

#include "CoreMinimal.h"

class UlilToonMaterialInstance;
class UMaterialInterface;

namespace lilToon::Editor::MaterialEditorOperations
{
bool SetMaterialParent(UlilToonMaterialInstance* MaterialInstance, UMaterialInterface* Parent, FText& OutError);
bool ResetUEStandardParent(UlilToonMaterialInstance* MaterialInstance);
bool SyncFromUnityAliases(UlilToonMaterialInstance* MaterialInstance, bool& bOutChanged);
}
