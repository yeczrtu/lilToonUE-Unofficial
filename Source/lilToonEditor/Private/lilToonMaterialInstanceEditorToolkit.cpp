#include "lilToonMaterialInstanceEditorToolkit.h"

#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IPropertyRowGenerator.h"
#include "Materials/Material.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SBoxPanel.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonMaterialEditorOperations.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialInstanceDetails.h"

const FName FlilToonMaterialInstanceEditorToolkit::ToolkitFName(TEXT("lilToonMaterialInstanceEditor"));
const FName FlilToonMaterialInstanceEditorToolkit::SettingsTabId(TEXT("lilToonMaterialInstanceEditor_Settings"));

void FlilToonMaterialInstanceEditorToolkit::OpenEditor(
	UlilToonMaterialInstance* MaterialInstance,
	const TSharedPtr<IToolkitHost>& EditWithinLevelEditor)
{
	if (!MaterialInstance || !GEditor)
	{
		return;
	}

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	for (IAssetEditorInstance* ExistingEditor : AssetEditorSubsystem->FindEditorsForAsset(MaterialInstance))
	{
		if (ExistingEditor && ExistingEditor->GetEditorName() == ToolkitFName)
		{
			ExistingEditor->FocusWindow(MaterialInstance);
			return;
		}
	}

	TSharedRef<FlilToonMaterialInstanceEditorToolkit> Editor =
		MakeShared<FlilToonMaterialInstanceEditorToolkit>();
	Editor->Initialize(MaterialInstance, EditWithinLevelEditor);
}

FlilToonMaterialInstanceEditorToolkit::~FlilToonMaterialInstanceEditorToolkit()
{
	if (PropertyRowGenerator.IsValid())
	{
		PropertyRowGenerator->OnFinishedChangingProperties().RemoveAll(this);
		PropertyRowGenerator->OnRowsRefreshed().RemoveAll(this);
	}
	if (GEditor)
	{
		GEditor->UnregisterForUndo(this);
	}
}

void FlilToonMaterialInstanceEditorToolkit::Initialize(
	UlilToonMaterialInstance* InMaterialInstance,
	const TSharedPtr<IToolkitHost>& InitToolkitHost)
{
	check(InMaterialInstance);
	MaterialInstance = InMaterialInstance;
	bRawMode = false;

	FPropertyEditorModule& PropertyEditorModule =
		FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	FPropertyRowGeneratorArgs GeneratorArgs;
	PropertyRowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(GeneratorArgs);
	EditorPanelBuilder = MakeShared<FlilToonMaterialInstanceDetails>(
		TWeakPtr<FlilToonMaterialInstanceEditorToolkit>(SharedThis(this)));
	PropertyRowGenerator->OnFinishedChangingProperties().AddSP(
		SharedThis(this),
		&FlilToonMaterialInstanceEditorToolkit::HandleFinishedChangingProperties);
	PropertyRowGenerator->OnRowsRefreshed().AddSP(
		SharedThis(this),
		&FlilToonMaterialInstanceEditorToolkit::HandlePropertyRowsRefreshed);
	PropertyRowGenerator->SetObjects({ InMaterialInstance });

	const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout =
		FTabManager::NewLayout(TEXT("Standalone_lilToonMaterialInstanceEditor_Layout_v2"))
		->AddArea(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split(
				FTabManager::NewStack()
					->SetHideTabWell(true)
					->SetForegroundTab(SettingsTabId)
					->AddTab(SettingsTabId, ETabState::OpenedTab)));

	InitAssetEditor(
		// A shared world-centric tab ID cannot satisfy the one-asset-per-tab
		// contract. Keep this single-document editor standalone even when the
		// activation originated from a level-editor toolkit host.
		EToolkitMode::Standalone,
		InitToolkitHost,
		ToolkitFName,
		StandaloneDefaultLayout,
		true,
		true,
		InMaterialInstance);

	ExtendToolbar();
	RegenerateMenusAndToolbars();
	GEditor->RegisterForUndo(this);
}

