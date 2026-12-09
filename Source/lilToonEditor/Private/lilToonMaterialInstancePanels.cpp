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
#include "PropertyCustomizationHelpers.h"
#include "Misc/MessageDialog.h"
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

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::BuildStandaloneEditor(
	UlilToonMaterialInstance* InMaterialInstance,
	const TSharedRef<IPropertyRowGenerator>& PropertyRowGenerator)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	MaterialInstance = InMaterialInstance;
	BuildPropertyHandles(PropertyRowGenerator);

	const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> PinnedToolkit = Toolkit.Pin();
	const bool bRawMode = PinnedToolkit.IsValid() && PinnedToolkit->IsRawMode();
	const FString SearchText = PinnedToolkit.IsValid()
		? PinnedToolkit->GetSearchText().ToString().TrimStartAndEnd()
		: FString();
	const bool bSearching = !SearchText.IsEmpty();

	uint8 ShaderProfile = 0;
	if (const TSharedPtr<IPropertyHandle> ProfileHandle = FindHandle(TEXT("Import.ShaderProfile")))
	{
		ProfileHandle->GetValue(ShaderProfile);
	}
	const bool bFullProfile = ShaderProfile == 0;
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties = GetProperties();

	TSet<FString> TopLevelPropertyPaths;
	for (const TCHAR* PropertyPath : GetTopLevelPropertyPaths())
	{
		TopLevelPropertyPaths.Add(PropertyPath);
	}
	TMap<FString, int32> VisibleTopLevelByPath;
	TMap<FName, TArray<int32>> VisibleBySection;
	for (int32 PropertyIndex = 0; PropertyIndex < Properties.Num(); ++PropertyIndex)
	{
		const FlilToonMaterialEditorProperty& Property = Properties[PropertyIndex];
		if (!IsPropertyVisible(PropertyIndex, bRawMode, bFullProfile))
		{
			continue;
		}
		if (TopLevelPropertyPaths.Contains(Property.Path))
		{
			if (!bSearching || DoesPropertyMatchSearch(Property, SearchText))
			{
				VisibleTopLevelByPath.Add(Property.Path, PropertyIndex);
			}
			continue;
		}
		const FlilToonMaterialEditorSection* Section = FindSection(Property.SectionId);
		if (!Section)
		{
			continue;
		}
		if (bSearching)
		{
			const FString SectionSearchText = FString::Printf(
				TEXT("%s %s %s %s"),
				Section->LabelEn,
				Section->LabelJa,
				Section->TooltipEn,
				Section->TooltipJa);
			if (!SectionSearchText.Contains(SearchText, ESearchCase::IgnoreCase) &&
				!DoesPropertyMatchSearch(Property, SearchText))
			{
				continue;
			}
		}
		VisibleBySection.FindOrAdd(FName(Property.SectionId)).Add(PropertyIndex);
	}
	TArray<int32> VisibleTopLevel;
	for (const TCHAR* PropertyPath : GetTopLevelPropertyPaths())
	{
		if (const int32* PropertyIndex = VisibleTopLevelByPath.Find(PropertyPath))
		{
			VisibleTopLevel.Add(*PropertyIndex);
		}
	}

	// In the original inspector Anisotropy is the third block inside Normal Map,
	// not another top-level foldout.
	if (TArray<int32>* Anisotropy = VisibleBySection.Find(TEXT("Anisotropy")))
	{
		VisibleBySection.FindOrAdd(TEXT("Normal")).Append(*Anisotropy);
		VisibleBySection.Remove(TEXT("Anisotropy"));
	}

	TSharedRef<SVerticalBox> Root = SNew(SVerticalBox);
	Root->AddSlot()
	.AutoHeight()
	.Padding(6.0f, 6.0f, 6.0f, 4.0f)
	[
		CreateParentStatusPanel()
	];
	if (bRawMode)
	{
		Root->AddSlot()
		.AutoHeight()
		.Padding(6.0f, 0.0f, 6.0f, 5.0f)
		[
			CreateRawWarningPanel()
		];
	}
	if (!VisibleTopLevel.IsEmpty())
	{
		Root->AddSlot()
		.AutoHeight()
		.Padding(6.0f, 3.0f, 6.0f, 2.0f)
		[
			CreateTopLevelPropertiesPanel(VisibleTopLevel, bRawMode)
		];
	}

	auto AddSection = [this, &Root, &VisibleBySection, bRawMode, bSearching](const TCHAR* SectionId)
	{
		const TArray<int32>* PropertyIndices = VisibleBySection.Find(FName(SectionId));
		const FlilToonMaterialEditorSection* Section =
			lilToon::Editor::MaterialEditorLayout::FindSection(SectionId);
		if (!Section || !PropertyIndices || PropertyIndices->IsEmpty())
		{
			return;
		}
		Root->AddSlot()
		.AutoHeight()
		.Padding(6.0f, 1.0f)
		[
			CreateSectionFoldout(*Section, *PropertyIndices, bRawMode, bSearching)
		];
	};

	auto AddGroup = [this, &Root, &VisibleBySection, &AddSection](
		const FText& Label,
		std::initializer_list<const TCHAR*> SectionIds)
	{
		bool bHasVisibleSection = false;
		for (const TCHAR* SectionId : SectionIds)
		{
			const TArray<int32>* PropertyIndices = VisibleBySection.Find(FName(SectionId));
			bHasVisibleSection |= PropertyIndices && !PropertyIndices->IsEmpty();
		}
		if (!bHasVisibleSection)
		{
			return;
		}
		Root->AddSlot()
		.AutoHeight()
		.Padding(8.0f, 12.0f, 8.0f, 3.0f)
		[
			CreateInspectorGroupHeader(Label)
		];
		for (const TCHAR* SectionId : SectionIds)
		{
			AddSection(SectionId);
		}
	};

	AddGroup(Localize(TEXT("Basic Settings"), TEXT("基本設定")),
		{ TEXT("BaseSettings"), TEXT("Lighting"), TEXT("MainUV") });
	AddGroup(Localize(TEXT("Color Settings"), TEXT("色設定")),
		{ TEXT("MainColor"), TEXT("Shadow"), TEXT("RimShade"), TEXT("Emission") });
	AddGroup(Localize(TEXT("Normal Map / Gloss"), TEXT("ノーマルマップ・光沢設定")),
		{ TEXT("Normal"), TEXT("Backlight"), TEXT("Reflection"), TEXT("MatCap"),
		  TEXT("Rim"), TEXT("Glitter"), TEXT("Gem") });
	AddGroup(Localize(TEXT("Advanced Settings"), TEXT("詳細設定")),
		{ TEXT("Outline"), TEXT("Parallax"), TEXT("DistanceFade"), TEXT("AudioLink"),
		  TEXT("Dissolve"), TEXT("IDMask"), TEXT("UDIM"), TEXT("Refraction"), TEXT("Fur"),
		  TEXT("Stencil"), TEXT("Rendering"), TEXT("Tessellation") });
	AddGroup(Localize(TEXT("Unreal Engine"), TEXT("UE固有設定")),
		{ TEXT("UECompatibility") });

	return Root;
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateParentStatusPanel() const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	const TWeakObjectPtr<UlilToonMaterialInstance> WeakMaterial = MaterialInstance;
	const TWeakPtr<FlilToonMaterialInstanceEditorToolkit> WeakToolkit = Toolkit;
	return SNew(SBorder)
		.Padding(FMargin(10.0f, 7.0f))
		.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("lilToon Material")))
				.Font(FAppStyle::GetFontStyle(TEXT("HeadingExtraSmall")))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 1.0f, 0.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text(Localize(TEXT("Inspector layout: lilToon 2.3.4"), TEXT("Inspector構成: lilToon 2.3.4")))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(Localize(TEXT("Parent"), TEXT("親マテリアル")))
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SObjectPropertyEntryBox)
					.AllowedClass(UMaterialInterface::StaticClass())
					.ObjectPath_Lambda([WeakMaterial]()
					{
						const UlilToonMaterialInstance* Instance = WeakMaterial.Get();
						return Instance && Instance->Parent ? Instance->Parent->GetPathName() : FString();
					})
					.OnObjectChanged_Lambda([WeakMaterial, WeakToolkit](const FAssetData& Asset)
					{
						FText Error;
						if (!lilToon::Editor::MaterialEditorOperations::SetMaterialParent(
							WeakMaterial.Get(), Cast<UMaterialInterface>(Asset.GetAsset()), Error) && !Error.IsEmpty())
						{
							FMessageDialog::Open(EAppMsgType::Ok, Error);
						}
						if (const auto PinnedToolkit = WeakToolkit.Pin())
						{
							PinnedToolkit->RequestDetailsRefresh();
						}
					})
				]
			]
		];
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateRawWarningPanel() const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	return SNew(SBorder)
		.Padding(8.0f)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel")))
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(Localize(
				TEXT("Raw mode exposes all canonical fields. Inactive values remain stored but do not affect rendering."),
				TEXT("Raw表示では正規の項目をすべて編集できます。無効な値は保存されますが描画には影響しません。")))
		];
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateInspectorGroupHeader(
	const FText& Label) const
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f, 0.0f, 2.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(IDetailLayoutBuilder::GetDetailFontBold())
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
		];
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateTopLevelPropertiesPanel(
	const TArray<int32>& PropertyIndices,
	const bool bRawMode) const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties = GetProperties();
	TSharedRef<SVerticalBox> Panel = SNew(SVerticalBox);
	for (const int32 PropertyIndex : PropertyIndices)
	{
		if (!Properties.IsValidIndex(PropertyIndex))
		{
			continue;
		}
		const FlilToonMaterialEditorProperty& Property = Properties[PropertyIndex];
		const TSharedPtr<IPropertyHandle> Handle = FindHandle(Property.Path);
		if (!Handle.IsValid())
		{
			continue;
		}

		TSharedRef<SWidget> ValueWidget = bRawMode
			? Handle->CreatePropertyValueWidget(true)
			: CreatePropertyPanelValue(Property, Handle);
		if (bRawMode && Handle->GetProperty() &&
			(Handle->GetProperty()->IsA<FEnumProperty>() ||
			 (Handle->GetProperty()->IsA<FByteProperty>() &&
			  CastField<FByteProperty>(Handle->GetProperty())->Enum)))
		{
			ValueWidget = CreateEnumWidget(Handle);
		}

		Panel->AddSlot()
		.AutoHeight()
		[
			CreateLabeledPanelRow(
				GetPropertyLabel(Property),
				GetPropertyTooltip(Property),
				ValueWidget,
				0.0f)
		];
	}
	return Panel;
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateSectionFoldout(
	const FlilToonMaterialEditorSection& Section,
	const TArray<int32>& PropertyIndices,
	const bool bRawMode,
	const bool bForceExpanded)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> PinnedToolkit = Toolkit.Pin();
	const bool bExpanded = bForceExpanded || !PinnedToolkit.IsValid() ||
		PinnedToolkit->IsSectionExpanded(FName(Section.Id), Section.bInitiallyExpanded);

	TSharedRef<SVerticalBox> Foldout = SNew(SVerticalBox);
	Foldout->AddSlot()
	.AutoHeight()
	[
		SNew(SBorder)
		.Padding(0.0f)
		.BorderImage(FAppStyle::GetBrush(TEXT("DetailsView.CategoryTop")))
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
			.ContentPadding(FMargin(7.0f, 3.0f))
			.ToolTipText(GetSectionTooltip(Section))
			.OnClicked_Lambda([WeakToolkit = Toolkit, SectionId = FName(Section.Id), bExpanded]()
			{
				if (const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> Editor = WeakToolkit.Pin())
				{
					Editor->OnSectionExpansionChanged(SectionId, !bExpanded);
					Editor->RequestDetailsRefresh();
				}
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush(
						bExpanded ? TEXT("TreeArrow_Expanded") : TEXT("TreeArrow_Collapsed")))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(GetSectionLabel(Section))
					.Font(IDetailLayoutBuilder::GetDetailFontBold())
				]
			]
		]
	];
	if (bExpanded)
	{
		Foldout->AddSlot()
		.AutoHeight()
		.Padding(5.0f, 3.0f, 5.0f, 5.0f)
		[
			CreateSectionPanel(Section, PropertyIndices, bRawMode)
		];
	}
	return Foldout;
}

