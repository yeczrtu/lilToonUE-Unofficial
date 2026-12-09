#include "UnitySceneSaveCoordinator.h"

#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Misc/FeedbackContext.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "ObjectTools.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"
#include "UnityPackageImporterLog.h"
#include "lilToonUnityPackageImportData.h"

namespace
{
struct FPendingPackage
{
	TWeakObjectPtr<UPackage> Package;
	TWeakObjectPtr<UObject> Asset;
	FString OriginalName;
	TArray<int32> Dependencies;
	bool bWorld = false;
	bool bPrepared = false;
	bool bBypassGuard = false;
	FString SaveError;
};

struct FImportSaveState
{
	TArray<FPendingPackage> Packages;
	TWeakObjectPtr<UlilToonUnityPackageImportReport> Report;
	bool bSavingDependencies = false;
};

TArray<TSharedPtr<FImportSaveState>> Imports;
FDelegateHandle PrepareHandle, PreWorldHandle, SavedHandle, GuardHandle;
FCoreUObjectDelegates::FIsPackageOKToSaveDelegate PreviousSaveGuard;

FPendingPackage* FindPackage(UPackage* Package, TSharedPtr<FImportSaveState>* OutImport = nullptr)
{
	for (const auto& Import : Imports)
	{
		for (auto& Item : Import->Packages)
		{
			if (Item.Package.Get() == Package)
			{
				if (OutImport) { *OutImport = Import; }
				return &Item;
			}
		}
	}
	return nullptr;
}

void ReportSave(FImportSaveState& Import, const TCHAR* Code, const FString& Message, UObject* Asset, bool bError)
{
	UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("%s: %s"), Code, *Message);
	if (auto* Report = Import.Report.Get())
	{
		auto& Diagnostic = Report->Diagnostics.AddDefaulted_GetRef();
		Diagnostic.Code = Code;
		Diagnostic.Message = Message;
		Diagnostic.UEAssetPath = FSoftObjectPath(Asset);
		Diagnostic.Severity = bError ? ElilToonUnityPackageDiagnosticSeverity::Error : ElilToonUnityPackageDiagnosticSeverity::Info;
		Report->MarkPackageDirty();
	}
}

void CacheInitialThumbnail(UObject* Asset)
{
	// A nonempty clean cache prevents UnrealEd's OBJ SAVEPACKAGE wrapper from
	// rendering hundreds of preview worlds before the content reaches disk.
	// This is not a custom user thumbnail: normal edits can invalidate it.
	const FObjectThumbnail* Existing = ThumbnailTools::FindCachedThumbnail(Asset->GetFullName());
	if (Existing && !Existing->IsEmpty()) { return; }
	FObjectThumbnail Thumbnail;
	Thumbnail.SetImageSize(16, 16);
	auto& Bytes = Thumbnail.AccessImageData();
	Bytes.SetNumUninitialized(16 * 16 * 4);
	for (int32 Y = 0; Y < 16; ++Y)
	{
		for (int32 X = 0; X < 16; ++X)
		{
			const FColor Color = X >= 4 && X < 12 && Y >= 3 && Y < 13
				? FColor(127, 110, 164) : FColor(38, 38, 43);
			FMemory::Memcpy(Bytes.GetData() + (Y * 16 + X) * 4, &Color, 4);
		}
	}
	ThumbnailTools::CacheThumbnail(Asset->GetFullName(), &Thumbnail, Asset->GetPackage());
}

void GatherDependencies(FImportSaveState& Import, FPendingPackage& World, TArray<int32>& Order)
{
	TSet<int32> Visited;
	TFunction<void(int32)> Visit = [&](int32 Index)
	{
		if (Visited.Contains(Index)) { return; }
		Visited.Add(Index);
		const auto& Item = Import.Packages[Index];
		// Skeleton/mesh references can be cyclic. Save every package once; the
		// level is eligible only after the entire reachable group is on disk.
		for (int32 Dependency : Item.Dependencies) { Visit(Dependency); }
		if (!Item.bWorld) { Order.Add(Index); }
	};
	for (int32 Dependency : World.Dependencies) { Visit(Dependency); }
}

