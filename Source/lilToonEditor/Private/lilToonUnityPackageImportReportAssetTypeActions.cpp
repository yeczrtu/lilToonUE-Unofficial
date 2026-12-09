#include "lilToonUnityPackageImportReportAssetTypeActions.h"

#include "Algo/StableSort.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonRendererSettings.h"
#include "lilToonUnityPackageImportData.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Styling/AppStyle.h"
#include "UnityExternalReferences.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonUnityReferences, Log, All);

namespace
{
using lilToon::Editor::MaterialEditorLayout::Localize;

UlilToonUnityPackageImportSession* FindSession(UlilToonUnityPackageImportReport* Report)
{
	if (UlilToonUnityPackageImportSession* Session = Report->Session.LoadSynchronous())
	{
		return Session;
	}
	// Reports written before they linked their session: the session that names this report as its last,
	// loaded from the registry (the importer saves both in the same folder, so look there first).
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	FARFilter Filter;
	Filter.ClassPaths.Add(UlilToonUnityPackageImportSession::StaticClass()->GetClassPathName());
	TArray<FAssetData> Sessions;
	Registry.GetAssets(Filter, Sessions);
	const FName ReportFolder = FName(*FPackageName::GetLongPackagePath(Report->GetOutermost()->GetName()));
	Algo::StableSortBy(Sessions, [&](const FAssetData& AssetData) { return AssetData.PackagePath == ReportFolder ? 0 : 1; });
	for (const FAssetData& AssetData : Sessions)
	{
		UlilToonUnityPackageImportSession* Session = Cast<UlilToonUnityPackageImportSession>(AssetData.GetAsset());
		if (IsValid(Session) && Session->LastReport == Report)
		{
			return Session;
		}
	}
	// Unsaved sessions are not in the registry yet.
	for (TObjectIterator<UlilToonUnityPackageImportSession> It; It; ++It)
	{
		if (IsValid(*It) && It->LastReport == Report)
		{
			return *It;
		}
	}
	return nullptr;
}

FText GetReferenceRootText()
{
	return FText::FromString(GetDefault<UlilToonRendererSettings>()->UnityPackageReferenceRoot.Path);
}

/** Logs and shows the warnings, and confirms the changes with a notification. */
void Report(const FText& Done, const FUnityReferenceCommandResult& Result)
{
	TArray<FString> Lines = Result.Warnings;
	if (Result.DirectReferenceCount > 0)
	{
		Lines.Add(FText::Format(Localize(
			TEXT("{0} reference(s) from other imports use these Unity assets directly and keep their current assets. Use Replace References in the Content Browser to change them."),
			TEXT("ほかの取り込みの {0} 件の参照はこれらの Unity アセットを直接参照しており、今の参照先のままです。変えるには、コンテンツブラウザーの「参照を置き換え」を使ってください。")),
			FText::AsNumber(Result.DirectReferenceCount)).ToString());
	}
	for (const FString& Line : Lines)
	{
		UE_LOG(LoglilToonUnityReferences, Warning, TEXT("%s"), *Line);
	}
	if (!Lines.IsEmpty())
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(FString::Join(Lines, TEXT("\n"))));
	}
	FNotificationInfo Info(FText::Format(Done, FText::AsNumber(Result.ResolvedCount), FText::AsNumber(Result.RetargetedCount)));
	Info.ExpireDuration = 5.f;
	FSlateNotificationManager::Get().AddNotification(Info);
}
}

FText FlilToonUnityPackageImportReportAssetTypeActions::GetName() const
{
	return NSLOCTEXT("lilToonUE", "lilToonUnityPackageImportReportAssetName", "lilToon Unity Package Import Report");
}

UClass* FlilToonUnityPackageImportReportAssetTypeActions::GetSupportedClass() const
{
	return UlilToonUnityPackageImportReport::StaticClass();
}

FColor FlilToonUnityPackageImportReportAssetTypeActions::GetTypeColor() const
{
	return FColor(120, 170, 255);
}

uint32 FlilToonUnityPackageImportReportAssetTypeActions::GetCategories()
{
	return AssetCategory;
}

const TArray<FText>& FlilToonUnityPackageImportReportAssetTypeActions::GetSubMenus() const
{
	static const TArray<FText> SubMenus
	{
		NSLOCTEXT("lilToonUE", "lilToonAssetSubMenu", "lilToon")
	};
	return SubMenus;
}

