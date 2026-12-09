#include "lilToonMaterialInstanceDetails.h"
#include "lilToonMaterialWidgets.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailTreeNode.h"
#include "IDetailPropertyRow.h"
#include "IPropertyRowGenerator.h"
#include "Materials/MaterialInterface.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/EnumProperty.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonMaterialEditorOperations.h"
#include "lilToonMaterialEditorValueConversions.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialInstanceEditorToolkit.h"

using namespace lilToon::Editor::MaterialWidgets;

TSharedRef<IDetailCustomization> FlilToonMaterialInstanceDetails::MakeInstance(
	TWeakPtr<FlilToonMaterialInstanceEditorToolkit> InToolkit)
{
	return MakeShared<FlilToonMaterialInstanceDetails>(MoveTemp(InToolkit));
}

FlilToonMaterialInstanceDetails::FlilToonMaterialInstanceDetails(
	TWeakPtr<FlilToonMaterialInstanceEditorToolkit> InToolkit)
	: Toolkit(MoveTemp(InToolkit))
{
}

void FlilToonMaterialInstanceDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	HideDefaultProperties(DetailBuilder);

	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	MaterialInstance = Objects.Num() == 1 ? Cast<UlilToonMaterialInstance>(Objects[0].Get()) : nullptr;
	BuildPropertyHandles(DetailBuilder);
	AddParentStatus(DetailBuilder);

	const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> PinnedToolkit = Toolkit.Pin();
	const bool bRawMode = PinnedToolkit.IsValid() && PinnedToolkit->IsRawMode();
	if (bRawMode)
	{
		AddRawWarning(DetailBuilder);
	}

	uint8 ShaderProfile = 0;
	if (const TSharedPtr<IPropertyHandle> ProfileHandle = FindHandle(TEXT("Import.ShaderProfile")))
	{
		ProfileHandle->GetValue(ShaderProfile);
	}
	const bool bFullProfile = ShaderProfile == 0;
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties =
		lilToon::Editor::MaterialEditorLayout::GetProperties();

	for (int32 SectionIndex = 0;
		SectionIndex < lilToon::Editor::MaterialEditorLayout::GetSections().Num();
		++SectionIndex)
	{
		const FlilToonMaterialEditorSection& Section =
			lilToon::Editor::MaterialEditorLayout::GetSections()[SectionIndex];
		TArray<int32> VisiblePropertyIndices;
		for (int32 PropertyIndex = 0; PropertyIndex < Properties.Num(); ++PropertyIndex)
		{
			if (FCString::Stricmp(Properties[PropertyIndex].SectionId, Section.Id) == 0 &&
				IsPropertyVisible(PropertyIndex, bRawMode, bFullProfile))
			{
				VisiblePropertyIndices.Add(PropertyIndex);
			}
		}
		const FString SearchText = PinnedToolkit.IsValid()
			? PinnedToolkit->GetSearchText().ToString().TrimStartAndEnd()
			: FString();
		if (!SearchText.IsEmpty())
		{
			const FString SectionSearchText = FString::Printf(
				TEXT("%s %s %s %s"),
				Section.LabelEn,
				Section.LabelJa,
				Section.TooltipEn,
				Section.TooltipJa);
			if (!SectionSearchText.Contains(SearchText, ESearchCase::IgnoreCase))
			{
				VisiblePropertyIndices.RemoveAll(
					[this, &Properties, &SearchText](const int32 PropertyIndex)
					{
						return !DoesPropertyMatchSearch(Properties[PropertyIndex], SearchText);
					});
			}
		}
		if (VisiblePropertyIndices.IsEmpty())
		{
			continue;
		}

		IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(
			FName(*FString::Printf(TEXT("lilToon_%s"), Section.Id)),
			lilToon::Editor::MaterialEditorLayout::GetSectionLabel(Section),
			ECategoryPriority::Important);
		Category.SetSortOrder(SectionIndex + 10);
		Category.SetToolTip(lilToon::Editor::MaterialEditorLayout::GetSectionTooltip(Section));
		const bool bExpanded = PinnedToolkit.IsValid()
			? PinnedToolkit->IsSectionExpanded(FName(Section.Id), Section.bInitiallyExpanded)
			: Section.bInitiallyExpanded;
		Category.InitiallyCollapsed(!bExpanded).RestoreExpansionState(false);
		if (PinnedToolkit.IsValid())
		{
			Category.OnExpansionChanged(FOnBooleanValueChanged::CreateLambda(
				[WeakToolkit = Toolkit, SectionId = FName(Section.Id)](const bool bNowExpanded)
				{
					if (const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> Editor = WeakToolkit.Pin())
					{
						Editor->OnSectionExpansionChanged(SectionId, bNowExpanded);
					}
				}));
		}

		TArray<FString> SectionFilterPaths;
		SectionFilterPaths.Reserve(VisiblePropertyIndices.Num());
		for (const int32 PropertyIndex : VisiblePropertyIndices)
		{
			SectionFilterPaths.Add(Properties[PropertyIndex].Path);
		}
		Category.AddCustomRow(JoinFilterText(SectionFilterPaths))
		.WholeRowContent()
		[
			CreateSectionPanel(Section, VisiblePropertyIndices, bRawMode)
		];
	}
}

