#pragma once

#include "CoreMinimal.h"

class IPropertyHandle;

enum class ElilToonMaterialEditorWidget : uint8
{
	Default,
	ST,
	ScrollRotate,
	HSVG,
	DistanceFade,
	PackedVector,
	IDMaskTable,
	UDIMGrid,
	CompositeMember
};

enum class ElilToonMaterialEditorCompositeKind : uint8
{
	TextureColor,
	TextureValue,
	Blend,
	Stencil,
	Dissolve
};

struct FlilToonMaterialEditorSection
{
	const TCHAR* Id;
	const TCHAR* LabelEn;
	const TCHAR* LabelJa;
	const TCHAR* TooltipEn;
	const TCHAR* TooltipJa;
	bool bInitiallyExpanded;
};

struct FlilToonMaterialEditorProperty
{
	const TCHAR* Group;
	const TCHAR* Name;
	const TCHAR* Path;
	const TCHAR* CppType;
	const TCHAR* SourceCategory;
	const TCHAR* SectionId;
	const TCHAR* LabelEn;
	const TCHAR* LabelJa;
	const TCHAR* TooltipEn;
	const TCHAR* TooltipJa;
	const TCHAR* UnityAliases;
	ElilToonMaterialEditorWidget Widget;
	bool bFullOnly;
	bool bRawOnly;
	bool bController;
};

struct FlilToonMaterialEditorComposite
{
	ElilToonMaterialEditorCompositeKind Kind;
	const TCHAR* AnchorPath;
	const TCHAR* MemberPaths;
};

namespace lilToon::Editor::MaterialEditorLayout
{
TConstArrayView<FlilToonMaterialEditorSection> GetSections();
TConstArrayView<const TCHAR*> GetTopLevelPropertyPaths();
TConstArrayView<FlilToonMaterialEditorProperty> GetProperties();
TConstArrayView<FlilToonMaterialEditorComposite> GetComposites();
const TCHAR* GetCondition(int32 PropertyIndex);
const FlilToonMaterialEditorSection* FindSection(const TCHAR* SectionId);
const FlilToonMaterialEditorProperty* FindProperty(const TCHAR* PropertyPath);
const FlilToonMaterialEditorComposite* FindComposite(const TCHAR* AnchorPath);
int32 FindPropertyIndex(const TCHAR* PropertyPath);
bool IsJapaneseCulture();
FText Localize(const TCHAR* English, const TCHAR* Japanese);
FText GetSectionLabel(const FlilToonMaterialEditorSection& Section);
FText GetSectionTooltip(const FlilToonMaterialEditorSection& Section);
FText GetPropertyLabel(const FlilToonMaterialEditorProperty& Property);
FText GetPropertyTooltip(const FlilToonMaterialEditorProperty& Property);
FText GetPropertyFilterText(const FlilToonMaterialEditorProperty& Property);
FText LocalizeEnumValue(const UEnum& Enum, int64 Value);
bool EvaluateCondition(
	const TCHAR* Condition,
	const TMap<FString, TSharedPtr<IPropertyHandle>>& PropertyHandles);
bool EvaluateCondition(
	const TCHAR* Condition,
	const TMap<FString, int64>& PropertyValues);
bool IsPropertyVisible(
	int32 PropertyIndex,
	bool bRawMode,
	bool bFullProfile,
	const TMap<FString, TSharedPtr<IPropertyHandle>>& PropertyHandles);
bool IsPropertyVisible(
	int32 PropertyIndex,
	bool bRawMode,
	bool bFullProfile,
	const TMap<FString, int64>& PropertyValues);
}