void FlilToonUnityPackageImportReportAssetTypeActions::GetActions(const TArray<UObject*>& InObjects, FMenuBuilder& MenuBuilder)
{
	const TArray<TWeakObjectPtr<UlilToonUnityPackageImportReport>> Reports = GetTypedWeakObjectPtrs<UlilToonUnityPackageImportReport>(InObjects);
	MenuBuilder.AddMenuEntry(
		Localize(TEXT("Use This Import for Shared Unity References"), TEXT("この取り込みを共有の参照先にする")),
		Localize(
			TEXT("Points the Unity reference addresses of the materials and textures this import provides at this import's assets, replacing their placeholders and redirectors. Use it when the same Unity asset was imported more than once."),
			TEXT("この取り込みが提供する材質とテクスチャの Unity 参照の住所を、この取り込みのアセットに向け直します（スタブとリダイレクターを置き換えます）。同じ Unity アセットを 2 回以上取り込んだときに使います。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Link"),
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonUnityPackageImportReportAssetTypeActions::ExecuteUseForSharedReferences, Reports)));
	MenuBuilder.AddMenuEntry(
		Localize(TEXT("Resolve Unity References Now"), TEXT("Unity の参照を今すぐ解決")),
		Localize(
			TEXT("Replaces every unedited placeholder under the Unity Reference Root whose asset an import now provides, and reports redirectors whose asset is gone."),
			TEXT("Unity Reference Root の下の、変更されていないスタブのうち、取り込み済みのアセットがあるものをすべて置き換えます。行き先がなくなったリダイレクターも報告します。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonUnityPackageImportReportAssetTypeActions::ExecuteResolveNow)));
}

void FlilToonUnityPackageImportReportAssetTypeActions::ExecuteUseForSharedReferences(TArray<TWeakObjectPtr<UlilToonUnityPackageImportReport>> Reports) const
{
	TArray<UlilToonUnityPackageImportSession*> Sessions;
	for (const TWeakObjectPtr<UlilToonUnityPackageImportReport>& Report : Reports)
	{
		if (UlilToonUnityPackageImportSession* Session = Report.IsValid() ? FindSession(Report.Get()) : nullptr)
		{
			Sessions.AddUnique(Session);
		}
	}
	if (Sessions.IsEmpty())
	{
		FMessageDialog::Open(EAppMsgType::Ok, Localize(
			TEXT("The import session of this report was not found."),
			TEXT("この Report の取り込みの Session が見つかりません。")));
		return;
	}
	if (FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(Localize(
		TEXT("Point the shared Unity references of the assets this import provides at this import?\n\nPlaceholders and redirectors under {0} are changed and saved. Loaded assets that use the previous assets switch when they are loaded again."),
		TEXT("この取り込みが提供するアセットの共有の Unity 参照を、この取り込みに向け直しますか？\n\n{0} の下のスタブとリダイレクターを書き換えて保存します。読み込み済みで前のアセットを使っているものは、読み込み直したときに切り替わります。")),
		GetReferenceRootText())) != EAppReturnType::Yes)
	{
		return;
	}

	FUnityReferenceCommandResult Total;
	for (UlilToonUnityPackageImportSession* Session : Sessions)
	{
		const FUnityReferenceCommandResult Result = UseImportForSharedUnityReferences(Session);
		Total.ResolvedCount += Result.ResolvedCount;
		Total.RetargetedCount += Result.RetargetedCount;
		Total.DirectReferenceCount += Result.DirectReferenceCount;
		Total.Warnings.Append(Result.Warnings);
	}
	Report(Localize(
		TEXT("Replaced {0} placeholder(s) and retargeted {1} redirector(s)."),
		TEXT("{0} 件のスタブを置き換え、{1} 件のリダイレクターを向け直しました。")), Total);
}

void FlilToonUnityPackageImportReportAssetTypeActions::ExecuteResolveNow() const
{
	if (FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(Localize(
		TEXT("Replace the unedited placeholders under {0} whose assets have been imported, and save them?"),
		TEXT("{0} の下の、変更されていないスタブのうち、アセットが取り込み済みのものを置き換えて保存しますか？")),
		GetReferenceRootText())) != EAppReturnType::Yes)
	{
		return;
	}
	Report(Localize(
		TEXT("Replaced {0} placeholder(s)."),
		TEXT("{0} 件のスタブを置き換えました。")), ResolveAllUnityReferencesNow());
}
