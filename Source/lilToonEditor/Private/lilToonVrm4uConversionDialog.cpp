#include "lilToonVrm4uConversionDialog.h"

#include "Framework/Application/SlateApplication.h"
#include "lilToonMaterialEditorLayout.h"
#include "Misc/App.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace lilToon::Vrm4u
{
namespace
{
using ::lilToon::Editor::MaterialEditorLayout::Localize;

FText TargetLabel(ETarget Target)
{
	switch (Target)
	{
	case ETarget::MToonLit: return Localize(TEXT("MToon Lit"), TEXT("MToon Lit"));
	case ETarget::Subsurface: return Localize(TEXT("Subsurface"), TEXT("Subsurface"));
	case ETarget::SubsurfaceProfile: return Localize(TEXT("Subsurface Profile"), TEXT("Subsurface Profile"));
	default: return Localize(TEXT("MToon Unlit"), TEXT("MToon Unlit"));
	}
}

TSharedRef<SWidget> MakeCheckBox(bool& bValue, const FText& Label, const FText& Tooltip)
{
	return SNew(SCheckBox)
		.IsChecked_Lambda([&bValue]() { return bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([&bValue](ECheckBoxState State) { bValue = State == ECheckBoxState::Checked; })
		.ToolTipText(Tooltip)
		[
			SNew(STextBlock).Text(Label)
		];
}
}

bool ShowConversionDialog(EDirection Direction, bool bMeshes, FConversionOptions& InOutOptions)
{
	if (FApp::IsUnattended() || !FSlateApplication::IsInitialized()) { return true; }
	FConversionOptions Options = InOutOptions;
	bool bAccepted = false;
	const bool bToVrm4u = Direction == EDirection::lilToonToVrm4u;

	TArray<TSharedPtr<ETarget>> Targets;
	for (ETarget Target : {ETarget::MToonUnlit, ETarget::MToonLit, ETarget::Subsurface, ETarget::SubsurfaceProfile})
	{
		Targets.Add(MakeShared<ETarget>(Target));
	}
	TSharedPtr<ETarget> InitialTarget = *Targets.FindByPredicate([&Options](const TSharedPtr<ETarget>& Item) { return *Item == Options.Target; });

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(bToVrm4u
			? Localize(TEXT("Convert to VRM4U Materials"), TEXT("VRM4U マテリアルに変換"))
			: Localize(TEXT("Convert VRM4U Materials to lilToon"), TEXT("VRM4U のマテリアルを lilToon に変換")))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMinimize(false)
		.SupportsMaximize(false);

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	Rows->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
	[
		SNew(STextBlock)
		.AutoWrapText(true)
		.Text(bToVrm4u
			? Localize(
				TEXT("Creates MI_<name>_VRM4U in a VRM4U folder next to each lilToon material. The lilToon materials are not changed."),
				TEXT("lilToon マテリアルごとに、隣の VRM4U フォルダーへ MI_<名前>_VRM4U を作ります。lilToon のマテリアルは変更しません。"))
			: Localize(
				TEXT("Creates MI_<name> and MI_<name>_UEStandard in a lilToon/Materials folder next to each VRM4U material. The VRM4U materials are not changed."),
				TEXT("VRM4U のマテリアルごとに、隣の lilToon/Materials フォルダーへ MI_<名前> と MI_<名前>_UEStandard を作ります。VRM4U のマテリアルは変更しません。")))
	];
	if (bToVrm4u)
	{
		Rows->AddSlot().AutoHeight().Padding(0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(STextBlock).Text(Localize(TEXT("VRM4U material type"), TEXT("VRM4U のマテリアルの種類")))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SComboBox<TSharedPtr<ETarget>>)
				.OptionsSource(&Targets)
				.InitiallySelectedItem(InitialTarget)
				.OnGenerateWidget_Lambda([](TSharedPtr<ETarget> Item) { return SNew(STextBlock).Text(TargetLabel(*Item)); })
				.OnSelectionChanged_Lambda([&Options](TSharedPtr<ETarget> Item, ESelectInfo::Type) { if (Item) { Options.Target = *Item; } })
				[
					SNew(STextBlock).Text_Lambda([&Options]() { return TargetLabel(Options.Target); })
				]
			]
		];
	}
	if (bMeshes)
	{
		Rows->AddSlot().AutoHeight().Padding(0, 4)
		[
			MakeCheckBox(Options.bCreatePreviewBlueprint,
				Localize(TEXT("Create a preview Blueprint"), TEXT("プレビュー Blueprint を作る")),
				bToVrm4u
					? Localize(TEXT("BP_<mesh>_VRM4U: a Skeletal Mesh Actor showing the mesh with the converted materials."), TEXT("BP_<メッシュ>_VRM4U: 変換したマテリアルでメッシュを表示する Skeletal Mesh Actor です。"))
					: Localize(TEXT("BP_<mesh>_lilToon: a lilToon Skeletal Mesh Actor showing the mesh with the converted materials."), TEXT("BP_<メッシュ>_lilToon: 変換したマテリアルでメッシュを表示する lilToon Skeletal Mesh Actor です。")))
		];
		Rows->AddSlot().AutoHeight().Padding(0, 4)
		[
			MakeCheckBox(Options.bReplaceMeshSlots,
				Localize(TEXT("Replace the mesh's own material slots"), TEXT("メッシュのマテリアルスロットも置き換える")),
				bToVrm4u
					? Localize(TEXT("Assigns the VRM4U materials to the mesh asset. Can be undone."), TEXT("メッシュアセットに VRM4U のマテリアルを割り当てます。元に戻せます。"))
					: Localize(TEXT("Assigns the _UEStandard materials to the mesh asset, as lilToon imports do. Can be undone."), TEXT("lilToon のインポートと同じく、メッシュアセットに _UEStandard のマテリアルを割り当てます。元に戻せます。")))
		];
	}
	Rows->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 12, 0, 0)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
		[
			SNew(SButton)
			.Text(Localize(TEXT("Convert"), TEXT("変換")))
			.OnClicked_Lambda([&bAccepted, &Window]() { bAccepted = true; Window->RequestDestroyWindow(); return FReply::Handled(); })
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SButton)
			.Text(Localize(TEXT("Cancel"), TEXT("キャンセル")))
			.OnClicked_Lambda([&Window]() { Window->RequestDestroyWindow(); return FReply::Handled(); })
		]
	];
	Window->SetContent(
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
		.Padding(16)
		[
			SNew(SBox).WidthOverride(480)[Rows]
		]);

	FSlateApplication::Get().AddModalWindow(Window, FSlateApplication::Get().FindBestParentWindowForDialogs(TSharedPtr<SWidget>()), false);
	if (bAccepted) { InOutOptions = Options; }
	return bAccepted;
}
}
