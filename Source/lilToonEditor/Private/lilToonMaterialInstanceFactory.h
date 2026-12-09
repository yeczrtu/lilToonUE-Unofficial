#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "lilToonMaterialInstanceFactory.generated.h"

UCLASS(hidecategories = Object, collapsecategories)
class UlilToonMaterialInstanceFactory : public UFactory
{
	GENERATED_BODY()

public:
	UlilToonMaterialInstanceFactory(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual UObject* FactoryCreateNew(
		UClass* Class,
		UObject* InParent,
		FName Name,
		EObjectFlags Flags,
		UObject* Context,
		FFeedbackContext* Warn) override;

};
