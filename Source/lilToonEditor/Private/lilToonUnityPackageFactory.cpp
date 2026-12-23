#include "lilToonUnityPackageFactory.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/BlendSpace.h"
#include "AssetImportTask.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "UnityPackageImporterLog.h"
#include "lilToonUnityPackageImporter.h"
#include "lilToonUnityPackageImportData.h"
#include "lilToonRendererSettings.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

UlilToonUnityPackageFactory::UlilToonUnityPackageFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UBlueprint::StaticClass();
	bCreateNew = false;
	bEditorImport = true;
	bEditAfterNew = false;
	Formats.Add(TEXT("unitypackage;Unity Package"));
}

bool UlilToonUnityPackageFactory::FactoryCanImport(const FString& Filename)
{
	return FPaths::GetExtension(Filename).Equals(TEXT("unitypackage"), ESearchCase::IgnoreCase);
}

namespace
{
FlilToonUnityPackageImportOptions MakeOptionsFromProjectSettings()
{
	const UlilToonRendererSettings* Settings = GetDefault<UlilToonRendererSettings>();
	FlilToonUnityPackageImportOptions Options;
	for (const FDirectoryPath& Directory : Settings->UnityPackageShaderSearchDirectories)
	{
		if (!Directory.Path.IsEmpty())
		{
			Options.UnityShaderSearchDirectories.Add(Directory.Path);
		}
	}
	Options.bResolveReferencesAcrossImports = Settings->bUnityPackageResolveReferencesAcrossImports;
	Options.UnityReferenceRoot = Settings->UnityPackageReferenceRoot.Path;
	return Options;
}
}

UObject* UlilToonUnityPackageFactory::FactoryCreateFile(
	UClass* InClass,
	UObject* InParent,
	FName InName,
	EObjectFlags Flags,
	const FString& Filename,
	const TCHAR* Parms,
	FFeedbackContext* Warn,
	bool& bOutOperationCanceled)
{
	// Factories can be reused for multiple files. Failed/canceled imports must
	// never return assets from the previous import.
	AdditionalImportedObjects.Reset();
	FlilToonUnityPackageImporter Importer;
	UE::lilToon::UnityPackage::FImportRequest Request;
	Request.SourcePackagePath = Filename;
	Request.ImportParent = InParent;
	Request.ImportName = InName;
	Request.Options = MakeOptionsFromProjectSettings();
	const UE::lilToon::UnityPackage::FImportResult Result = Importer.ImportUnityPackage(Request);
	bOutOperationCanceled = Result.WasCanceled();
	if (!Result.IsSuccess())
	{
		UE_LOG(
			LoglilToonUnityPackageImporter,
			Error,
			TEXT("unitypackage import %s: %s%s"),
			Result.WasCanceled() ? TEXT("was canceled") : TEXT("failed"),
			*Result.Error,
			Result.Report ? *FString::Printf(TEXT(" (report: %s)"), *Result.Report->GetPathName()) : TEXT(""));
		return nullptr;
	}

	// Full and partial successes use the same AssetTools save/browser path.
	// AssetTools owns the final browser synchronization, task results and saving.
	// A factory-local browser sync is overwritten when AssetTools later receives
	// only PrimaryAsset, and task.bSave then omits every secondary package.
	for (UObject* Asset : Result.CreatedAssets)
	{
		if (!IsValid(Asset) || !Asset->IsAsset()) { continue; }
		if (Asset != Result.PrimaryAsset) { AdditionalImportedObjects.AddUnique(Asset); }
	}
	// Unity reference placeholders and redirectors live outside the import folder and are
	// not returned to AssetTools; honor the task's save policy for them here.
	if (AssetImportTask && AssetImportTask->bSave && Result.ModifiedReferencePackages.Num() > 0 &&
		!UEditorLoadingAndSavingUtils::SavePackages(Result.ModifiedReferencePackages, true))
	{
		UE_LOG(LoglilToonUnityPackageImporter, Error, TEXT("Could not save the Unity reference packages this import created or changed."));
	}
	UE_LOG(LoglilToonUnityPackageImporter, Display,
		TEXT("Unity package import returned %d assets to AssetTools (partial=%d). Import Report: %s"),
		AdditionalImportedObjects.Num() + 1,
		Result.Status == UE::lilToon::UnityPackage::EImportStatus::PartiallySucceeded, *GetPathNameSafe(Result.Report));

	return Result.PrimaryAsset;
}
