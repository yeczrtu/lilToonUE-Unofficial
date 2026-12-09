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
	virtual bool ConfigureProperties() override;
	virtual void CleanUp() override;

private:
	/** False for automated and unattended imports, and once the user chose Import All for the batch. */
	bool ShouldShowImportDialog() const;
	void ResetBatchChoices();

	/**
	 * What the user chose in the import dialog for the previous file of the batch AssetTools
	 * imports with this factory. The next file's dialog starts from it; a new batch starts
	 * from the project settings again.
	 */
	FlilToonUnityPackageImportOptions BatchChoices;
	bool bBatchHasChoices = false;
	/** Import All: the remaining files of the batch import with BatchChoices without a dialog. */
	bool bBatchImportAll = false;
};