void FlilToonMaterialInstanceDetails::HideDefaultProperties(IDetailLayoutBuilder& DetailBuilder) const
{
	for (TFieldIterator<FProperty> PropertyIt(
		UlilToonMaterialInstance::StaticClass(),
		EFieldIteratorFlags::IncludeSuper);
		PropertyIt;
		++PropertyIt)
	{
		DetailBuilder.HideProperty(PropertyIt->GetFName(), PropertyIt->GetOwnerStruct());
	}
}

void FlilToonMaterialInstanceDetails::BuildPropertyHandles(IDetailLayoutBuilder& DetailBuilder)
{
	PropertyHandles.Reset();
	const TSharedRef<IPropertyHandle> Definition = DetailBuilder.GetProperty(
		TEXT("MaterialDefinition"),
		UlilToonMaterialInstance::StaticClass());
	if (!Definition->IsValidHandle())
	{
		return;
	}

	TMap<FName, TSharedPtr<IPropertyHandle>> GroupHandles;
	for (const FlilToonMaterialEditorProperty& Property :
		lilToon::Editor::MaterialEditorLayout::GetProperties())
	{
		const FName GroupName(Property.Group);
		TSharedPtr<IPropertyHandle>& GroupHandle = GroupHandles.FindOrAdd(GroupName);
		if (!GroupHandle.IsValid())
		{
			GroupHandle = Definition->GetChildHandle(GroupName, false);
		}
		if (!GroupHandle.IsValid() || !GroupHandle->IsValidHandle())
		{
			continue;
		}

		TSharedPtr<IPropertyHandle> PropertyHandle =
			GroupHandle->GetChildHandle(FName(Property.Name), false);
		if (PropertyHandle.IsValid() && PropertyHandle->IsValidHandle())
		{
			PropertyHandles.Add(Property.Path, PropertyHandle);
		}
	}

	ensureMsgf(
		PropertyHandles.Num() == FlilToonMaterialDefinition::PropertyCount,
		TEXT("lilToon material editor resolved %d of %d property handles."),
		PropertyHandles.Num(), FlilToonMaterialDefinition::PropertyCount);
}

void FlilToonMaterialInstanceDetails::BuildPropertyHandles(
	const TSharedRef<IPropertyRowGenerator>& PropertyRowGenerator)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	PropertyHandles.Reset();

	TFunction<void(const TArray<TSharedRef<IDetailTreeNode>>&)> CollectHandles;
	CollectHandles = [this, &CollectHandles](const TArray<TSharedRef<IDetailTreeNode>>& Nodes)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			if (const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
				Handle.IsValid() && Handle->IsValidHandle())
			{
				const FString GeneratedPath = Handle->GeneratePathToProperty();
				static const FString DefinitionPrefix = TEXT("MaterialDefinition.");
				const int32 PrefixIndex = GeneratedPath.Find(DefinitionPrefix, ESearchCase::CaseSensitive);
				if (PrefixIndex != INDEX_NONE)
				{
					const FString CanonicalPath = GeneratedPath.Mid(
						PrefixIndex + DefinitionPrefix.Len());
					if (FindProperty(*CanonicalPath))
					{
						PropertyHandles.FindOrAdd(CanonicalPath) = Handle;
					}
				}
			}

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, true);
			CollectHandles(Children);
		}
	};
	CollectHandles(PropertyRowGenerator->GetRootTreeNodes());

	ensureMsgf(
		PropertyHandles.Num() == FlilToonMaterialDefinition::PropertyCount,
		TEXT("lilToon standalone editor resolved %d of %d property handles."),
		PropertyHandles.Num(), FlilToonMaterialDefinition::PropertyCount);
}