TSharedRef<SWidget> FlilToonMaterialInstanceDetails::CreateSectionPanel(
	const FlilToonMaterialEditorSection& Section,
	const TArray<int32>& PropertyIndices,
	const bool bRawMode)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties = GetProperties();
	TSet<FString> VisiblePaths;
	for (const int32 PropertyIndex : PropertyIndices)
	{
		VisiblePaths.Add(Properties[PropertyIndex].Path);
	}

	TSharedRef<SVerticalBox> Panel = SNew(SVerticalBox);
	TSet<FString> ConsumedPaths;
	TSharedPtr<SVerticalBox> CurrentRows;
	FText CurrentBlockLabel;
	FText CurrentBlockTooltip;
	TSharedPtr<SWidget> CurrentBlockControl;
	bool bCurrentControlBeforeLabel = false;
	bool bCurrentBlockHasHeader = true;
	bool bCurrentBlockHasRows = false;
	int32 BlockCount = 0;

	auto FinishBlock = [&]()
	{
		if (!CurrentRows.IsValid())
		{
			return;
		}

		TSharedRef<SHorizontalBox> Header = SNew(SHorizontalBox);
		if (bCurrentControlBeforeLabel && CurrentBlockControl.IsValid())
		{
			Header->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				CurrentBlockControl.ToSharedRef()
			];
		}
		Header->AddSlot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(CurrentBlockLabel)
			.ToolTipText(CurrentBlockTooltip)
			.Font(IDetailLayoutBuilder::GetDetailFontBold())
		];
		if (!bCurrentControlBeforeLabel && CurrentBlockControl.IsValid())
		{
			Header->AddSlot()
			.FillWidth(0.58f)
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				CurrentBlockControl.ToSharedRef()
			];
		}

		TSharedRef<SVerticalBox> Block = SNew(SVerticalBox);
		if (bCurrentBlockHasHeader)
		{
			Block->AddSlot()
			.AutoHeight()
			[
				SNew(SBorder)
				.Padding(FMargin(8.0f, 5.0f))
				.BorderImage(FAppStyle::GetBrush(TEXT("DetailsView.CategoryTop")))
				[
					Header
				]
			];
		}
		if (bCurrentBlockHasRows)
		{
			Block->AddSlot()
			.AutoHeight()
			[
				SNew(SBorder)
				.Padding(FMargin(3.0f, 4.0f, 3.0f, 5.0f))
				.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel")))
				[
					CurrentRows.ToSharedRef()
				]
			];
		}

		Panel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, BlockCount == 0 ? 0.0f : 4.0f, 0.0f, 0.0f)
		[
			SNew(SBorder)
			.Padding(1.0f)
			.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
			[
				Block
			]
		];
		++BlockCount;
		CurrentRows.Reset();
		CurrentBlockControl.Reset();
		bCurrentBlockHasRows = false;
	};

	auto BeginBlock = [&](const FText& Label, const FText& Tooltip,
		const TSharedPtr<SWidget>& Control = nullptr, const bool bControlBeforeLabel = false,
		const bool bShowHeader = true)
	{
		FinishBlock();
		CurrentRows = SNew(SVerticalBox);
		CurrentBlockLabel = Label;
		CurrentBlockTooltip = Tooltip;
		CurrentBlockControl = Control;
		bCurrentControlBeforeLabel = bControlBeforeLabel;
		bCurrentBlockHasHeader = bShowHeader;
	};

	for (const int32 PropertyIndex : PropertyIndices)
	{
		const FlilToonMaterialEditorProperty& Property = Properties[PropertyIndex];
		if (ConsumedPaths.Contains(Property.Path))
		{
			continue;
		}

		if (!bRawMode && IsFeatureHeader(Property))
		{
			const TSharedPtr<IPropertyHandle> Handle = FindHandle(Property.Path);
			TSharedPtr<SWidget> Toggle;
			if (Handle.IsValid())
			{
				Toggle = SNew(SCheckBox)
				.IsChecked_Lambda([Handle]()
				{
					bool bEnabled = false;
					return Handle->GetValue(bEnabled) == FPropertyAccess::Success && bEnabled
						? ECheckBoxState::Checked
						: ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([Handle](const ECheckBoxState State)
				{
					Handle->SetValue(State == ECheckBoxState::Checked);
				});
			}
			BeginBlock(
				GetFeatureHeaderLabel(Section, Property),
				GetPropertyTooltip(Property),
				Toggle,
				true);
			ConsumedPaths.Add(Property.Path);
			continue;
		}

		if (!bRawMode && FCString::Stricmp(Property.Path, TEXT("Main.MainTex")) == 0)
		{
			BeginBlock(
				Localize(TEXT("Main Color 1st"), TEXT("メインカラー1st")),
				GetSectionTooltip(Section));
		}
		else if (!bRawMode && FCString::Stricmp(Property.Path, TEXT("Main.AlphaMaskMode")) == 0)
		{
			const TSharedPtr<IPropertyHandle> Handle = FindHandle(Property.Path);
			TSharedPtr<SWidget> ModeWidget;
			if (Handle.IsValid())
			{
				ModeWidget = CreatePropertyPanelValue(Property, Handle);
			}
			BeginBlock(
				Localize(TEXT("Alpha Mask"), TEXT("アルファマスク")),
				GetPropertyTooltip(Property),
				ModeWidget,
				false);
			ConsumedPaths.Add(Property.Path);
			continue;
		}
		else if (!CurrentRows.IsValid())
		{
			BeginBlock(GetSectionLabel(Section), GetSectionTooltip(Section), nullptr, false, false);
		}

		check(CurrentRows.IsValid());
		const float RowIndent = 0.0f;
		if (!bRawMode && ShouldSeparateBefore(Property))
		{
			CurrentRows->AddSlot()
			.AutoHeight()
			.Padding(8.0f, 4.0f)
			[
				SNew(SSeparator)
			];
			bCurrentBlockHasRows = true;
		}

		if (!bRawMode && TryAppendMainColorCorrection(
				*CurrentRows,
				Section,
				Property,
				VisiblePaths,
				ConsumedPaths,
				RowIndent))
		{
			bCurrentBlockHasRows = true;
			continue;
		}

		if (!bRawMode && TryAppendCompositePanelRows(
				*CurrentRows,
				Section,
				Property,
				VisiblePaths,
				ConsumedPaths,
				RowIndent))
		{
			bCurrentBlockHasRows = true;
			continue;
		}

		AppendPropertyPanelRow(*CurrentRows, Section, Property, bRawMode, RowIndent);
		bCurrentBlockHasRows = true;
		if (!bRawMode && Property.Widget == ElilToonMaterialEditorWidget::IDMaskTable)
		{
			for (int32 Id = 1; Id <= 8; ++Id)
			{
				ConsumedPaths.Add(FString::Printf(TEXT("Dissolve.bIDMask%d"), Id));
				ConsumedPaths.Add(FString::Printf(TEXT("Dissolve.IDMaskIndex%d"), Id));
				ConsumedPaths.Add(FString::Printf(TEXT("Dissolve.bIDMaskPrior%d"), Id));
			}
		}
		else if (!bRawMode && Property.Widget == ElilToonMaterialEditorWidget::UDIMGrid)
		{
			for (int32 Row = 0; Row < 4; ++Row)
			{
				ConsumedPaths.Add(FString::Printf(TEXT("Main.UDIMDiscardRow%d"), Row));
			}
		}
	}
	FinishBlock();
	return Panel;
}

void FlilToonMaterialInstanceDetails::AppendPropertyPanelRow(
	SVerticalBox& Panel,
	const FlilToonMaterialEditorSection& Section,
	const FlilToonMaterialEditorProperty& Property,
	const bool bRawMode,
	const float Indent)
{
	const TSharedPtr<IPropertyHandle> Handle = FindHandle(Property.Path);
	if (!Handle.IsValid())
	{
		return;
	}

	const bool bHeader = !bRawMode && IsFeatureHeader(Property);
	TSharedRef<SWidget> ValueWidget = Handle->CreatePropertyValueWidget(true);
	if (bHeader)
	{
		ValueWidget = SNew(SCheckBox)
			.IsChecked_Lambda([Handle]()
			{
				bool bEnabled = false;
				return Handle->GetValue(bEnabled) == FPropertyAccess::Success && bEnabled
					? ECheckBoxState::Checked
					: ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Handle](const ECheckBoxState State)
			{
				Handle->SetValue(State == ECheckBoxState::Checked);
			});
	}
	else if (!bRawMode)
	{
		ValueWidget = CreatePropertyPanelValue(Property, Handle);
	}
	else if (Handle->GetProperty() &&
		(Handle->GetProperty()->IsA<FEnumProperty>() ||
		 (Handle->GetProperty()->IsA<FByteProperty>() &&
		  CastField<FByteProperty>(Handle->GetProperty())->Enum)))
	{
		ValueWidget = CreateEnumWidget(Handle);
	}

	Panel.AddSlot()
	.AutoHeight()
	[
		CreateLabeledPanelRow(
			bHeader ? GetFeatureHeaderLabel(Section, Property) : GetPanelPropertyLabel(Section, Property),
			lilToon::Editor::MaterialEditorLayout::GetPropertyTooltip(Property),
			ValueWidget,
			Indent,
			bHeader)
	];
}

bool FlilToonMaterialInstanceDetails::TryAppendMainColorCorrection(
	SVerticalBox& Panel,
	const FlilToonMaterialEditorSection& Section,
	const FlilToonMaterialEditorProperty& Property,
	const TSet<FString>& VisiblePaths,
	TSet<FString>& ConsumedPaths,
	const float Indent)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	if (FCString::Stricmp(Property.Path, TEXT("Main.MainTexHSVG")) != 0)
	{
		return false;
	}

	static const TCHAR* CorrectionPaths[] = {
		TEXT("Main.MainTexHSVG"),
		TEXT("Main.MainGradationStrength"),
		TEXT("Main.MainGradationTex"),
		TEXT("Main.MainColorAdjustMask"),
		// _TriMask is an upstream storage texture, not a user-facing control.
		TEXT("Main.TriMask")
	};
	for (const TCHAR* Path : CorrectionPaths)
	{
		if (VisiblePaths.Contains(Path))
		{
			ConsumedPaths.Add(Path);
		}
	}

	const FName ExpansionId(TEXT("MainColor_ColorCorrection"));
	const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> PinnedToolkit = Toolkit.Pin();
	const bool bSearching = PinnedToolkit.IsValid() &&
		!PinnedToolkit->GetSearchText().IsEmpty();
	const bool bExpanded = bSearching || (PinnedToolkit.IsValid() &&
		PinnedToolkit->IsChildExpanded(ExpansionId, false));

	TSharedRef<SVerticalBox> CorrectionPanel = SNew(SVerticalBox);
	CorrectionPanel->AddSlot()
	.AutoHeight()
	[
		SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
		.ContentPadding(FMargin(4.0f, 3.0f))
		.OnClicked_Lambda([WeakToolkit = Toolkit, ExpansionId]()
		{
			if (const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> Editor = WeakToolkit.Pin())
			{
				Editor->ToggleChildExpansion(ExpansionId);
			}
			return FReply::Handled();
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 5.0f, 0.0f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush(
					bExpanded ? TEXT("TreeArrow_Expanded") : TEXT("TreeArrow_Collapsed")))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Localize(TEXT("Color Correction"), TEXT("色調補正")))
				.Font(IDetailLayoutBuilder::GetDetailFontBold())
			]
		]
	];

	if (bExpanded)
	{
		TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
		if (VisiblePaths.Contains(TEXT("Main.MainColorAdjustMask")))
		{
			const TSharedPtr<IPropertyHandle> MaskHandle =
				FindHandle(TEXT("Main.MainColorAdjustMask"));
			if (MaskHandle.IsValid())
			{
				Body->AddSlot()
				.AutoHeight()
				[
					CreateLabeledPanelRow(
						Localize(TEXT("Mask"), TEXT("マスク")),
						GetPropertyTooltip(*FindProperty(TEXT("Main.MainColorAdjustMask"))),
						MaskHandle->CreatePropertyValueWidget(true),
						Indent + 12.0f)
				];
			}
		}

		const TSharedPtr<IPropertyHandle> HSVGHandle = FindHandle(TEXT("Main.MainTexHSVG"));
		if (HSVGHandle.IsValid())
		{
			Body->AddSlot()
			.AutoHeight()
			.Padding(Indent + 18.0f, 4.0f, 7.0f, 1.0f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("HSV / Gamma")))
				.Font(IDetailLayoutBuilder::GetDetailFontBold())
			];
			Body->AddSlot()
			.AutoHeight()
			.Padding(Indent + 24.0f, 1.0f, 7.0f, 3.0f)
			[
				CreatePropertyPanelValue(Property, HSVGHandle)
			];
		}

		const TSharedPtr<IPropertyHandle> GradationTexture =
			FindHandle(TEXT("Main.MainGradationTex"));
		const TSharedPtr<IPropertyHandle> GradationStrength =
			FindHandle(TEXT("Main.MainGradationStrength"));
		if (GradationTexture.IsValid() || GradationStrength.IsValid())
		{
			Body->AddSlot()
			.AutoHeight()
			.Padding(8.0f, 3.0f)
			[
				SNew(SSeparator)
			];
			TSharedRef<SHorizontalBox> GradationValue = SNew(SHorizontalBox);
			if (GradationTexture.IsValid())
			{
				GradationValue->AddSlot()
				.FillWidth(0.72f)
				[
					GradationTexture->CreatePropertyValueWidget(true)
				];
			}
			if (GradationStrength.IsValid())
			{
				GradationValue->AddSlot()
				.FillWidth(0.28f)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					GradationStrength->CreatePropertyValueWidget(true)
				];
			}
			const FlilToonMaterialEditorProperty* GradationProperty =
				FindProperty(TEXT("Main.MainGradationTex"));
			Body->AddSlot()
			.AutoHeight()
			[
				CreateLabeledPanelRow(
					Localize(TEXT("Gradation Map"), TEXT("グラデーションマップ")),
					GradationProperty ? GetPropertyTooltip(*GradationProperty) : FText::GetEmpty(),
					GradationValue,
					Indent + 12.0f)
			];
		}

		CorrectionPanel->AddSlot()
		.AutoHeight()
		.Padding(8.0f, 0.0f, 0.0f, 2.0f)
		[
			Body
		];
	}

	Panel.AddSlot()
	.AutoHeight()
	.Padding(4.0f, 2.0f)
	[
		CorrectionPanel
	];
	return true;
}

