#include "lilToonMmdPmxFactory.h"

#include "ContentBrowserModule.h"
#include "Engine/Blueprint.h"
#include "IContentBrowserSingleton.h"
#include "lilToonMmdPmxImporter.h"
#include "Misc/Paths.h"

UlilToonMmdPmxFactory::UlilToonMmdPmxFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UBlueprint::StaticClass();
	bCreateNew = false;
	bEditorImport = true;
	bEditAfterNew = false;
	Formats.Add(TEXT("pmx;MikuMikuDance PMX"));
}

bool UlilToonMmdPmxFactory::FactoryCanImport(const FString& Filename)
{
	return FPaths::GetExtension(Filename).Equals(TEXT("pmx"), ESearchCase::IgnoreCase);
}

UObject* UlilToonMmdPmxFactory::FactoryCreateFile(
	UClass* InClass,
	UObject* InParent,
	FName InName,
	EObjectFlags Flags,
	const FString& Filename,
	const TCHAR* Parms,
	FFeedbackContext* Warn,
	bool& bOutOperationCanceled)
{
	AdditionalImportedObjects.Reset();
	TArray<UObject*> CreatedAssets;
	FlilToonMmdPmxImporter Importer;
	UObject* PrimaryAsset = Importer.ImportPmx(Filename, InParent, InName, bOutOperationCanceled, CreatedAssets);
	if (PrimaryAsset)
	{
		// Return secondary assets (including the skeleton) for AssetTools' save pass.
		for (UObject* Asset : CreatedAssets)
		{
			if (IsValid(Asset) && Asset->IsAsset() && Asset != PrimaryAsset)
			{
				AdditionalImportedObjects.AddUnique(Asset);
			}
		}
	}

	if (CreatedAssets.Num() > 0)
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		ContentBrowserModule.Get().SyncBrowserToAssets(CreatedAssets);
	}

	return PrimaryAsset;
}