void FlilToonMaterialInstanceEditorToolkit::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(
		lilToon::Editor::MaterialEditorLayout::Localize(TEXT("lilToon Material"), TEXT("lilToonマテリアル")));
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	InTabManager->RegisterTabSpawner(
		SettingsTabId,
		FOnSpawnTab::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::SpawnSettingsTab))
		.SetDisplayName(lilToon::Editor::MaterialEditorLayout::Localize(TEXT("Settings"), TEXT("設定")))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("LevelEditor.Tabs.Details")));
}

void FlilToonMaterialInstanceEditorToolkit::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	InTabManager->UnregisterTabSpawner(SettingsTabId);
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
}

FName FlilToonMaterialInstanceEditorToolkit::GetToolkitFName() const
{
	return ToolkitFName;
}

FText FlilToonMaterialInstanceEditorToolkit::GetBaseToolkitName() const
{
	return lilToon::Editor::MaterialEditorLayout::Localize(
		TEXT("lilToon Material Instance"),
		TEXT("lilToonマテリアルインスタンス"));
}

FString FlilToonMaterialInstanceEditorToolkit::GetWorldCentricTabPrefix() const
{
	return TEXT("lilToon ");
}

FLinearColor FlilToonMaterialInstanceEditorToolkit::GetWorldCentricTabColorScale() const
{
	return FLinearColor(0.18f, 0.52f, 1.0f, 0.5f);
}

void FlilToonMaterialInstanceEditorToolkit::PostUndo(const bool bSuccess)
{
	if (bSuccess)
	{
		RefreshAfterExternalChange();
	}
}

void FlilToonMaterialInstanceEditorToolkit::PostRedo(const bool bSuccess)
{
	PostUndo(bSuccess);
}

bool FlilToonMaterialInstanceEditorToolkit::IsRawMode() const
{
	return bRawMode;
}

const FText& FlilToonMaterialInstanceEditorToolkit::GetSearchText() const
{
	return SearchText;
}

bool FlilToonMaterialInstanceEditorToolkit::IsChildExpanded(
	const FName ChildId,
	const bool bDefaultExpanded) const
{
	if (const bool* State = ChildExpansionStates.Find(ChildId))
	{
		return *State;
	}
	return bDefaultExpanded;
}

void FlilToonMaterialInstanceEditorToolkit::ToggleChildExpansion(const FName ChildId)
{
	ChildExpansionStates.FindOrAdd(ChildId) = !IsChildExpanded(ChildId, false);
	RequestDetailsRefresh();
}

bool FlilToonMaterialInstanceEditorToolkit::IsSectionExpanded(
	const FName SectionId,
	const bool bDefaultExpanded) const
{
	if (const bool* State = SectionExpansionStates.Find(SectionId))
	{
		return *State;
	}
	return bDefaultExpanded;
}

void FlilToonMaterialInstanceEditorToolkit::OnSectionExpansionChanged(
	const FName SectionId,
	const bool bExpanded)
{
	SectionExpansionStates.FindOrAdd(SectionId) = bExpanded;
}

void FlilToonMaterialInstanceEditorToolkit::RequestDetailsRefresh()
{
	RebuildEditorPanel();
}

TSharedRef<SDockTab> FlilToonMaterialInstanceEditorToolkit::SpawnSettingsTab(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId().TabType == SettingsTabId);
	return SNew(SDockTab)
		.Label(lilToon::Editor::MaterialEditorLayout::Localize(TEXT("Settings"), TEXT("設定")))
		[
			SNew(SBorder)
			.Padding(4.0f)
			.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2.0f, 2.0f, 2.0f, 5.0f)
				[
					SNew(SSearchBox)
					.HintText(lilToon::Editor::MaterialEditorLayout::Localize(
						TEXT("Search settings, property paths, or Unity names"),
						TEXT("設定、プロパティパス、Unity名を検索")))
					.OnTextChanged(this, &FlilToonMaterialInstanceEditorToolkit::HandleSearchTextChanged)
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(EditorPanelHost, SBox)
						[
							EditorPanelBuilder->BuildStandaloneEditor(
								GetMaterialInstance(),
								PropertyRowGenerator.ToSharedRef())
						]
					]
				]
			]
		];
}

