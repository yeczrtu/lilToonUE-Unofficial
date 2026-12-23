#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "lilToonUnityPackageImporter.h"
#include "lilToonUnityPackageFactory.generated.h"

UCLASS()
class UlilToonUnityPackageFactory : public UFactory
{
	GENERATED_BODY()

public:
	UlilToonUnityPackageFactory(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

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