void PrepareWorld(FImportSaveState& Import, FPendingPackage& World)
{
	if (Import.bSavingDependencies) { return; }
	TGuardValue<bool> Saving(Import.bSavingDependencies, true);
	World.SaveError.Reset();
	TArray<int32> Order;
	GatherDependencies(Import, World, Order);
	TArray<UObject*> Assets;
	for (int32 Index : Order)
	{
		auto& Item = Import.Packages[Index];
		if (!Item.Asset.IsValid() || !Item.Package.IsValid())
		{
			World.SaveError = TEXT("Missing generated dependency: ") + Item.OriginalName;
			break;
		}
		if (!FPackageName::DoesPackageExist(Item.Package->GetName())) { Assets.Add(Item.Asset.Get()); }
	}
	if (World.SaveError.IsEmpty())
	{
		FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
		FScopedSlowTask Progress(Order.Num(), NSLOCTEXT("lilToon", "SaveSceneDependencies", "Saving imported Scene dependencies"));
		Progress.MakeDialog(true);
		int32 Saved = 0;
		for (int32 Index : Order)
		{
			auto& Item = Import.Packages[Index];
			UPackage* Package = Item.Package.Get();
			if (!Package || !Item.Asset.IsValid())
			{
				World.SaveError = TEXT("Missing generated dependency: ") + Item.OriginalName; break;
			}
			Progress.EnterProgressFrame(1, FText::FromString(Package->GetName()));
			if (Progress.ShouldCancel()) { World.SaveError = TEXT("Scene dependency save canceled; unsaved assets retained."); break; }
			// Once persisted, later edits belong to the user's ordinary save selection.
			if (FPackageName::DoesPackageExist(Package->GetName())) { continue; }
			FString Filename;
			if (!FPackageName::TryConvertLongPackageNameToFilename(Package->GetName(), Filename, FPackageName::GetAssetPackageExtension()))
			{
				World.SaveError = TEXT("Invalid dependency package path: ") + Package->GetName(); break;
			}
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.SaveFlags = SAVE_NoError;
			Args.Error = GWarn;
			if (!GEditor || GEditor->Save(Package, Item.Asset.Get(), *Filename, Args) != ESavePackageResult::Success)
			{
				World.SaveError = TEXT("Could not save Scene dependency: ") + Package->GetName(); break;
			}
			++Saved;
		}
		if (World.SaveError.IsEmpty() && Saved)
		{
			ReportSave(Import, TEXT("UnitySceneDependenciesSaved"), FString::Printf(TEXT("Saved %d dependency packages before %s."), Saved, *World.OriginalName), World.Asset.Get(), false);
		}
	}
	if (!World.SaveError.IsEmpty())
	{
		ReportSave(Import, TEXT("UnitySceneSaveBlocked"), World.SaveError, World.Asset.Get(), true);
	}
}

bool CanSavePackage(UPackage* Package, const FString& Filename, FOutputDevice* Error)
{
	if (PreviousSaveGuard.IsBound() && !PreviousSaveGuard.Execute(Package, Filename, Error)) { return false; }
	TSharedPtr<FImportSaveState> Import;
	FPendingPackage* World = FindPackage(Package, &Import);
	if (!World || !World->bWorld || World->bBypassGuard) { return true; }
	TArray<int32> Order;
	GatherDependencies(*Import, *World, Order);
	FString Failure = World->SaveError;
	for (int32 Index : Order)
	{
		const auto& Dependency = Import->Packages[Index];
		if (!Dependency.Package.IsValid() || !FPackageName::DoesPackageExist(Dependency.Package->GetName()))
		{
			Failure = TEXT("Scene dependency has not been saved: ") + Dependency.OriginalName; break;
		}
	}
	if (Failure.IsEmpty()) { return true; }
	// FSavePackageArgs may default Error to GError (a fatal output device).
	// A rejected save is recoverable, so never serialize a diagnostic through it.
	Package->SetDirtyFlag(true);
	UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("Scene save refused: %s"), *Failure);
	if (World->SaveError.IsEmpty())
	{
		World->SaveError = Failure;
		ReportSave(*Import, TEXT("UnitySceneSaveBlocked"), Failure, World->Asset.Get(), true);
	}
	return false;
}

