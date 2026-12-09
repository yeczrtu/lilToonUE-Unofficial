#include "lilToonUnityPackageImportDialog.h"

#include "lilToonMaterialEditorLayout.h"
#include "lilToonRendererSettings.h"

#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Input/Reply.h"
#include "SPrimaryButton.h"
#include "SWarningOrErrorBox.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace lilToon::Editor::UnityPackageImportDialog
{
namespace
{
using lilToon::Editor::MaterialEditorLayout::IsJapaneseCulture;
using lilToon::Editor::MaterialEditorLayout::Localize;
using FOptions = FlilToonUnityPackageImportOptions;
using FPreview = UE::lilToon::UnityPackage::FImportPreview;

/**
 * One checkbox. The English label and description are the DisplayName and ToolTip of the
 * project setting the option defaults to, so the dialog and Project Settings read the same.
 */
struct FOptionRow
{
	bool FOptions::* Member;
	/** The row is disabled while this option is off; null for an independent row. */
	bool FOptions::* Parent;
	const TCHAR* SettingName;
	const TCHAR* LabelJa;
	const TCHAR* TooltipJa;
	/** What the package holds for the option to act on. A fact about the source, not a promise of output. */
	int32 FPreview::* Count;
	const TCHAR* CountLabelEn;
	const TCHAR* CountLabelJa;
	const TCHAR* CountTooltipEn;
	const TCHAR* CountTooltipJa;
};

const FOptionRow OptionRows[] = {
	{
		&FOptions::bImportUnityAnimatorGraphs, nullptr,
		TEXT("bUnityPackageImportAnimatorGraphs"),
		TEXT("Animator の BlendTree を BlendSpace に変換"),
		TEXT("Unity の BlendTree と Animator Controller を読み、編集できる BlendSpace を生成します。AnimationClip を、それを再生する Animator Controller と対応付けるのにも使います。ステートマシンを生成するには「Animator の Animation Blueprint を作成」も有効にしてください。"),
		&FPreview::AnimatorControllers,
		TEXT("Animator Controllers"), TEXT("Animator Controller"),
		TEXT("Animator Controllers and Animator Override Controllers in the package."),
		TEXT("パッケージ内の Animator Controller と Animator Override Controller の数です。"),
	},
	{
		&FOptions::bCreateUnityAnimatorBlueprints, &FOptions::bImportUnityAnimatorGraphs,
		TEXT("bUnityPackageCreateAnimatorBlueprints"),
		TEXT("Animator の Animation Blueprint を作成"),
		TEXT("Animator Controller から Animation Blueprint、Copy Pose 用の Blueprint、再生用のアセットを生成してコンパイルします。インポート時間が延びるため、既定はオフです。オフでも Animation Sequence と BlendSpace は取り込みます。生成した Controller は、明示的に有効にするまで動きません。"),
		&FPreview::AnimatorControllers,
		TEXT("Animator Controllers"), TEXT("Animator Controller"),
		TEXT("Animator Controllers and Animator Override Controllers in the package."),
		TEXT("パッケージ内の Animator Controller と Animator Override Controller の数です。"),
	},
	{
		&FOptions::bCreateHumanoidControlRig, nullptr,
		TEXT("bUnityPackageCreateHumanoidControlRig"),
		TEXT("Humanoid 用 Control Rig を作成"),
		TEXT("対応する Unity Humanoid のメッシュごとに、全身の FK、手足の IK、Sequencer へのベイクを備えた、編集できるアニメーション用 Control Rig を生成します。"),
		&FPreview::HumanoidModels,
		TEXT("Humanoid models"), TEXT("Humanoid モデル"),
		TEXT("Models whose Animation Type is Humanoid. A model the rig cannot be built for is skipped and reported."),
		TEXT("Animation Type が Humanoid のモデルの数です。リグを作れないモデルはスキップし、Import Report に記録します。"),
	},
	{
		&FOptions::bCreateHumanoidRetargetAssets, nullptr,
		TEXT("bUnityPackageCreateHumanoidRetargetAssets"),
		TEXT("リターゲット用アセット（IK Rig と A ポーズ）を作成"),
		TEXT("対応する Humanoid のスケルタルメッシュごとに、手足の IK を備えたリターゲット用の IK Rig と、45 度の A ポーズの Animation Sequence を生成します。IK Retargeter は手動で作成し、生成した Animation Sequence の最初のフレームを読み込んでください。"),
		&FPreview::HumanoidModels,
		TEXT("Humanoid models"), TEXT("Humanoid モデル"),
		TEXT("Models whose Animation Type is Humanoid. A model the rig cannot be built for is skipped and reported."),
		TEXT("Animation Type が Humanoid のモデルの数です。リグを作れないモデルはスキップし、Import Report に記録します。"),
	},
	{
		&FOptions::bCreateSecondaryMotionControlRig, nullptr,
		TEXT("bUnityPackageCreateSecondaryMotionControlRig"),
		TEXT("揺れ物のセットアップを作成"),
		TEXT("揺れ物の設定（VRChat PhysBone、DynamicBone）を Post Process Animation Blueprint に変換し、動かすスケルタルメッシュに割り当てます。変換方式はプロジェクト設定の Secondary Motion Converter で決まります。揺れ物の Data Asset は、この設定に関係なく作成します。"),
		&FPreview::SecondaryMotionSources,
		TEXT("PhysBone / DynamicBone"), TEXT("PhysBone / DynamicBone"),
		TEXT("Prefabs and Scenes that hold a PhysBone or DynamicBone component."),
		TEXT("PhysBone または DynamicBone のコンポーネントを持つ Prefab と Scene の数です。"),
	},
	{
		&FOptions::bCreateQueryCollision, nullptr,
		TEXT("bUnityPackageCreateQueryCollision"),
		TEXT("クエリ用のコリジョンを作成"),
		TEXT("プレビュー Blueprint のスケルタルメッシュごとにフィジックスアセットを生成し、コンポーネントを、どのトレースチャンネルにも反応しないクエリ専用のコリジョンにします。CineCamera のフォーカスのスポイトやアクター配置など、オブジェクトタイプのトレースがキャラに当たるようになります。ボディは粗いカプセルで、コンポーネントの Bounds は変えません。オフのときキャラはコリジョンを持ちません（UE のスケルタルメッシュコンポーネントの既定と同じ）。"),
		&FPreview::Prefabs,
		TEXT("Prefabs"), TEXT("Prefab"),
		TEXT("Prefabs in the package. Scenes also get the collision."),
		TEXT("パッケージ内の Prefab の数です。Scene のキャラにも作成します。"),
	},
};

const FProperty* FindSetting(const FOptionRow& Row)
{
	const FProperty* Property = UlilToonRendererSettings::StaticClass()->FindPropertyByName(Row.SettingName);
	ensureMsgf(Property, TEXT("Import dialog option has no project setting named %s."), Row.SettingName);
	return Property;
}

FText GetRowLabel(const FOptionRow& Row)
{
	const FProperty* Property = IsJapaneseCulture() ? nullptr : FindSetting(Row);
	return Property ? Property->GetDisplayNameText() : FText::FromString(Row.LabelJa);
}

FText GetRowTooltip(const FOptionRow& Row)
{
	const FProperty* Property = IsJapaneseCulture() ? nullptr : FindSetting(Row);
	return Property ? Property->GetToolTipText() : FText::FromString(Row.TooltipJa);
}

FText GetRowCount(const FOptionRow& Row, const FPreview& Preview)
{
	const int32 Count = Preview.*Row.Count;
	return FText::Format(
		Localize(TEXT("{0}: {1}"), TEXT("{0} {1}")),
		Localize(Row.CountLabelEn, Row.CountLabelJa),
		Count > 0 ? FText::AsNumber(Count) : Localize(TEXT("none"), TEXT("なし")));
}

FText GetContentsText(const FPreview& Preview)
{
	struct FKind
	{
		int32 Count;
		const TCHAR* LabelEn;
		const TCHAR* LabelJa;
	};
	const FKind Kinds[] = {
		{Preview.Prefabs, TEXT("Prefabs"), TEXT("Prefab")},
		{Preview.Scenes, TEXT("Scenes"), TEXT("Scene")},
		{Preview.Models, TEXT("Models"), TEXT("モデル")},
		{Preview.Materials, TEXT("Materials"), TEXT("マテリアル")},
		{Preview.Textures, TEXT("Textures"), TEXT("テクスチャ")},
		{Preview.AnimationClips, TEXT("AnimationClips"), TEXT("AnimationClip")},
		{Preview.AnimatorControllers, TEXT("Animator Controllers"), TEXT("Animator Controller")},
	};
	TArray<FText> Parts;
	for (const FKind& Kind : Kinds)
	{
		if (Kind.Count > 0)
		{
			Parts.Add(FText::Format(
				Localize(TEXT("{0}: {1}"), TEXT("{0} {1}")),
				Localize(Kind.LabelEn, Kind.LabelJa),
				FText::AsNumber(Kind.Count)));
		}
	}
	return Parts.IsEmpty()
		? Localize(
			TEXT("No Prefab, Scene, model, material, texture or animation was found."),
			TEXT("Prefab、Scene、モデル、マテリアル、テクスチャ、アニメーションが見つかりません。"))
		: FText::Join(Localize(TEXT("  ·  "), TEXT(" ・ ")), Parts);
}

bool IsDeferredOption(bool FOptions::* Member)
{
	for (bool FOptions::* const Option : UE::lilToon::UnityPackage::DeferredImportOptions)
	{
		if (Option == Member) { return true; }
	}
	return false;
}

bool DiffersFrom(const FOptions& A, const FOptions& B)
{
	for (bool FOptions::* const Option : UE::lilToon::UnityPackage::DeferredImportOptions)
	{
		if (A.*Option != B.*Option) { return true; }
	}
	return false;
}

class SImportDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SImportDialog) {}
		SLATE_ARGUMENT(const FPreview*, Preview)
		SLATE_ARGUMENT(FOptions, ProjectDefaults)
		SLATE_ARGUMENT(FOptions, InitialOptions)
		SLATE_ARGUMENT(TWeakPtr<SWindow>, Window)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ProjectDefaults = InArgs._ProjectDefaults;
		Options = InArgs._InitialOptions;
		Window = InArgs._Window;
		const FPreview& Preview = *InArgs._Preview;

		const FSlateFontInfo HeaderFont = FAppStyle::GetFontStyle("NormalFontBold");
		const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);

		Body->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("HeadingExtraSmall"))
			.Text(FText::FromString(Preview.SourceFileName))
			.AutoWrapText(true)
		];
		Body->AddSlot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Localize(TEXT("Destination"), TEXT("出力先")))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text(Preview.DestinationRoot.IsEmpty()
					? Localize(TEXT("No free folder could be found."), TEXT("空いているフォルダーが見つかりません。"))
					: FText::FromString(Preview.DestinationRoot))
			]
		];
		if (Preview.bDestinationIsolated)
		{
			Body->AddSlot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Localize(
					TEXT("The folder you chose already holds assets, so the import creates a folder of its own. Existing assets are not modified."),
					TEXT("選んだフォルダーにアセットがあるため、重ならない専用のフォルダーに作成します。既存のアセットは変更しません。")))
			];
		}

		Body->AddSlot().AutoHeight().Padding(0.0f, 14.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock).Font(HeaderFont).Text(Localize(TEXT("Package contents"), TEXT("パッケージの内容")))
		];
		Body->AddSlot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true).Text(GetContentsText(Preview))
		];

		if (Preview.MissingShaderMaterials > 0)
		{
			Body->AddSlot().AutoHeight().Padding(0.0f, 12.0f, 0.0f, 0.0f)
			[
				SNew(SWarningOrErrorBox)
				.MessageStyle(EMessageStyle::Warning)
				.Message(FText::Format(
					Localize(
						TEXT("Materials whose shader was not found: {0}. Imported now, each is converted from its base color and texture only. To fix this, cancel, add the Unity project folder to Unity Shader Search Directories in Project Settings, and import again. Cancelling also skips the other files of this import."),
						TEXT("シェーダーが見つからないマテリアルが {0} 個あります。このままインポートすると、基本色とテクスチャだけで変換します。解決するには、キャンセルして Project Settings の Unity Shader Search Directories に Unity プロジェクトのフォルダーを指定し、もう一度インポートしてください。キャンセルすると、同時に選んだ残りのファイルも取り込みません。")),
					FText::AsNumber(Preview.MissingShaderMaterials)))
			];
		}

		Body->AddSlot().AutoHeight().Padding(0.0f, 14.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock).Font(HeaderFont).Text(Localize(TEXT("Additional outputs"), TEXT("追加で生成するもの")))
		];
		for (const FOptionRow& Row : OptionRows)
		{
			checkf(IsDeferredOption(Row.Member), TEXT("An import dialog row must be one of the DeferredImportOptions."));
			Body->AddSlot().AutoHeight().Padding(Row.Parent ? 20.0f : 0.0f, 2.0f, 0.0f, 2.0f)
			[
				MakeOptionRow(Row, Preview)
			];
		}

		Body->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0.0f, 10.0f, 0.0f, 0.0f)
		[
			SAssignNew(ResetButton, SButton)
			.Text(Localize(TEXT("Reset to Project Settings"), TEXT("プロジェクト設定の値に戻す")))
			.ToolTipText(Localize(
				TEXT("Restores the values of Project Settings > Plugins > lilToon Renderer > Importer > Unity Package. Change the defaults there."),
				TEXT("Project Settings > Plugins > lilToon Renderer > Importer > Unity Package の値に戻します。既定値はそこで変更できます。")))
			.IsEnabled_Lambda([this] { return DiffersFrom(Options, ProjectDefaults); })
			.OnClicked_Lambda([this]
			{
				for (bool FOptions::* const Option : UE::lilToon::UnityPackage::DeferredImportOptions)
				{
					Options.*Option = ProjectDefaults.*Option;
				}
				return FReply::Handled();
			})
		];

		Body->AddSlot().AutoHeight().Padding(0.0f, 14.0f, 0.0f, 10.0f)
		[
			SNew(SSeparator)
		];
		Body->AddSlot().AutoHeight().HAlign(HAlign_Right)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SAssignNew(ImportButton, SPrimaryButton)
				.Text(Localize(TEXT("Import"), TEXT("インポート")))
				.OnClicked(this, &SImportDialog::Close, EResult::Import)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SAssignNew(ImportAllButton, SButton)
				.Text(Localize(TEXT("Import All"), TEXT("すべてインポート")))
				.ToolTipText(Localize(
					TEXT("Imports this file, then the other files of this import with the same options without asking again."),
					TEXT("このファイルを取り込み、同時に選んだ残りのファイルも、同じ設定で確認なしに取り込みます。")))
				.OnClicked(this, &SImportDialog::Close, EResult::ImportAll)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SAssignNew(CancelButton, SButton)
				.Text(Localize(TEXT("Cancel"), TEXT("キャンセル")))
				.ToolTipText(Localize(
					TEXT("Creates nothing. The other files of this import are skipped as well."),
					TEXT("何も作成しません。同時に選んだ残りのファイルも取り込みません。")))
				.OnClicked(this, &SImportDialog::Close, EResult::Cancel)
			]
		];

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(580.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
				.Padding(16.0f)
				[
					Body
				]
			]
		];
	}

	virtual bool SupportsKeyboardFocus() const override { return true; }

	virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		// Enter imports unless a button has the focus. A focused checkbox would otherwise take
		// it as a toggle; a focused button keeps it, so Enter on Cancel still cancels.
		if (InKeyEvent.GetKey() == EKeys::Enter && !HasButtonFocus())
		{
			return Close(EResult::Import);
		}
		return SCompoundWidget::OnPreviewKeyDown(MyGeometry, InKeyEvent);
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			return Close(EResult::Cancel);
		}
		return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

	EResult GetResult() const { return Result; }
	const FOptions& GetOptions() const { return Options; }
	TSharedPtr<SWidget> GetImportButton() const { return ImportButton; }

