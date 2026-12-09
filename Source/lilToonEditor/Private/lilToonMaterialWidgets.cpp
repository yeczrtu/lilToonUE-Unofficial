#include "lilToonMaterialWidgets.h"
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


using namespace lilToon::Editor::MaterialWidgets;

namespace lilToon::Editor::MaterialWidgets
{
TSharedRef<SWidget> MakeCompactPropertyValueWidget(const TSharedPtr<IPropertyHandle>& Handle)
{
	return Handle.IsValid() && Handle->IsValidHandle()
		? Handle->CreatePropertyValueWidget(true)
		: SNew(STextBlock).Text(FText::FromString(TEXT("<invalid>")));
}

FText GetCompoundLabel(const FString& Path)
{
	if (const FlilToonMaterialEditorProperty* Property =
		lilToon::Editor::MaterialEditorLayout::FindProperty(*Path))
	{
		return lilToon::Editor::MaterialEditorLayout::GetPropertyLabel(*Property);
	}
	return FText::FromString(Path);
}

FText JoinFilterText(const TArray<FString>& Paths)
{
	FString Filter;
	for (const FString& Path : Paths)
	{
		if (const FlilToonMaterialEditorProperty* Property =
			lilToon::Editor::MaterialEditorLayout::FindProperty(*Path))
		{
			Filter += TEXT(" ");
			Filter += lilToon::Editor::MaterialEditorLayout::GetPropertyFilterText(*Property).ToString();
		}
	}
	return FText::FromString(Filter);
}

}