bool FlilToonMaterialInstanceDetails::TryAppendCompositePanelRows(
	SVerticalBox& Panel,
	const FlilToonMaterialEditorSection& Section,
	const FlilToonMaterialEditorProperty& Property,
	const TSet<FString>& VisiblePaths,
	TSet<FString>& ConsumedPaths,
	const float Indent)
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	const FlilToonMaterialEditorComposite* Composite = FindComposite(Property.Path);
	if (!Composite)
	{
		if (!FString(Property.CppType).StartsWith(TEXT("TObjectPtr<UTexture")))
		{
			return false;
		}

		const FString TexturePath = Property.Path;
		const FString STPath = TexturePath + TEXT("_ST");
		const FString ScrollRotatePath = TexturePath + TEXT("_ScrollRotate");
		const bool bHasST = VisiblePaths.Contains(STPath) && FindHandle(STPath).IsValid();
		const bool bHasScrollRotate =
			VisiblePaths.Contains(ScrollRotatePath) && FindHandle(ScrollRotatePath).IsValid();
		ConsumedPaths.Add(TexturePath);
		if (bHasST)
		{
			ConsumedPaths.Add(STPath);
		}
		if (bHasScrollRotate)
		{
			ConsumedPaths.Add(ScrollRotatePath);
		}

		const FName ExpansionId(*FString::Printf(TEXT("Texture_%s"), *TexturePath));
		const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> PinnedToolkit = Toolkit.Pin();
		const bool bExpanded = PinnedToolkit.IsValid() &&
			PinnedToolkit->IsChildExpanded(ExpansionId, false);
		TSharedRef<SHorizontalBox> ValueRow = SNew(SHorizontalBox);
		if (bHasST || bHasScrollRotate)
		{
			ValueRow->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 3.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
				.ContentPadding(0.0f)
				.ToolTipText(Localize(
					TEXT("Show texture UV settings"),
					TEXT("テクスチャのUV設定を表示")))
				.OnClicked_Lambda([WeakToolkit = Toolkit, ExpansionId]()
				{
					if (const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> Editor =
						WeakToolkit.Pin())
					{
						Editor->ToggleChildExpansion(ExpansionId);
					}
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush(
						bExpanded ? TEXT("TreeArrow_Expanded") : TEXT("TreeArrow_Collapsed")))
				]
			];
		}
		ValueRow->AddSlot()
		.FillWidth(1.0f)
		[
			FindHandle(TexturePath)->CreatePropertyValueWidget(true)
		];
		Panel.AddSlot()
		.AutoHeight()
		[
			CreateLabeledPanelRow(
				GetPanelPropertyLabel(Section, Property),
				GetPropertyTooltip(Property),
				ValueRow,
				Indent)
		];

		if (bExpanded && bHasST)
		{
			if (const FlilToonMaterialEditorProperty* STProperty = FindProperty(*STPath))
			{
				AppendPropertyPanelRow(Panel, Section, *STProperty, false, Indent + 16.0f);
			}
		}
		if (bExpanded && bHasScrollRotate)
		{
			if (const FlilToonMaterialEditorProperty* ScrollProperty =
				FindProperty(*ScrollRotatePath))
			{
				AppendPropertyPanelRow(Panel, Section, *ScrollProperty, false, Indent + 16.0f);
			}
		}
		return true;
	}

	TArray<FString> DeclaredPaths;
	FString(Composite->MemberPaths).ParseIntoArray(DeclaredPaths, TEXT("|"), true);
	TArray<FString> Paths;
	for (const FString& Path : DeclaredPaths)
	{
		if (VisiblePaths.Contains(Path) && FindHandle(Path).IsValid())
		{
			Paths.Add(Path);
			ConsumedPaths.Add(Path);
		}
	}
	if (Paths.IsEmpty())
	{
		return false;
	}

	if (Composite->Kind == ElilToonMaterialEditorCompositeKind::TextureColor ||
		Composite->Kind == ElilToonMaterialEditorCompositeKind::TextureValue)
	{
		const bool bTextureColor =
			Composite->Kind == ElilToonMaterialEditorCompositeKind::TextureColor;
		FString TexturePath;
		FString ColorPath;
		FString ValuePath;
		TArray<FString> ExtraPaths;
		for (const FString& Path : Paths)
		{
			const FlilToonMaterialEditorProperty* Member = FindProperty(*Path);
			if (Member && FString(Member->CppType).StartsWith(TEXT("TObjectPtr<UTexture")))
			{
				TexturePath = Path;
			}
			else if (bTextureColor && Member &&
				FCString::Stricmp(Member->CppType, TEXT("FLinearColor")) == 0)
			{
				ColorPath = Path;
			}
			else if (!bTextureColor && ValuePath.IsEmpty())
			{
				ValuePath = Path;
			}
			else
			{
				ExtraPaths.Add(Path);
			}
		}
		const FString PairedValuePath = bTextureColor ? ColorPath : ValuePath;
		if (TexturePath.IsEmpty() || PairedValuePath.IsEmpty())
		{
			return false;
		}

		const FString STPath = TexturePath + TEXT("_ST");
		const FString ScrollRotatePath = TexturePath + TEXT("_ScrollRotate");
		const bool bHasST = VisiblePaths.Contains(STPath) && FindHandle(STPath).IsValid();
		const bool bHasScrollRotate =
			VisiblePaths.Contains(ScrollRotatePath) && FindHandle(ScrollRotatePath).IsValid();
		if (bHasST)
		{
			ConsumedPaths.Add(STPath);
		}
		if (bHasScrollRotate)
		{
			ConsumedPaths.Add(ScrollRotatePath);
		}

		const FName ExpansionId(*FString::Printf(TEXT("Texture_%s"), *TexturePath));
		const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> PinnedToolkit = Toolkit.Pin();
		const bool bExpanded = PinnedToolkit.IsValid() &&
			PinnedToolkit->IsChildExpanded(ExpansionId, false);
		TSharedRef<SHorizontalBox> TextureRow = SNew(SHorizontalBox);
		if (bHasST || bHasScrollRotate)
		{
			TextureRow->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 3.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
				.ContentPadding(0.0f)
				.ToolTipText(Localize(TEXT("Show texture UV settings"), TEXT("テクスチャのUV設定を表示")))
				.OnClicked_Lambda([WeakToolkit = Toolkit, ExpansionId]()
				{
					if (const TSharedPtr<FlilToonMaterialInstanceEditorToolkit> Editor = WeakToolkit.Pin())
					{
						Editor->ToggleChildExpansion(ExpansionId);
					}
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush(
						bExpanded ? TEXT("TreeArrow_Expanded") : TEXT("TreeArrow_Collapsed")))
				]
			];
		}
		TextureRow->AddSlot()
		.FillWidth(1.0f)
		[
			FindHandle(TexturePath)->CreatePropertyValueWidget(true)
		];

		TSharedRef<SVerticalBox> CompoundValue = SNew(SVerticalBox);
		auto AddCompoundMember = [&CompoundValue](
			const FText& Label,
			const TSharedRef<SWidget>& Widget,
			const FMargin& Padding)
		{
			CompoundValue->AddSlot()
			.AutoHeight()
			.Padding(Padding)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(0.26f)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.74f)
				.VAlign(VAlign_Center)
				[
					Widget
				]
			];
		};
		AddCompoundMember(
			bTextureColor
				? Localize(TEXT("Color"), TEXT("色"))
				: GetCompoundLabel(PairedValuePath),
			FindHandle(PairedValuePath)->CreatePropertyValueWidget(true),
			FMargin(0.0f, 0.0f, 0.0f, 2.0f));
		AddCompoundMember(
			Localize(TEXT("Texture"), TEXT("テクスチャ")),
			TextureRow,
			FMargin(0.0f));

		const bool bMainColor = TexturePath == TEXT("Main.MainTex");
		Panel.AddSlot()
		.AutoHeight()
		[
			CreateLabeledPanelRow(
				bMainColor
					? Localize(TEXT("Main Color"), TEXT("メインカラー"))
					: bTextureColor
						? Localize(TEXT("Color / Mask"), TEXT("色 / マスク"))
						: GetPanelPropertyLabel(Section, Property),
				GetPropertyTooltip(Property),
				CompoundValue,
				Indent)
		];

		static const TSet<FString> SeparateAlphaPaths = {
			TEXT("Lighting.BacklightColor"),
			TEXT("Main.Main2ndColor"),
			TEXT("Main.Main3rdColor"),
			TEXT("Emission.EmissionColor"),
			TEXT("Emission.Emission2ndColor")
		};
		if (bTextureColor && SeparateAlphaPaths.Contains(ColorPath))
		{
			const TSharedPtr<IPropertyHandle> AlphaHandle =
				FindHandle(ColorPath)->GetChildHandle(TEXT("A"), false);
			Panel.AddSlot()
			.AutoHeight()
			[
				CreateLabeledPanelRow(
					Localize(TEXT("Alpha"), TEXT("アルファ")),
					GetPropertyTooltip(Property),
					MakeCompactPropertyValueWidget(AlphaHandle),
					Indent + 16.0f)
			];
		}

		if (bExpanded && bHasST)
		{
			const FlilToonMaterialEditorProperty* STProperty = FindProperty(*STPath);
			if (STProperty)
			{
				AppendPropertyPanelRow(Panel, Section, *STProperty, false, Indent + 16.0f);
			}
		}
		if (bExpanded && bHasScrollRotate)
		{
			const FlilToonMaterialEditorProperty* ScrollProperty = FindProperty(*ScrollRotatePath);
			if (ScrollProperty)
			{
				AppendPropertyPanelRow(Panel, Section, *ScrollProperty, false, Indent + 16.0f);
			}
		}
		for (const FString& ExtraPath : ExtraPaths)
		{
			if (const FlilToonMaterialEditorProperty* ExtraProperty = FindProperty(*ExtraPath))
			{
				AppendPropertyPanelRow(Panel, Section, *ExtraProperty, false, Indent + 12.0f);
			}
		}
		return true;
	}

	TArray<FText> Labels;
	for (const FString& Path : Paths)
	{
		Labels.Add(GetCompoundLabel(Path));
	}
	FText CompositeLabel;
	int32 ColumnCount = 2;
	if (Composite->Kind == ElilToonMaterialEditorCompositeKind::Blend)
	{
		CompositeLabel = Localize(TEXT("Blend Settings"), TEXT("ブレンド設定"));
	}
	else if (Composite->Kind == ElilToonMaterialEditorCompositeKind::Stencil)
	{
		CompositeLabel = Localize(TEXT("Stencil Settings"), TEXT("ステンシル設定"));
	}
	else
	{
		CompositeLabel = Localize(TEXT("Dissolve"), TEXT("ディゾルブ"));
		ColumnCount = Paths.Num() <= 2 ? 1 : 2;
	}
	Panel.AddSlot()
	.AutoHeight()
	[
		CreateLabeledPanelRow(
			CompositeLabel,
			GetPropertyTooltip(Property),
			CreatePropertyGridWidget(Paths, Labels, ColumnCount),
			Indent)
	];
	return true;
}

