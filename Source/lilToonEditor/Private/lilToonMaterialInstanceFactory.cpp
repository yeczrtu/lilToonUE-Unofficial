#include "lilToonMaterialInstanceFactory.h"

#include "Materials/Material.h"
#include "Misc/FeedbackContext.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"

UlilToonMaterialInstanceFactory::UlilToonMaterialInstanceFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UlilToonMaterialInstance::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UlilToonMaterialInstanceFactory::FactoryCreateNew(
	UClass* Class,
	UObject* InParent,
	FName Name,
	EObjectFlags Flags,
	UObject* Context,
	FFeedbackContext* Warn)
{
	FString Error;
	UMaterial* ParentMaterial = lilToon::Editor::LoadUEStandardParentMaterial(Error);
	if (!ParentMaterial)
	{
		if (Warn)
		{
			Warn->Logf(ELogVerbosity::Error, TEXT("%s"), *Error);
		}
		return nullptr;
	}
	UlilToonMaterialInstance* Instance = NewObject<UlilToonMaterialInstance>(InParent, Class, Name, Flags);
	if (!Instance)
	{
		return nullptr;
	}
	Instance->SetParentEditorOnly(ParentMaterial);
	Instance->ApplyUEStandardParameterOverrides();
	lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Instance);
	return Instance;
}
