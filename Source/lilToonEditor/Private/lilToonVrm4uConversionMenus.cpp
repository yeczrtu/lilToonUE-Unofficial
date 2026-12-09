#include "lilToonVrm4uConversionMenus.h"

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/SkeletalMesh.h"
#include "lilToonEditorOperationReport.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonVrm4uConversionDialog.h"
#include "lilToonVrm4uConversionOperations.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/MessageDialog.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"

namespace lilToon::Vrm4u
{
namespace
{
using ::lilToon::Editor::MaterialEditorLayout::Localize;

void Execute(const TArray<FAssetData>& Assets, EDirection Direction)
{
	const bool bMeshes = Assets.ContainsByPredicate([](const FAssetData& Asset) { return Asset.IsInstanceOf<USkeletalMesh>(); });
	FConversionOptions Options;
	if (!ShowConversionDialog(Direction, bMeshes, Options)) { return; }

	TArray<UObject*> Sources;
	for (const FAssetData& Asset : Assets) { if (UObject* Object = Asset.GetAsset()) { Sources.Add(Object); } }
	const TArray<FString> Edited = FindEditedOutputs(Sources, Direction, Options);
	if (!Edited.IsEmpty())
	{
		const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNoCancel, FText::Format(Localize(
			TEXT("These outputs were edited after they were generated:\n{0}\n\nConverting replaces them, so the edits are lost.\nYes: replace them. No: keep them. Cancel: convert nothing."),
			TEXT("次の出力は生成後に編集されています:\n{0}\n\n変換すると置き換わり、編集内容は失われます。\nはい: 置き換える　いいえ: これらは残す　キャンセル: 何も変換しない")),
			FText::FromString(FString::Join(Edited, TEXT("\n")))));
		if (Answer == EAppReturnType::Cancel) { return; }
		Options.bOverwriteEditedOutputs = Answer == EAppReturnType::Yes;
	}
	TArray<TPair<FString, FlilToonEditorOperationResult>> Results;
	for (UObject* Source : Sources) { Results.Emplace(Source->GetName(), Convert(*Source, Direction, Options)); }
	::lilToon::Editor::ReportOperationResults(Direction == EDirection::Vrm4uTolilToon
		? Localize(TEXT("Converted {0} asset(s) from VRM4U to lilToon."), TEXT("{0} 件のアセットを VRM4U から lilToon に変換しました。"))
		: Localize(TEXT("Converted {0} asset(s) from lilToon to VRM4U."), TEXT("{0} 件のアセットを lilToon から VRM4U に変換しました。")), Results);
}

void AddEntry(FToolMenuSection& Section, const UContentBrowserAssetContextMenuContext& Context, EDirection Direction)
{
	TArray<FAssetData> Assets;
	for (const FAssetData& Asset : Context.SelectedAssets) { if (CanConvertAsset(Asset, Direction)) { Assets.Add(Asset); } }
	if (Assets.IsEmpty()) { return; }
	const bool bToVrm4u = Direction == EDirection::lilToonToVrm4u;
	FString Unavailable;
	const bool bAvailable = IsAvailable(&Unavailable);
	FText Tooltip = bToVrm4u
		? Localize(
			TEXT("Creates VRM4U MToon materials from the lilToon materials (for a mesh, from every slot). Nothing selected is changed unless you choose to replace the mesh slots."),
			TEXT("lilToon のマテリアルから VRM4U の MToon マテリアルを作ります（メッシュではすべてのスロットから）。メッシュのスロットの置き換えを選ばない限り、選んだアセットは変更しません。"))
		: Localize(
			TEXT("Creates lilToon materials from the VRM4U MToon materials (for a mesh, from every slot). Nothing selected is changed unless you choose to replace the mesh slots."),
			TEXT("VRM4U の MToon マテリアルから lilToon のマテリアルを作ります（メッシュではすべてのスロットから）。メッシュのスロットの置き換えを選ばない限り、選んだアセットは変更しません。"));
	if (!bAvailable) { Tooltip = FText::Format(INVTEXT("{0}\n\n{1}"), Tooltip, FText::FromString(Unavailable)); }
	FToolUIAction Action;
	Action.ExecuteAction = FToolMenuExecuteAction::CreateLambda([Assets, Direction](const FToolMenuContext&) { Execute(Assets, Direction); });
	Action.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([bAvailable](const FToolMenuContext&) { return bAvailable; });
	Section.AddMenuEntry(
		bToVrm4u ? FName(TEXT("lilToonConvertToVrm4u")) : FName(TEXT("lilToonConvertFromVrm4u")),
		bToVrm4u
			? Localize(TEXT("Convert to VRM4U Materials (lilToon)"), TEXT("VRM4U マテリアルに変換（lilToon）"))
			: Localize(TEXT("Convert VRM4U Materials to lilToon"), TEXT("VRM4U のマテリアルを lilToon に変換")),
		Tooltip,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
		Action);
}
}

void RegisterConversionMenus()
{
	for (UClass* Class : {UMaterialInstanceConstant::StaticClass(), USkeletalMesh::StaticClass()})
	{
		UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(Class);
		if (!Menu) { continue; }
		FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("GetAssetActions"));
		Section.AddDynamicEntry(TEXT("lilToonVrm4uConversion"), FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
		{
			// Judged from registry data only: opening the menu must not load assets.
			const UContentBrowserAssetContextMenuContext* Context = InSection.FindContext<UContentBrowserAssetContextMenuContext>();
			if (!Context) { return; }
			AddEntry(InSection, *Context, EDirection::Vrm4uTolilToon);
			AddEntry(InSection, *Context, EDirection::lilToonToVrm4u);
		}));
	}
}
}