FText FlilToonMaterialInstanceDetails::GetPanelPropertyLabel(
	const FlilToonMaterialEditorSection& Section,
	const FlilToonMaterialEditorProperty& Property) const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	FString Label = GetPropertyLabel(Property).ToString();
	const FString SectionLabel = GetSectionLabel(Section).ToString();
	const FString Prefix = SectionLabel + TEXT(" ");
	if (Label.StartsWith(Prefix, ESearchCase::IgnoreCase))
	{
		Label.RightChopInline(Prefix.Len());
	}
	return FText::FromString(Label);
}

FText FlilToonMaterialInstanceDetails::GetFeatureHeaderLabel(
	const FlilToonMaterialEditorSection& Section,
	const FlilToonMaterialEditorProperty& Property) const
{
	FString Label = lilToon::Editor::MaterialEditorLayout::GetPropertyLabel(Property).ToString();
	if (Label.StartsWith(TEXT("Use "), ESearchCase::IgnoreCase))
	{
		Label.RightChopInline(4);
	}
	Label.RemoveFromEnd(TEXT("を使用"));
	if (Label.Equals(TEXT("Enabled"), ESearchCase::IgnoreCase) || Label.IsEmpty())
	{
		return lilToon::Editor::MaterialEditorLayout::GetSectionLabel(Section);
	}
	return FText::FromString(Label);
}

