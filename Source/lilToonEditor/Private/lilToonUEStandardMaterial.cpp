#include "lilToonUEStandardMaterial.h"

#include "Materials/Material.h"
#include "MaterialShared.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonUEStandardMaterial, Log, All);

namespace lilToon::Editor
{
const TCHAR* GetUEStandardParentMaterialObjectPath()
{
	return TEXT("/lilToonUE/Materials/M_lilToonUEStandard.M_lilToonUEStandard");
}

UMaterial* LoadUEStandardParentMaterial(FString& OutError)
{
	OutError.Reset();
	UMaterial* Material = LoadObject<UMaterial>(
		nullptr, GetUEStandardParentMaterialObjectPath(), nullptr, LOAD_NoWarn);
	if (!Material)
	{
		OutError = FString::Printf(
			TEXT("Could not load the shared lilToon UE Standard parent '%s'. Restore the plugin Content before creating materials."),
			GetUEStandardParentMaterialObjectPath());
		UE_LOG(LoglilToonUEStandardMaterial, Error, TEXT("%s"), *OutError);
	}
	return Material;
}

const TCHAR* GetDefaultLitParentMaterialObjectPath()
{
	return TEXT("/lilToonUE/Materials/M_lilToonDefaultLit.M_lilToonDefaultLit");
}

UMaterial* LoadDefaultLitParentMaterial(FString& OutError)
{
	OutError.Reset();
	UMaterial* Material = LoadObject<UMaterial>(
		nullptr, GetDefaultLitParentMaterialObjectPath(), nullptr, LOAD_NoWarn);
	if (!Material)
	{
		OutError = FString::Printf(
			TEXT("Could not load the lilToon Default Lit parent '%s'. Restore the plugin Content before importing materials."),
			GetDefaultLitParentMaterialObjectPath());
		UE_LOG(LoglilToonUEStandardMaterial, Error, TEXT("%s"), *OutError);
	}
	return Material;
}

void FinalizeUEStandardMaterialInterfaceForRendering(UMaterialInterface* MaterialInterface)
{
	if (!MaterialInterface)
	{
		return;
	}

	FMaterialUpdateContext UpdateContext(FMaterialUpdateContext::EOptions::Default);
	UpdateContext.AddMaterialInterface(MaterialInterface);
	MaterialInterface->PostEditChange();
	MaterialInterface->RecacheUniformExpressions(true);
	MaterialInterface->ForceRecompileForRendering();
}
}
