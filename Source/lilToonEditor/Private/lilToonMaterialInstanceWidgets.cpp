#include "lilToonMaterialInstanceDetails.h"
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

#include "lilToonMaterialWidgets.h"

using namespace lilToon::Editor::MaterialWidgets;

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateIDMaskTableWidget() const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel)
		.FillColumn(0, 0.25f)
		.FillColumn(1, 0.25f)
		.FillColumn(2, 0.25f)
		.FillColumn(3, 0.25f);
	Grid->AddSlot(1, 0)
	[
		SNew(STextBlock)
		.Text(Localize(TEXT("Enabled"), TEXT("有効")))
		.Font(IDetailLayoutBuilder::GetDetailFontBold())
	];
	Grid->AddSlot(2, 0)
	[
		SNew(STextBlock)
		.Text(Localize(TEXT("Index"), TEXT("インデックス")))
		.Font(IDetailLayoutBuilder::GetDetailFontBold())
	];
	Grid->AddSlot(3, 0)
	[
		SNew(STextBlock)
		.Text(Localize(TEXT("Priority"), TEXT("優先")))
		.Font(IDetailLayoutBuilder::GetDetailFontBold())
	];
	for (int32 Id = 1; Id <= 8; ++Id)
	{
		Grid->AddSlot(0, Id).Padding(0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(FString::Printf(TEXT("ID %d"), Id)))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
		Grid->AddSlot(1, Id).Padding(2.0f)
		[
			MakeCompactPropertyValueWidget(
				FindHandle(FString::Printf(TEXT("Dissolve.bIDMask%d"), Id)))
		];
		Grid->AddSlot(2, Id).Padding(2.0f)
		[
			MakeCompactPropertyValueWidget(
				FindHandle(FString::Printf(TEXT("Dissolve.IDMaskIndex%d"), Id)))
		];
		Grid->AddSlot(3, Id).Padding(2.0f)
		[
			MakeCompactPropertyValueWidget(
				FindHandle(FString::Printf(TEXT("Dissolve.bIDMaskPrior%d"), Id)))
		];
	}
	return Grid;
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateUDIMGridWidget() const
{
	static const FName ComponentNames[] = { TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A") };
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel);
	for (int32 Row = 0; Row < 4; ++Row)
	{
		const TSharedPtr<IPropertyHandle> RowHandle =
			FindHandle(FString::Printf(TEXT("Main.UDIMDiscardRow%d"), Row));
		for (int32 Column = 0; Column < 4; ++Column)
		{
			const TSharedPtr<IPropertyHandle> Component = RowHandle.IsValid()
				? RowHandle->GetChildHandle(ComponentNames[Column], false)
				: nullptr;
			const int32 TileNumber =
				lilToon::Editor::MaterialEditorValues::GetUDIMTileNumber(Row, Column);
			Grid->AddSlot(Column, 3 - Row).Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([Component]()
				{
					float Value = 0.0f;
					return Component.IsValid() &&
						Component->GetValue(Value) == FPropertyAccess::Success && Value > 0.5f
						? ECheckBoxState::Checked
						: ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([Component](const ECheckBoxState State)
				{
					if (Component.IsValid())
					{
						Component->SetValue(
							State == ECheckBoxState::Checked ? 1.0f : 0.0f);
					}
				})
				.ToolTipText(FText::FromString(FString::Printf(TEXT("UDIM %d"), TileNumber)))
				[
					SNew(STextBlock)
					.Text(FText::AsNumber(TileNumber))
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
			];
		}
	}
	return Grid;
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateEnumWidget(
	const TSharedPtr<IPropertyHandle>& Handle) const
{
	const UEnum* Enum = nullptr;
	if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Handle->GetProperty()))
	{
		Enum = EnumProperty->GetEnum();
	}
	else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Handle->GetProperty()))
	{
		Enum = ByteProperty->Enum;
	}
	if (!Enum)
	{
		return Handle->CreatePropertyValueWidget(true);
	}

	return SNew(SComboButton)
		.ContentPadding(FMargin(6.0f, 2.0f))
		.OnGetMenuContent_Lambda([Handle, Enum]()
		{
			FMenuBuilder MenuBuilder(true, nullptr);
			for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
			{
				if (Enum->HasMetaData(TEXT("Hidden"), Index))
				{
					continue;
				}
				const int64 Value = Enum->GetValueByIndex(Index);
				MenuBuilder.AddMenuEntry(
					lilToon::Editor::MaterialEditorLayout::LocalizeEnumValue(*Enum, Value),
					FText::GetEmpty(),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([Handle, Value]()
					{
						Handle->SetValue(static_cast<uint8>(Value));
					})));
			}
			return MenuBuilder.MakeWidget();
		})
		.ButtonContent()
		[
			SNew(STextBlock)
			.Text_Lambda([Handle, Enum]()
			{
				uint8 Value = 0;
				return Handle->GetValue(Value) == FPropertyAccess::Success
					? lilToon::Editor::MaterialEditorLayout::LocalizeEnumValue(*Enum, Value)
					: FText::FromString(TEXT("Multiple Values"));
			})
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateVectorWidget(
	const TSharedPtr<IPropertyHandle>& Handle,
	const TArray<FText>& ComponentLabels,
	const ElilToonMaterialEditorWidget Widget) const
{
	static const FName ComponentNames[] = { TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A") };
	auto CreateComponentInput = [Handle, Widget](const int32 ComponentIndex) -> TSharedRef<SWidget>
	{
		const TSharedPtr<IPropertyHandle> Component =
			Handle->GetChildHandle(ComponentNames[ComponentIndex], false);
		if (Widget == ElilToonMaterialEditorWidget::DistanceFade && ComponentIndex == 3)
		{
			return SNew(SCheckBox)
				.IsChecked_Lambda([Component]()
				{
					float Value = 0.0f;
					return Component.IsValid() &&
						Component->GetValue(Value) == FPropertyAccess::Success && Value != 0.0f
						? ECheckBoxState::Checked
						: ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([Component](const ECheckBoxState State)
				{
					if (Component.IsValid())
					{
						Component->SetValue(State == ECheckBoxState::Checked ? 1.0f : 0.0f);
					}
				});
		}
		return SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.MinDesiredValueWidth(70.0f)
			.Value_Lambda([Component, ComponentIndex, Widget]() -> TOptional<float>
			{
				float Value = 0.0f;
				if (!Component.IsValid() || Component->GetValue(Value) != FPropertyAccess::Success)
				{
					return TOptional<float>();
				}
				return lilToon::Editor::MaterialEditorValues::ToDisplayComponent(
					Widget,
					ComponentIndex,
					Value);
			})
			.OnValueChanged_Lambda([Component, ComponentIndex, Widget](float Value)
			{
				if (Component.IsValid())
				{
					Component->SetValue(
						lilToon::Editor::MaterialEditorValues::FromDisplayComponent(
							Widget,
							ComponentIndex,
							Value),
						EPropertyValueSetFlags::InteractiveChange);
				}
			})
			.OnValueCommitted_Lambda([Component, ComponentIndex, Widget](float Value, ETextCommit::Type)
			{
				if (Component.IsValid())
				{
					Component->SetValue(
						lilToon::Editor::MaterialEditorValues::FromDisplayComponent(
							Widget,
							ComponentIndex,
							Value));
				}
			});
	};

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	if (Widget == ElilToonMaterialEditorWidget::ST)
	{
		using namespace lilToon::Editor::MaterialEditorLayout;
		const FText RowLabels[] = {
			Localize(TEXT("Tiling"), TEXT("タイリング")),
			Localize(TEXT("Offset"), TEXT("オフセット")) };
		for (int32 PairIndex = 0; PairIndex < 2; ++PairIndex)
		{
			const int32 FirstComponent = PairIndex * 2;
			Rows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, PairIndex == 0 ? 0.0f : 2.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(0.24f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(RowLabels[PairIndex])
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.38f)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					CreateComponentInput(FirstComponent)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.38f)
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				[
					CreateComponentInput(FirstComponent + 1)
				]
			];
		}
	}
	else if (Widget == ElilToonMaterialEditorWidget::PackedVector)
	{
		TSharedRef<SHorizontalBox> PackedRow = SNew(SHorizontalBox);
		for (int32 ComponentIndex = 0; ComponentIndex < 4; ++ComponentIndex)
		{
			PackedRow->AddSlot()
			.FillWidth(1.0f)
			.Padding(ComponentIndex == 0 ? 0.0f : 2.0f, 0.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(ComponentLabels.IsValidIndex(ComponentIndex)
						? ComponentLabels[ComponentIndex]
						: FText::AsNumber(ComponentIndex))
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					CreateComponentInput(ComponentIndex)
				]
			];
		}
		Rows->AddSlot().AutoHeight()[PackedRow];
	}
	else
	{
		for (int32 ComponentIndex = 0; ComponentIndex < 4; ++ComponentIndex)
		{
			Rows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, ComponentIndex == 0 ? 0.0f : 2.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(0.42f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(ComponentLabels.IsValidIndex(ComponentIndex)
						? ComponentLabels[ComponentIndex]
						: FText::AsNumber(ComponentIndex))
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.58f)
				[
					CreateComponentInput(ComponentIndex)
				]
			];
		}
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			Rows
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Bottom)
		.Padding(4.0f, 0.0f)
		[
			Handle->CreateDefaultPropertyButtonWidgets()
		];
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreatePropertyGridWidget(
	const TArray<FString>& Paths,
	const TArray<FText>& Labels,
	const int32 ColumnCount) const
{
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel);
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		const int32 Column = Index % ColumnCount;
		const int32 Row = Index / ColumnCount;
		const TSharedPtr<IPropertyHandle> Handle = FindHandle(Paths[Index]);
		TSharedRef<SWidget> ValueWidget = MakeCompactPropertyValueWidget(Handle);
		if (Handle.IsValid() && Handle->GetProperty() &&
			(Handle->GetProperty()->IsA<FEnumProperty>() ||
			 (Handle->GetProperty()->IsA<FByteProperty>() && CastField<FByteProperty>(Handle->GetProperty())->Enum)))
		{
			ValueWidget = CreateEnumWidget(Handle);
		}
		Grid->AddSlot(Column, Row).Padding(3.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(Labels.IsValidIndex(Index) ? Labels[Index] : FText::FromString(Paths[Index]))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				ValueWidget
			]
		];
	}
	return Grid;
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreatePropertyPanelValue(
	const FlilToonMaterialEditorProperty& Property,
	const TSharedPtr<IPropertyHandle>& Handle) const
{
	static const TSet<FString> OneMinusPaths = {
		TEXT("Lighting.BacklightBorder"),
		TEXT("Rim.RimBorder"),
		TEXT("Rim.RimIndirBorder")
	};
	if (OneMinusPaths.Contains(Property.Path))
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SNumericEntryBox<float>)
				.AllowSpin(true)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.MinSliderValue(0.0f)
				.MaxSliderValue(1.0f)
				.Value_Lambda([Handle]() -> TOptional<float>
				{
					float StoredValue = 0.0f;
					return Handle.IsValid() &&
						Handle->GetValue(StoredValue) == FPropertyAccess::Success
						? TOptional<float>(
							lilToon::Editor::MaterialEditorValues::ToInverseBorderDisplay(StoredValue))
						: TOptional<float>();
				})
				.OnValueChanged_Lambda([Handle](const float DisplayValue)
				{
					if (Handle.IsValid())
					{
						Handle->SetValue(
							lilToon::Editor::MaterialEditorValues::FromInverseBorderDisplay(DisplayValue),
							EPropertyValueSetFlags::InteractiveChange);
					}
				})
				.OnValueCommitted_Lambda([Handle](const float DisplayValue, ETextCommit::Type)
				{
					if (Handle.IsValid())
					{
						Handle->SetValue(
							lilToon::Editor::MaterialEditorValues::FromInverseBorderDisplay(DisplayValue));
					}
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f)
			[
				Handle->CreateDefaultPropertyButtonWidgets()
			];
	}

	switch (Property.Widget)
	{
	case ElilToonMaterialEditorWidget::ST:
	case ElilToonMaterialEditorWidget::ScrollRotate:
	case ElilToonMaterialEditorWidget::HSVG:
	case ElilToonMaterialEditorWidget::DistanceFade:
	case ElilToonMaterialEditorWidget::PackedVector:
	{
		TArray<FText> Labels;
		using namespace lilToon::Editor::MaterialEditorLayout;
		if (Property.Widget == ElilToonMaterialEditorWidget::ST)
		{
			Labels = { Localize(TEXT("Tiling X"), TEXT("タイリング X")), Localize(TEXT("Tiling Y"), TEXT("タイリング Y")), Localize(TEXT("Offset X"), TEXT("オフセット X")), Localize(TEXT("Offset Y"), TEXT("オフセット Y")) };
		}
		else if (Property.Widget == ElilToonMaterialEditorWidget::ScrollRotate)
		{
			Labels = { Localize(TEXT("Scroll X"), TEXT("スクロール X")), Localize(TEXT("Scroll Y"), TEXT("スクロール Y")), Localize(TEXT("Angle (deg)"), TEXT("角度（度）")), Localize(TEXT("Speed (turn/s)"), TEXT("速度（回転/秒）")) };
		}
		else if (Property.Widget == ElilToonMaterialEditorWidget::HSVG)
		{
			Labels = { Localize(TEXT("Hue"), TEXT("色相")), Localize(TEXT("Saturation"), TEXT("彩度")), Localize(TEXT("Value"), TEXT("明度")), Localize(TEXT("Gamma"), TEXT("ガンマ")) };
		}
		else if (Property.Widget == ElilToonMaterialEditorWidget::DistanceFade)
		{
			Labels = { Localize(TEXT("Start Distance"), TEXT("開始距離")), Localize(TEXT("End Distance"), TEXT("終了距離")), Localize(TEXT("Strength"), TEXT("強度")), Localize(TEXT("Apply to Backfaces"), TEXT("裏面にも適用")) };
		}
		else
		{
			Labels = { FText::FromString(TEXT("R / X")), FText::FromString(TEXT("G / Y")), FText::FromString(TEXT("B / Z")), FText::FromString(TEXT("A / W")) };
		}
		return CreateVectorWidget(Handle, Labels, Property.Widget);
	}
	case ElilToonMaterialEditorWidget::IDMaskTable:
		return CreateIDMaskTableWidget();
	case ElilToonMaterialEditorWidget::UDIMGrid:
		return CreateUDIMGridWidget();
	default:
		break;
	}

	if (Handle->GetProperty() &&
		(Handle->GetProperty()->IsA<FEnumProperty>() ||
		 (Handle->GetProperty()->IsA<FByteProperty>() &&
		  CastField<FByteProperty>(Handle->GetProperty())->Enum)))
	{
		return CreateEnumWidget(Handle);
	}
	return Handle->CreatePropertyValueWidget(true);
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateLabeledPanelRow(
	const FText& Label,
	const FText& Tooltip,
	const TSharedRef<SWidget>& ValueWidget,
	const float Indent,
	const bool bHeader) const
{
	if (bHeader)
	{
		return SNew(SBorder)
			.Padding(FMargin(8.0f, 4.0f))
			.BorderImage(FAppStyle::GetBrush(TEXT("DetailsView.CategoryTop")))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					ValueWidget
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(Label)
					.ToolTipText(Tooltip)
					.Font(IDetailLayoutBuilder::GetDetailFontBold())
				]
			];
	}

	return SNew(SBox)
		.Padding(FMargin(7.0f, 2.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(0.38f)
			.VAlign(VAlign_Center)
			.Padding(Indent, 0.0f, 8.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(Label)
				.ToolTipText(Tooltip)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			+ SHorizontalBox::Slot()
			.FillWidth(0.62f)
			.VAlign(VAlign_Center)
			[
				ValueWidget
			]
		];
}