bool FlilToonMaterialInstanceDetails::IsFeatureHeader(
	const FlilToonMaterialEditorProperty& Property) const
{
	static const TSet<FString> HeaderPaths = {
		TEXT("Main.bUseMain2ndTex"), TEXT("Main.bUseMain3rdTex"), TEXT("Main.bUseUDIMDiscard"),
		TEXT("Lighting.bUseFakeShadow"), TEXT("Lighting.bUseShadow"), TEXT("Lighting.bUseRimShade"),
		TEXT("Lighting.bUseBacklight"),
		TEXT("Normal.bUseBumpMap"), TEXT("Normal.bUseBump2ndMap"), TEXT("Normal.bUseParallax"),
		TEXT("Reflection.bUseAnisotropy"), TEXT("Reflection.bUseReflection"),
		TEXT("MatCap.bUseMatCap"), TEXT("MatCap.bUseMatCap2nd"), TEXT("Rim.bUseRim"),
		TEXT("Glitter.bUseGlitter"), TEXT("Emission.bUseEmission"), TEXT("Emission.bUseEmission2nd"),
		TEXT("AudioLink.bUseAudioLink"), TEXT("Dissolve.bIDMaskCompile"), TEXT("Outline.bUseOutline"),
		TEXT("Tessellation.bEnabled")
	};
	return HeaderPaths.Contains(Property.Path);
}

