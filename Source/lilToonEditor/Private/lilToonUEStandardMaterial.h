#pragma once

#include "CoreMinimal.h"

class UMaterial;
class UMaterialInterface;

namespace lilToon::Editor
{
/** The existing Unlit parent used for imported mesh asset materials. */
const TCHAR* GetUEStandardParentMaterialObjectPath();
/** Loads the saved asset without changing its graph or package. Failure is also logged. */
UMaterial* LoadUEStandardParentMaterial(FString& OutError);
/** The optional Default Lit parent initially used by imported lilToon materials. */
const TCHAR* GetDefaultLitParentMaterialObjectPath();
UMaterial* LoadDefaultLitParentMaterial(FString& OutError);
void FinalizeUEStandardMaterialInterfaceForRendering(UMaterialInterface* MaterialInterface);
}
