#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "UObject/WeakObjectPtr.h"

class FlilToonMaterialInstanceEditorToolkit;
class IDetailCategoryBuilder;
class IDetailLayoutBuilder;
class IPropertyHandle;
class IPropertyRowGenerator;
class SWidget;
class SVerticalBox;
class UlilToonMaterialInstance;
enum class ElilToonMaterialEditorWidget : uint8;
struct FlilToonMaterialEditorProperty;
struct FlilToonMaterialEditorSection;

class FlilToonMaterialInstanceDetails final : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance(
		TWeakPtr<FlilToonMaterialInstanceEditorToolkit> InToolkit);

	explicit FlilToonMaterialInstanceDetails(
		TWeakPtr<FlilToonMaterialInstanceEditorToolkit> InToolkit);

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

	/** Builds the dedicated lilToon inspector without the Details category tree. */
	TSharedRef<SWidget> BuildStandaloneEditor(
		UlilToonMaterialInstance* InMaterialInstance,
		const TSharedRef<IPropertyRowGenerator>& PropertyRowGenerator);

private:
	void HideDefaultProperties(IDetailLayoutBuilder& DetailBuilder) const;
	void BuildPropertyHandles(IDetailLayoutBuilder& DetailBuilder);
	void BuildPropertyHandles(const TSharedRef<IPropertyRowGenerator>& PropertyRowGenerator);
	void AddParentStatus(IDetailLayoutBuilder& DetailBuilder) const;
	void AddRawWarning(IDetailLayoutBuilder& DetailBuilder) const;
	TSharedRef<SWidget> CreateParentStatusPanel() const;
	TSharedRef<SWidget> CreateRawWarningPanel() const;
	TSharedRef<SWidget> CreateInspectorGroupHeader(const FText& Label) const;
	TSharedRef<SWidget> CreateTopLevelPropertiesPanel(
		const TArray<int32>& PropertyIndices,
		bool bRawMode) const;
	TSharedRef<SWidget> CreateSectionFoldout(
		const FlilToonMaterialEditorSection& Section,
		const TArray<int32>& PropertyIndices,
		bool bRawMode,
		bool bForceExpanded);
	bool IsPropertyVisible(int32 PropertyIndex, bool bRawMode, bool bFullProfile) const;
	bool DoesPropertyMatchSearch(
		const FlilToonMaterialEditorProperty& Property,
		const FString& SearchText) const;
	TSharedRef<SWidget> CreateSectionPanel(
		const FlilToonMaterialEditorSection& Section,
		const TArray<int32>& PropertyIndices,
		bool bRawMode);
	void AppendPropertyPanelRow(
		SVerticalBox& Panel,
		const FlilToonMaterialEditorSection& Section,
		const FlilToonMaterialEditorProperty& Property,
		bool bRawMode,
		float Indent = 0.0f);
	bool TryAppendCompositePanelRows(
		SVerticalBox& Panel,
		const FlilToonMaterialEditorSection& Section,
		const FlilToonMaterialEditorProperty& Property,
		const TSet<FString>& VisiblePaths,
		TSet<FString>& ConsumedPaths,
		float Indent);
	bool TryAppendMainColorCorrection(
		SVerticalBox& Panel,
		const FlilToonMaterialEditorSection& Section,
		const FlilToonMaterialEditorProperty& Property,
		const TSet<FString>& VisiblePaths,
		TSet<FString>& ConsumedPaths,
		float Indent);
	TSharedRef<SWidget> CreateLabeledPanelRow(
		const FText& Label,
		const FText& Tooltip,
		const TSharedRef<SWidget>& ValueWidget,
		float Indent,
		bool bHeader = false) const;
	TSharedRef<SWidget> CreatePropertyPanelValue(
		const FlilToonMaterialEditorProperty& Property,
		const TSharedPtr<IPropertyHandle>& Handle) const;
	TSharedRef<SWidget> CreateIDMaskTableWidget() const;
	TSharedRef<SWidget> CreateUDIMGridWidget() const;
	FText GetPanelPropertyLabel(
		const FlilToonMaterialEditorSection& Section,
		const FlilToonMaterialEditorProperty& Property) const;
	FText GetFeatureHeaderLabel(
		const FlilToonMaterialEditorSection& Section,
		const FlilToonMaterialEditorProperty& Property) const;
	bool IsFeatureHeader(const FlilToonMaterialEditorProperty& Property) const;
	bool ShouldSeparateBefore(const FlilToonMaterialEditorProperty& Property) const;
	void AddProperty(
		IDetailCategoryBuilder& Category,
		const FlilToonMaterialEditorProperty& Property,
		int32 PropertyIndex,
		bool bRawMode);
	void AddDefaultProperty(
		IDetailCategoryBuilder& Category,
		const FlilToonMaterialEditorProperty& Property,
		const TSharedPtr<IPropertyHandle>& Handle);
	void AddVectorProperty(
		IDetailCategoryBuilder& Category,
		const FlilToonMaterialEditorProperty& Property,
		const TSharedPtr<IPropertyHandle>& Handle);
	void AddIDMaskTable(
		IDetailCategoryBuilder& Category,
		const FlilToonMaterialEditorProperty& Property);
	void AddUDIMGrid(
		IDetailCategoryBuilder& Category,
		const FlilToonMaterialEditorProperty& Property);
	TSharedRef<SWidget> CreateEnumWidget(const TSharedPtr<IPropertyHandle>& Handle) const;
	TSharedRef<SWidget> CreateVectorWidget(
		const TSharedPtr<IPropertyHandle>& Handle,
		const TArray<FText>& ComponentLabels,
		ElilToonMaterialEditorWidget Widget) const;
	TSharedRef<SWidget> CreatePropertyGridWidget(
		const TArray<FString>& Paths,
		const TArray<FText>& Labels,
		int32 ColumnCount) const;
	TSharedPtr<IPropertyHandle> FindHandle(const FString& Path) const;

	TWeakPtr<FlilToonMaterialInstanceEditorToolkit> Toolkit;
	TWeakObjectPtr<UlilToonMaterialInstance> MaterialInstance;
	TMap<FString, TSharedPtr<IPropertyHandle>> PropertyHandles;
};