bool FlilToonMaterialInstanceDetails::ShouldSeparateBefore(
	const FlilToonMaterialEditorProperty& Property) const
{
	// The rows lilToon 2.3.4 draws a lilEditorGUI.DrawLine() before.
	static const TSet<FString> SeparatorPaths = {
		TEXT("Lighting.AsUnlit"), TEXT("Lighting.AAStrength"),
		TEXT("Main.Main2ndTexUVMode"), TEXT("Main.Main2ndBlendMask"), TEXT("Main.Main2ndDissolveMode"),
		TEXT("Main.Main3rdTexUVMode"), TEXT("Main.Main3rdBlendMask"), TEXT("Main.Main3rdDissolveMode"),
		TEXT("Lighting.ShadowColorType"), TEXT("Lighting.ShadowColor2"), TEXT("Lighting.ShadowColor3"),
		TEXT("Lighting.ShadowBorderColor"), TEXT("Lighting.ShadowMainStrength"),
		TEXT("Lighting.ShadowBlurMask"), TEXT("Lighting.ShadowBorderMask"),
		TEXT("Emission.EmissionBlendMask"), TEXT("Emission.EmissionBlinkStrength"),
		TEXT("Emission.bEmissionUseGrad"), TEXT("Emission.EmissionParallaxDepth"),
		TEXT("Emission.Emission2ndBlendMask"), TEXT("Emission.Emission2ndBlinkStrength"),
		TEXT("Emission.bEmission2ndUseGrad"), TEXT("Emission.Emission2ndParallaxDepth"),
		TEXT("Normal.NormalMap2ndScaleMask"),
		TEXT("Reflection.AnisotropyScale"), TEXT("Reflection.bAnisotropy2Reflection"),
		TEXT("Reflection.Anisotropy2ndTangentWidth"), TEXT("Reflection.AnisotropyShiftNoiseMask"),
		TEXT("Lighting.BacklightNormalStrength"),
		TEXT("Reflection.Metallic"), TEXT("Reflection.ReflectionColor"), TEXT("Reflection.bApplySpecular"),
		TEXT("MatCap.MatCapBlendMask"), TEXT("MatCap.bMatCapCustomNormal"),
		TEXT("MatCap.MatCap2ndBlendMask"), TEXT("MatCap.bMatCap2ndCustomNormal"),
		TEXT("Rim.RimDirStrength"), TEXT("Rim.RimIndirRange"), TEXT("Rim.RimNormalStrength"),
		TEXT("Glitter.bGlitterApplyShape"), TEXT("Glitter.GlitterParams1"),
		TEXT("Reflection.GemParticleLoop"), TEXT("Reflection.GemVRParallaxStrength"),
		TEXT("Outline.OutlineLitColor"), TEXT("Outline.OutlineEnableLighting"), TEXT("Outline.OutlineWidthMask"),
		TEXT("Outline.OutlineCullMode"), TEXT("Outline.OutlineSrcBlend"),
		TEXT("Outline.OutlineAdditionalLightBlendMode"),
		TEXT("Lighting.DistanceFadeRimColor"),
		TEXT("AudioLink.AudioLinkDefaultValue"), TEXT("AudioLink.bAudioLink2Main2nd"),
		TEXT("AudioLink.AudioLinkVertexStrength"), TEXT("AudioLink.bAudioLinkAsLocal"),
		TEXT("Fur.FurNoiseMask"), TEXT("Fur.FurLayerNum"), TEXT("Fur.FurRimColor"),
		TEXT("Fur.FurCullMode"), TEXT("Fur.FurSrcBlend"), TEXT("Fur.FurAdditionalLightBlendMode"),
		TEXT("RenderState.bZClip"), TEXT("RenderState.SrcBlend"), TEXT("RenderState.PreOutType"),
		TEXT("RenderState.PreSrcBlend"), TEXT("RenderState.TransparentSortMode")
	};
	return SeparatorPaths.Contains(Property.Path);
}