void FlilToonMaterialInstanceEditorToolkit::ExtendToolbar()
{
	TSharedRef<FExtender> ToolbarExtender = MakeShared<FExtender>();
	ToolbarExtender->AddToolBarExtension(
		TEXT("Asset"),
		EExtensionHook::After,
		GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::FillToolbar));
	AddToolbarExtender(ToolbarExtender);
}

void FlilToonMaterialInstanceEditorToolkit::FillToolbar(FToolBarBuilder& ToolbarBuilder)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	ToolbarBuilder.BeginSection(TEXT("lilToonMaterial"));
	ToolbarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::HandleSyncUnityAliases)),
		NAME_None,
		Localize(TEXT("Sync Unity Aliases"), TEXT("Unity aliasから同期")),
		Localize(
			TEXT("Copy serialized lilToon shader aliases into the canonical material definition."),
			TEXT("保存済みのlilToonシェーダーaliasを正規マテリアル定義へ同期します。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Import")));
	ToolbarBuilder.AddToolBarButton(
		FUIAction(
			FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::HandleResetParent),
			FCanExecuteAction(),
			FIsActionChecked(),
			FIsActionButtonVisible::CreateSP(
				this,
				&FlilToonMaterialInstanceEditorToolkit::ShouldShowResetParent)),
		NAME_None,
		Localize(TEXT("Reapply Parameters"), TEXT("設定を再適用")),
		Localize(
			TEXT("Reapply the current material definition while keeping each selected parent."),
			TEXT("選択されている親を維持して、現在のマテリアル設定を再適用します。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Wrench")));
	ToolbarBuilder.AddSeparator();
	ToolbarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::HandleExpandAll)),
		NAME_None,
		Localize(TEXT("Expand All"), TEXT("全展開")),
		Localize(TEXT("Expand every visible section."), TEXT("表示中の全セクションを展開します。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Plus")));
	ToolbarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::HandleCollapseAll)),
		NAME_None,
		Localize(TEXT("Collapse All"), TEXT("全折り畳み")),
		Localize(TEXT("Collapse every section."), TEXT("全セクションを折り畳みます。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Minus")));
	ToolbarBuilder.AddToolBarButton(
		FUIAction(
			FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::HandleToggleRaw),
			FCanExecuteAction(),
			FIsActionChecked::CreateSP(this, &FlilToonMaterialInstanceEditorToolkit::IsRawMode)),
		NAME_None,
		Localize(TEXT("Raw"), TEXT("Raw表示")),
		Localize(
			TEXT("Show all canonical properties and ignore normal visibility conditions."),
			TEXT("通常の表示条件を無視し、正規の項目をすべて表示します。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Settings")),
		EUserInterfaceActionType::ToggleButton);
	ToolbarBuilder.EndSection();
}

void FlilToonMaterialInstanceEditorToolkit::HandleFinishedChangingProperties(
	const FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName ChangedName = PropertyChangedEvent.GetPropertyName();
	const bool bControlsVisibility = lilToon::Editor::MaterialEditorLayout::GetProperties().ContainsByPredicate(
		[ChangedName](const FlilToonMaterialEditorProperty& Property)
		{
			return Property.bController && ChangedName == FName(Property.Name);
		});
	if (bControlsVisibility)
	{
		RequestDetailsRefresh();
	}
}

