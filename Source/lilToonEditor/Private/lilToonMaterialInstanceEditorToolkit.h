#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Toolkits/AssetEditorToolkit.h"

class FlilToonMaterialInstanceDetails;
class IPropertyRowGenerator;
class IToolkitHost;
class FSpawnTabArgs;
class SDockTab;
class SBox;
class SSearchBox;
class SWidget;
class UlilToonMaterialInstance;
struct FPropertyChangedEvent;

class FlilToonMaterialInstanceEditorToolkit final
	: public FAssetEditorToolkit
	, public FEditorUndoClient
{
public:
	static const FName ToolkitFName;
	static const FName SettingsTabId;

	static void OpenEditor(
		UlilToonMaterialInstance* MaterialInstance,
		const TSharedPtr<IToolkitHost>& EditWithinLevelEditor);

	virtual ~FlilToonMaterialInstanceEditorToolkit() override;

	void Initialize(
		UlilToonMaterialInstance* MaterialInstance,
		const TSharedPtr<IToolkitHost>& InitToolkitHost);

	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

	bool IsRawMode() const;
	const FText& GetSearchText() const;
	bool IsChildExpanded(FName ChildId, bool bDefaultExpanded = false) const;
	void ToggleChildExpansion(FName ChildId);
	bool IsSectionExpanded(FName SectionId, bool bDefaultExpanded) const;
	void OnSectionExpansionChanged(FName SectionId, bool bExpanded);
	void RequestDetailsRefresh();

private:
	TSharedRef<SDockTab> SpawnSettingsTab(const FSpawnTabArgs& Args);
	void ExtendToolbar();
	void FillToolbar(FToolBarBuilder& ToolbarBuilder);
	void HandleFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent);
	void HandleSyncUnityAliases();
	void HandleResetParent();
	void HandleExpandAll();
	void HandleCollapseAll();
	void HandleToggleRaw();
	bool ShouldShowResetParent() const;
	void HandleSearchTextChanged(const FText& InSearchText);
	void HandlePropertyRowsRefreshed();
	void RebuildEditorPanel();
	void RefreshAfterExternalChange();
	UlilToonMaterialInstance* GetMaterialInstance() const;

	TWeakObjectPtr<UlilToonMaterialInstance> MaterialInstance;
	TSharedPtr<IPropertyRowGenerator> PropertyRowGenerator;
	TSharedPtr<FlilToonMaterialInstanceDetails> EditorPanelBuilder;
	TSharedPtr<SBox> EditorPanelHost;
	TMap<FName, bool> SectionExpansionStates;
	TMap<FName, bool> ChildExpansionStates;
	FText SearchText;
	bool bRawMode = false;
};
