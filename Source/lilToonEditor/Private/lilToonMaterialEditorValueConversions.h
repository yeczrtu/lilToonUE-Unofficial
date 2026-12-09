#pragma once

#include "CoreMinimal.h"
#include "lilToonMaterialEditorLayout.h"

namespace lilToon::Editor::MaterialEditorValues
{
inline float ToDisplayComponent(
	const ElilToonMaterialEditorWidget Widget,
	const int32 ComponentIndex,
	float StoredValue)
{
	if (Widget == ElilToonMaterialEditorWidget::ScrollRotate)
	{
		if (ComponentIndex == 2)
		{
			return FMath::RadiansToDegrees(StoredValue);
		}
		if (ComponentIndex == 3)
		{
			return StoredValue / UE_TWO_PI;
		}
	}
	return StoredValue;
}

inline float FromDisplayComponent(
	const ElilToonMaterialEditorWidget Widget,
	const int32 ComponentIndex,
	float DisplayValue)
{
	if (Widget == ElilToonMaterialEditorWidget::ScrollRotate)
	{
		if (ComponentIndex == 2)
		{
			return FMath::DegreesToRadians(DisplayValue);
		}
		if (ComponentIndex == 3)
		{
			return DisplayValue * UE_TWO_PI;
		}
	}
	return DisplayValue;
}

inline float ToInverseBorderDisplay(const float StoredValue)
{
	return 1.0f - StoredValue;
}

inline float FromInverseBorderDisplay(const float DisplayValue)
{
	return 1.0f - DisplayValue;
}

inline int32 GetUDIMTileNumber(const int32 Row, const int32 Column)
{
	return 1001 + Row * 10 + Column;
}
}