void FlilToonMaterialInstanceEditorToolkit::HandleSyncUnityAliases()
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	if (FMessageDialog::Open(
			EAppMsgType::YesNo,
			Localize(
				TEXT("Overwrite matching canonical values from serialized Unity/lilToon aliases?"),
				TEXT("保存済みのUnity/lilToon aliasから一致する正規値を上書きしますか？"))) != EAppReturnType::Yes)
	{
		return;
	}

	bool bChanged = false;
	if (lilToon::Editor::MaterialEditorOperations::SyncFromUnityAliases(GetMaterialInstance(), bChanged))
	{
		FMessageDialog::Open(
			EAppMsgType::Ok,
			bChanged
				? Localize(TEXT("Unity aliases were synchronized."), TEXT("Unity aliasを同期しました。"))
				: Localize(TEXT("No matching alias values changed."), TEXT("変更対象のalias値はありませんでした。")));
		// SynclilToonParametersFromUnityAliases already normalizes, synchronizes
		// UE Standard parameters, advances the revision, and notifies dependants.
		RequestDetailsRefresh();
	}
}

void FlilToonMaterialInstanceEditorToolkit::HandleResetParent()
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	if (FMessageDialog::Open(
			EAppMsgType::YesNo,
			Localize(
				TEXT("Reapply current material parameters to this asset and its UE Standard copy, keeping each selected parent?"),
				TEXT("このアセットと対応するUE Standardインスタンスの親を維持して、現在のマテリアル設定を再適用しますか？"))) != EAppReturnType::Yes)
	{
		return;
	}

	const bool bSucceeded =
		lilToon::Editor::MaterialEditorOperations::ResetUEStandardParent(GetMaterialInstance());
	FMessageDialog::Open(
		EAppMsgType::Ok,
		bSucceeded
			? Localize(TEXT("The material parameters were reapplied."), TEXT("マテリアル設定を再適用しました。"))
			: Localize(TEXT("Could not reapply the material parameters. See the Output Log for details."), TEXT("マテリアル設定を再適用できませんでした。詳細はOutput Logを確認してください。")));
	if (bSucceeded)
	{
		RequestDetailsRefresh();
	}
}

bool FlilToonMaterialInstanceEditorToolkit::ShouldShowResetParent() const
{
	return GetMaterialInstance() != nullptr;
}

void FlilToonMaterialInstanceEditorToolkit::HandleExpandAll()
{
	for (const FlilToonMaterialEditorSection& Section : lilToon::Editor::MaterialEditorLayout::GetSections())
	{
		SectionExpansionStates.FindOrAdd(FName(Section.Id)) = true;
	}
	RequestDetailsRefresh();
}

void FlilToonMaterialInstanceEditorToolkit::HandleCollapseAll()
{
	for (const FlilToonMaterialEditorSection& Section : lilToon::Editor::MaterialEditorLayout::GetSections())
	{
		SectionExpansionStates.FindOrAdd(FName(Section.Id)) = false;
	}
	RequestDetailsRefresh();
}

void FlilToonMaterialInstanceEditorToolkit::HandleToggleRaw()
{
	bRawMode = !bRawMode;
	RequestDetailsRefresh();
}

void FlilToonMaterialInstanceEditorToolkit::HandleSearchTextChanged(const FText& InSearchText)
{
	SearchText = InSearchText;
	RequestDetailsRefresh();
}

void FlilToonMaterialInstanceEditorToolkit::HandlePropertyRowsRefreshed()
{
	RebuildEditorPanel();
}

void FlilToonMaterialInstanceEditorToolkit::RebuildEditorPanel()
{
	if (!EditorPanelHost.IsValid() || !EditorPanelBuilder.IsValid() ||
		!PropertyRowGenerator.IsValid() || !GetMaterialInstance())
	{
		return;
	}
	EditorPanelHost->SetContent(EditorPanelBuilder->BuildStandaloneEditor(
		GetMaterialInstance(),
		PropertyRowGenerator.ToSharedRef()));
}

void FlilToonMaterialInstanceEditorToolkit::RefreshAfterExternalChange()
{
	// The asset's PostEditUndo restores published parameters and notifies users
	// even when no toolkit is open. This callback only refreshes editor widgets.
	if (PropertyRowGenerator.IsValid())
	{
		PropertyRowGenerator->InvalidateCachedState();
	}
	RebuildEditorPanel();
}

UlilToonMaterialInstance* FlilToonMaterialInstanceEditorToolkit::GetMaterialInstance() const
{
	return MaterialInstance.Get();
}