void InstallHooks()
{
	if (PrepareHandle.IsValid()) { return; }
	PreviousSaveGuard = FCoreUObjectDelegates::IsPackageOKToSaveDelegate;
	FCoreUObjectDelegates::IsPackageOKToSaveDelegate.BindStatic(&CanSavePackage);
	GuardHandle = FCoreUObjectDelegates::IsPackageOKToSaveDelegate.GetHandle();
	PrepareHandle = FEditorFileUtils::OnPrepareWorldsForExplicitSave.AddLambda([](TArray<UWorld*> Worlds)
	{
		for (UWorld* World : Worlds)
		{
			TSharedPtr<FImportSaveState> Import;
			if (auto* Item = FindPackage(World->GetPackage(), &Import))
			{
				PrepareWorld(*Import, *Item); Item->bPrepared = true;
			}
		}
	});
	PreWorldHandle = FEditorDelegates::PreSaveWorldWithContext.AddLambda([](UWorld* World, FObjectPreSaveContext Context)
	{
		TSharedPtr<FImportSaveState> Import;
		if (auto* Item = FindPackage(World->GetPackage(), &Import))
		{
			Item->bBypassGuard = Context.IsFromAutoSave() || Context.IsCooking();
			if (!Item->bBypassGuard && !Item->bPrepared) { PrepareWorld(*Import, *Item); }
			Item->bPrepared = false;
		}
	});
	SavedHandle = FEditorDelegates::PostSaveWorldWithContext.AddLambda([](UWorld* World, FObjectPostSaveContext Context)
	{
		UPackage* Package = World->GetPackage();
		TSharedPtr<FImportSaveState> Import;
		if (auto* Item = FindPackage(Package, &Import); Item && Item->bWorld)
		{
			if (Item->bBypassGuard) { Item->bBypassGuard = false; return; }
			if (Context.SaveSucceeded())
			{
				ReportSave(*Import, TEXT("UnitySceneLevelSaved"), TEXT("Scene and generated dependencies saved: ") + Package->GetName(), Item->Asset.Get(), false);
			}
			else
			{
				Package->SetDirtyFlag(true);
				ReportSave(*Import, TEXT("UnitySceneLevelSaveFailed"), TEXT("Scene save failed; generated assets retained: ") + Package->GetName(), Item->Asset.Get(), true);
			}
		}
	});
}
}

void RegisterUnitySceneSaveDependencies(const TArray<UObject*>& Assets, UlilToonUnityPackageImportReport* Report)
{
	if (!Assets.ContainsByPredicate([](UObject* Asset) { return IsValid(Asset) && Asset->IsA<UWorld>(); })) { return; }
	auto Import = MakeShared<FImportSaveState>();
	Import->Report = Report;
	TMap<UPackage*, int32> Indices;
	for (UObject* Asset : Assets)
	{
		if (!IsValid(Asset) || !Asset->IsAsset()) { continue; }
		UPackage* Package = Asset->GetPackage();
		// Existing files (including replace-import mode) are never enlisted.
		if (Indices.Contains(Package) || FPackageName::DoesPackageExist(Package->GetName())) { continue; }
		Indices.Add(Package, Import->Packages.Num());
		auto& Item = Import->Packages.AddDefaulted_GetRef();
		Item.Package = Package; Item.Asset = Asset; Item.OriginalName = Package->GetName(); Item.bWorld = Asset->IsA<UWorld>();
		if (!Item.bWorld) { CacheInitialThumbnail(Asset); }
	}
	for (auto& Item : Import->Packages)
	{
		TArray<UObject*> Objects;
		GetObjectsWithPackage(Item.Package.Get(), Objects, EGetObjectsFlags::IncludeNestedObjects);
		for (UObject* Object : Objects)
		{
			TArray<UObject*> References;
			FReferenceFinder Finder(References, nullptr, false, true, false, true);
			Finder.FindReferences(Object);
			for (UObject* Ref : References)
			{
				if (Ref && Ref->GetPackage() != Item.Package.Get())
				{
					if (const int32* Index = Indices.Find(Ref->GetPackage())) { Item.Dependencies.AddUnique(*Index); }
				}
			}
		}
	}
	Imports.RemoveAll([](const auto& Old) { return !Old->Packages.ContainsByPredicate([](const auto& Item) { return Item.Package.IsValid(); }); });
	Imports.Add(Import);
	InstallHooks();
}

void ShutdownUnitySceneSaveCoordinator()
{
	FEditorFileUtils::OnPrepareWorldsForExplicitSave.Remove(PrepareHandle);
	FEditorDelegates::PreSaveWorldWithContext.Remove(PreWorldHandle);
	FEditorDelegates::PostSaveWorldWithContext.Remove(SavedHandle);
	if (GuardHandle.IsValid() && FCoreUObjectDelegates::IsPackageOKToSaveDelegate.GetHandle() == GuardHandle)
	{
		FCoreUObjectDelegates::IsPackageOKToSaveDelegate = PreviousSaveGuard;
	}
	PrepareHandle.Reset(); PreWorldHandle.Reset(); SavedHandle.Reset(); GuardHandle.Reset();
	PreviousSaveGuard.Unbind(); Imports.Reset();
}