void FlilToonMaterialInstanceDetails::AddParentStatus(IDetailLayoutBuilder& DetailBuilder) const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	IDetailCategoryBuilder& StatusCategory = DetailBuilder.EditCategory(
		TEXT("lilToon_Status"),
		Localize(TEXT("Material Status"), TEXT("マテリアル状態")),
		ECategoryPriority::Transform);
	StatusCategory.SetSortOrder(0);
	StatusCategory.InitiallyCollapsed(false).RestoreExpansionState(false);
	StatusCategory.AddCustomRow(FText::GetEmpty())
	.WholeRowContent()
	[
		CreateParentStatusPanel()
	];
}

void FlilToonMaterialInstanceDetails::AddRawWarning(IDetailLayoutBuilder& DetailBuilder) const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	IDetailCategoryBuilder& RawCategory = DetailBuilder.EditCategory(
		TEXT("lilToon_RawWarning"),
		Localize(TEXT("Raw Mode"), TEXT("Raw表示")),
		ECategoryPriority::Important);
	RawCategory.SetSortOrder(1);
	RawCategory.InitiallyCollapsed(false).RestoreExpansionState(false);
	RawCategory.AddCustomRow(FText::GetEmpty())
	.WholeRowContent()
	[
		CreateRawWarningPanel()
	];
}

bool FlilToonMaterialInstanceDetails::IsPropertyVisible(
	const int32 PropertyIndex,
	const bool bRawMode,
	const bool bFullProfile) const
{
	return lilToon::Editor::MaterialEditorLayout::IsPropertyVisible(
		PropertyIndex,
		bRawMode,
		bFullProfile,
		PropertyHandles);
}

bool FlilToonMaterialInstanceDetails::DoesPropertyMatchSearch(
	const FlilToonMaterialEditorProperty& Property,
	const FString& SearchText) const
{
	return lilToon::Editor::MaterialEditorLayout::GetPropertyFilterText(Property)
		.ToString()
		.Contains(SearchText, ESearchCase::IgnoreCase);
}

void FlilToonMaterialInstanceDetails::AddProperty(
	IDetailCategoryBuilder& Category,
	const FlilToonMaterialEditorProperty& Property,
	const int32 PropertyIndex,
	const bool bRawMode)
{
	const TSharedPtr<IPropertyHandle> Handle = FindHandle(Property.Path);
	if (!Handle.IsValid())
	{
		return;
	}

	if (!bRawMode)
	{
		switch (Property.Widget)
		{
		case ElilToonMaterialEditorWidget::ST:
		case ElilToonMaterialEditorWidget::ScrollRotate:
		case ElilToonMaterialEditorWidget::HSVG:
		case ElilToonMaterialEditorWidget::DistanceFade:
		case ElilToonMaterialEditorWidget::PackedVector:
			AddVectorProperty(Category, Property, Handle);
			return;
		case ElilToonMaterialEditorWidget::IDMaskTable:
			AddIDMaskTable(Category, Property);
			return;
		case ElilToonMaterialEditorWidget::UDIMGrid:
			AddUDIMGrid(Category, Property);
			return;
		case ElilToonMaterialEditorWidget::CompositeMember:
			return;
		default:
			break;
		}
	}

	AddDefaultProperty(Category, Property, Handle);
}

void FlilToonMaterialInstanceDetails::AddDefaultProperty(
	IDetailCategoryBuilder& Category,
	const FlilToonMaterialEditorProperty& Property,
	const TSharedPtr<IPropertyHandle>& Handle)
{
	IDetailPropertyRow& PropertyRow = Category.AddProperty(Handle);
	const FText Label = lilToon::Editor::MaterialEditorLayout::GetPropertyLabel(Property);
	const FText Tooltip = lilToon::Editor::MaterialEditorLayout::GetPropertyTooltip(Property);
	PropertyRow.DisplayName(Label).ToolTip(Tooltip);

	TSharedPtr<SWidget> NameWidget;
	TSharedPtr<SWidget> ValueWidget;
	PropertyRow.GetDefaultWidgets(NameWidget, ValueWidget, true);
	if (Handle->GetProperty() &&
		(Handle->GetProperty()->IsA<FEnumProperty>() ||
		 (Handle->GetProperty()->IsA<FByteProperty>() &&
		  CastField<FByteProperty>(Handle->GetProperty())->Enum)))
	{
		ValueWidget = CreateEnumWidget(Handle);
	}

	PropertyRow.CustomWidget()
	.FilterString(lilToon::Editor::MaterialEditorLayout::GetPropertyFilterText(Property))
	.NameContent()
	[
		NameWidget.IsValid()
			? NameWidget.ToSharedRef()
			: Handle->CreatePropertyNameWidget(Label, Tooltip)
	]
	.ValueContent()
	.MinDesiredWidth(360.0f)
	.MaxDesiredWidth(1200.0f)
	[
		ValueWidget.IsValid() ? ValueWidget.ToSharedRef() : Handle->CreatePropertyValueWidget(true)
	];
}