private:
	TSharedRef<SWidget> MakeOptionRow(const FOptionRow& Row, const FPreview& Preview)
	{
		const auto IsRowEnabled = [this, Parent = Row.Parent] { return !Parent || Options.*Parent; };
		return SNew(SHorizontalBox)
			.ToolTipText(GetRowTooltip(Row))
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsEnabled_Lambda(IsRowEnabled)
				.IsChecked_Lambda([this, Member = Row.Member] { return Options.*Member ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, Member = Row.Member](ECheckBoxState State) { Options.*Member = State == ECheckBoxState::Checked; })
				[
					SNew(STextBlock).Text(GetRowLabel(Row))
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SSpacer)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(GetRowCount(Row, Preview))
				.ToolTipText(Localize(Row.CountTooltipEn, Row.CountTooltipJa))
			];
	}

	bool HasButtonFocus() const
	{
		for (const TSharedPtr<SWidget>& Button : {ImportButton, ImportAllButton, CancelButton, ResetButton})
		{
			// Reset keeps the focus when it disables itself; Enter then imports rather than doing nothing.
			if (Button.IsValid() && Button->IsEnabled() && Button->HasAnyUserFocusOrFocusedDescendants()) { return true; }
		}
		return false;
	}

	FReply Close(EResult InResult)
	{
		Result = InResult;
		if (const TSharedPtr<SWindow> Pinned = Window.Pin())
		{
			Pinned->RequestDestroyWindow();
		}
		return FReply::Handled();
	}

	FOptions ProjectDefaults;
	FOptions Options;
	TWeakPtr<SWindow> Window;
	TSharedPtr<SWidget> ImportButton;
	TSharedPtr<SWidget> ImportAllButton;
	TSharedPtr<SWidget> CancelButton;
	TSharedPtr<SWidget> ResetButton;
	/** Closing the window by its title bar is a cancel. */
	EResult Result = EResult::Cancel;
};
}

EResult Show(const FPreview& Preview, const FOptions& ProjectDefaults, FOptions& InOutOptions)
{
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(Localize(TEXT("Import unitypackage"), TEXT("unitypackage のインポート")))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false);
	TSharedPtr<SImportDialog> Dialog;
	Window->SetContent(
		SAssignNew(Dialog, SImportDialog)
		.Preview(&Preview)
		.ProjectDefaults(ProjectDefaults)
		.InitialOptions(InOutOptions)
		.Window(Window));
	Window->SetWidgetToFocusOnActivate(Dialog->GetImportButton());

	// Returns when the window closes.
	FSlateApplication::Get().AddModalWindow(
		Window,
		FSlateApplication::Get().FindBestParentWindowForDialogs(TSharedPtr<SWidget>()),
		false);

	if (Dialog->GetResult() != EResult::Cancel)
	{
		for (bool FOptions::* const Option : UE::lilToon::UnityPackage::DeferredImportOptions)
		{
			InOutOptions.*Option = Dialog->GetOptions().*Option;
		}
	}
	return Dialog->GetResult();
}
}
