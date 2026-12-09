#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"
#include "PropertyHandle.h"

namespace lilToon::Editor::MaterialWidgets
{
TSharedRef<SWidget> MakeCompactPropertyValueWidget(const TSharedPtr<IPropertyHandle>& Handle);

FText GetCompoundLabel(const FString& Path);

FText JoinFilterText(const TArray<FString>& Paths);

}