void FlilToonMaterialInstanceDetails::AddVectorProperty(
	IDetailCategoryBuilder& Category,
	const FlilToonMaterialEditorProperty& Property,
	const TSharedPtr<IPropertyHandle>& Handle)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	TArray<FText> Labels;
	switch (Property.Widget)
	{
	case ElilToonMaterialEditorWidget::ST:
		Labels = {
			Localize(TEXT("Tiling X"), TEXT("タイリング X")),
			Localize(TEXT("Tiling Y"), TEXT("タイリング Y")),
			Localize(TEXT("Offset X"), TEXT("オフセット X")),
			Localize(TEXT("Offset Y"), TEXT("オフセット Y")) };
		break;
	case ElilToonMaterialEditorWidget::ScrollRotate:
		Labels = {
			Localize(TEXT("Scroll X"), TEXT("スクロール X")),
			Localize(TEXT("Scroll Y"), TEXT("スクロール Y")),
			Localize(TEXT("Angle (deg)"), TEXT("角度（度）")),
			Localize(TEXT("Speed (turn/s)"), TEXT("速度（回転/秒）")) };
		break;
	case ElilToonMaterialEditorWidget::HSVG:
		Labels = {
			Localize(TEXT("Hue"), TEXT("色相")),
			Localize(TEXT("Saturation"), TEXT("彩度")),
			Localize(TEXT("Value"), TEXT("明度")),
			Localize(TEXT("Gamma"), TEXT("ガンマ")) };
		break;
	case ElilToonMaterialEditorWidget::DistanceFade:
		Labels = {
			Localize(TEXT("Start Distance"), TEXT("開始距離")),
			Localize(TEXT("End Distance"), TEXT("終了距離")),
			Localize(TEXT("Strength"), TEXT("強度")),
			Localize(TEXT("Apply to Backfaces"), TEXT("裏面にも適用")) };
		break;
	default:
		Labels = { FText::FromString(TEXT("R / X")), FText::FromString(TEXT("G / Y")),
			FText::FromString(TEXT("B / Z")), FText::FromString(TEXT("A / W")) };
		break;
	}

	Category.AddCustomRow(GetPropertyFilterText(Property))
	.NameContent()
	[
		Handle->CreatePropertyNameWidget(GetPropertyLabel(Property), GetPropertyTooltip(Property))
	]
	.ValueContent()
	.MinDesiredWidth(520.0f)
	.MaxDesiredWidth(1200.0f)
	[
		CreateVectorWidget(Handle, Labels, Property.Widget)
	];
}

void FlilToonMaterialInstanceDetails::AddIDMaskTable(
	IDetailCategoryBuilder& Category,
	const FlilToonMaterialEditorProperty& Property)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	TArray<FString> FilterPaths;
	for (int32 Id = 1; Id <= 8; ++Id)
	{
		FilterPaths.Add(FString::Printf(TEXT("Dissolve.bIDMask%d"), Id));
		FilterPaths.Add(FString::Printf(TEXT("Dissolve.IDMaskIndex%d"), Id));
		FilterPaths.Add(FString::Printf(TEXT("Dissolve.bIDMaskPrior%d"), Id));
	}
	Category.AddCustomRow(JoinFilterText(FilterPaths))
	.NameContent()
	[
		SNew(STextBlock)
		.Text(Localize(TEXT("ID Mask Slots"), TEXT("IDマスクスロット")))
		.ToolTipText(GetPropertyTooltip(Property))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	.MinDesiredWidth(520.0f)
	.MaxDesiredWidth(1200.0f)
	[
		CreateIDMaskTableWidget()
	];
}

void FlilToonMaterialInstanceDetails::AddUDIMGrid(
	IDetailCategoryBuilder& Category,
	const FlilToonMaterialEditorProperty& Property)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	Category.AddCustomRow(GetPropertyFilterText(Property))
	.NameContent()
	[
		SNew(STextBlock)
		.Text(Localize(TEXT("Discard Tiles"), TEXT("破棄するタイル")))
		.ToolTipText(GetPropertyTooltip(Property))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	.MinDesiredWidth(520.0f)
	[
		CreateUDIMGridWidget()
	];
}

TSharedPtr<IPropertyHandle> FlilToonMaterialInstanceDetails::FindHandle(const FString& Path) const
{
	if (const TSharedPtr<IPropertyHandle>* Handle = PropertyHandles.Find(Path))
	{
		return *Handle;
	}
	return nullptr;
}
