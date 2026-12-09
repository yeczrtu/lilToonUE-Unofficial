#include "lilToonUnityPackageFactory.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/BlendSpace.h"
#include "AssetImportTask.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "UnityHumanoidControlRigBuilder.h"
#include "UnityPackageImporterLog.h"
#include "lilToonUnityPackageImportDialog.h"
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
	Options.bCreateHumanoidRetargetAssets = Settings->bUnityPackageCreateHumanoidRetargetAssets;
	Options.bCreateHumanoidControlRig = Settings->bUnityPackageCreateHumanoidControlRig;
	Options.bCreateSecondaryMotionControlRig = Settings->bUnityPackageCreateSecondaryMotionControlRig;
	Options.SecondaryMotionConverter = Settings->UnityPackageSecondaryMotionConverter;
	Options.bCreateQueryCollision = Settings->bUnityPackageCreateQueryCollision;
	Options.bImportUnityAnimatorGraphs = Settings->bUnityPackageImportAnimatorGraphs;
	Options.bCreateUnityAnimatorBlueprints = Settings->bUnityPackageCreateAnimatorBlueprints;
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

bool UlilToonUnityPackageFactory::ConfigureProperties()
{
	// AssetTools calls this for the factory of every batch, automated ones included: no UI here.
	ResetBatchChoices();
	return true;
}

void UlilToonUnityPackageFactory::CleanUp()
{
	ResetBatchChoices();
	Super::CleanUp();
}

void UlilToonUnityPackageFactory::ResetBatchChoices()
{
	BatchChoices = FlilToonUnityPackageImportOptions();
	bBatchHasChoices = false;
	bBatchImportAll = false;
}

bool UlilToonUnityPackageFactory::ShouldShowImportDialog() const
{
	return !bBatchImportAll &&
		!IsAutomatedImport() &&
		!FApp::IsUnattended() &&
		!IsRunningCommandlet() &&
		!GIsRunningUnattendedScript &&
		FSlateApplication::IsInitialized();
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
	const bool bPreviousRigSavePolicy = SetUnityHumanoidControlRigEarlySaveEnabled(AssetImportTask && AssetImportTask->bSave);
	ON_SCOPE_EXIT { SetUnityHumanoidControlRigEarlySaveEnabled(bPreviousRigSavePolicy); };
	FlilToonUnityPackageImporter Importer;
	UE::lilToon::UnityPackage::FImportRequest Request;
	Request.SourcePackagePath = Filename;
	Request.ImportParent = InParent;
	Request.ImportName = InName;
	const FlilToonUnityPackageImportOptions ProjectDefaults = MakeOptionsFromProjectSettings();
	Request.Options = ProjectDefaults;
	if (bBatchHasChoices)
	{
		for (bool FlilToonUnityPackageImportOptions::* const Option : UE::lilToon::UnityPackage::DeferredImportOptions)
		{
			Request.Options.*Option = BatchChoices.*Option;
		}
	}

	UE::lilToon::UnityPackage::FImportResult Result;
	if (ShouldShowImportDialog())
	{
		// Parse first, so the dialog shows this package and nothing exists yet if the user cancels.
		UE::lilToon::UnityPackage::FPreparedImport Prepared = Importer.PrepareImport(Request, Result);
		if (Prepared.IsValid())
		{
			namespace Dialog = lilToon::Editor::UnityPackageImportDialog;
			FlilToonUnityPackageImportOptions Choices = Request.Options;
			const Dialog::EResult Choice = Dialog::Show(Prepared.GetPreview(), ProjectDefaults, Choices);
			if (Choice == Dialog::EResult::Cancel)
			{
				// AssetTools skips the rest of the batch and reports no failure for a canceled import.
				bOutOperationCanceled = true;
				UE_LOG(
					LoglilToonUnityPackageImporter,
					Display,
					TEXT("unitypackage import was canceled in the import dialog: %s"),
					*FPaths::GetCleanFilename(Filename));
				return nullptr;
			}
			BatchChoices = Choices;
			bBatchHasChoices = true;
			bBatchImportAll = Choice == Dialog::EResult::ImportAll;
			Result = Importer.ExecuteImport(MoveTemp(Prepared), Choices);
		}
	}
	else
	{
		Result = Importer.ImportUnityPackage(Request);
	}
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
	int32 AnimationBlueprintCount = 0, BlendSpaceCount = 0;
	for (UObject* Asset : Result.CreatedAssets)
	{
		if (!IsValid(Asset) || !Asset->IsAsset()) { continue; }
		if (Asset != Result.PrimaryAsset) { AdditionalImportedObjects.AddUnique(Asset); }
		if (Asset->IsA<UAnimBlueprint>()) { ++AnimationBlueprintCount; }
		if (Asset->IsA<UBlendSpace>()) { ++BlendSpaceCount; }
		if (Asset->IsA<UAnimBlueprint>() || Asset->IsA<UBlendSpace>())
		{
			UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("Generated animation graph: %s"), *Asset->GetPathName());
		}
	}
	// Unity reference placeholders and redirectors live outside the import folder and are
	// not returned to AssetTools; honor the task's save policy for them here.
	if (AssetImportTask && AssetImportTask->bSave && Result.ModifiedReferencePackages.Num() > 0 &&
		!UEditorLoadingAndSavingUtils::SavePackages(Result.ModifiedReferencePackages, true))
	{
		UE_LOG(LoglilToonUnityPackageImporter, Error, TEXT("Could not save the Unity reference packages this import created or changed."));
	}
	UE_LOG(LoglilToonUnityPackageImporter, Display,
		TEXT("Unity package import returned %d assets to AssetTools (AnimBlueprints=%d, BlendSpaces=%d, partial=%d). Import Report: %s"),
		AdditionalImportedObjects.Num() + 1, AnimationBlueprintCount, BlendSpaceCount,
		Result.Status == UE::lilToon::UnityPackage::EImportStatus::PartiallySucceeded, *GetPathNameSafe(Result.Report));

	return Result.PrimaryAsset;
}
