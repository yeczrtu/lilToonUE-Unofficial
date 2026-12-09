#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "lilToonMmdPmxFactory.generated.h"

UCLASS()
class UlilToonMmdPmxFactory : public UFactory
{
	GENERATED_BODY()

public:
	explicit UlilToonMmdPmxFactory(const FObjectInitializer& ObjectInitializer);

	virtual bool FactoryCanImport(const FString& Filename) override;
	virtual UObject* FactoryCreateFile(
		UClass* InClass,
		UObject* InParent,
		FName InName,
		EObjectFlags Flags,
		const FString& Filename,
		const TCHAR* Parms,
		FFeedbackContext* Warn,
		bool& bOutOperationCanceled) override;
};
