#include "lilToonMaterialEditorLayout.h"

#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "PropertyHandle.h"
#include "UObject/EnumProperty.h"

namespace
{
#include "lilToonMaterialEditorLayout.generated.inl"

bool TryReadIntegralValue(const TSharedPtr<IPropertyHandle>& Handle, int64& OutValue)
{
	if (!Handle.IsValid() || !Handle->IsValidHandle())
	{
		return false;
	}

	if (const FProperty* Property = Handle->GetProperty())
	{
		if (Property->IsA<FBoolProperty>())
		{
			bool bValue = false;
			if (Handle->GetValue(bValue) == FPropertyAccess::Success)
			{
				OutValue = bValue ? 1 : 0;
				return true;
			}
			return false;
		}

		if (Property->IsA<FEnumProperty>() || Property->IsA<FByteProperty>())
		{
			uint8 Value = 0;
			if (Handle->GetValue(Value) == FPropertyAccess::Success)
			{
				OutValue = Value;
				return true;
			}
		}

		if (Property->IsA<FIntProperty>())
		{
			int32 Value = 0;
			if (Handle->GetValue(Value) == FPropertyAccess::Success)
			{
				OutValue = Value;
				return true;
			}
		}
	}

	FString FormattedValue;
	if (Handle->GetValueAsFormattedString(FormattedValue) != FPropertyAccess::Success)
	{
		return false;
	}
	return LexTryParseString(OutValue, *FormattedValue);
}

FString TranslateEnumToken(const FString& Token)
{
	static const TMap<FString, FString> Translations =
	{
		{ TEXT("None"), TEXT("なし") },
		{ TEXT("Disabled"), TEXT("無効") },
		{ TEXT("Enabled"), TEXT("有効") },
		{ TEXT("Opaque"), TEXT("不透明") },
		{ TEXT("Cutout"), TEXT("カットアウト") },
		{ TEXT("Transparent"), TEXT("透明") },
		{ TEXT("Refraction"), TEXT("屈折") },
		{ TEXT("Blur"), TEXT("ぼかし") },
		{ TEXT("Normal"), TEXT("通常") },
		{ TEXT("Add"), TEXT("加算") },
		{ TEXT("Subtract"), TEXT("減算") },
		{ TEXT("Reverse"), TEXT("逆") },
		{ TEXT("Multiply"), TEXT("乗算") },
		{ TEXT("Screen"), TEXT("スクリーン") },
		{ TEXT("Replace"), TEXT("置換") },
		{ TEXT("Off"), TEXT("オフ") },
		{ TEXT("Front"), TEXT("前面") },
		{ TEXT("Back"), TEXT("背面") },
		{ TEXT("Always"), TEXT("常に") },
		{ TEXT("Never"), TEXT("なし") },
		{ TEXT("Less"), TEXT("小さい") },
		{ TEXT("Equal"), TEXT("等しい") },
		{ TEXT("Greater"), TEXT("大きい") },
		{ TEXT("Not"), TEXT("非") },
		{ TEXT("Keep"), TEXT("保持") },
		{ TEXT("Zero"), TEXT("ゼロ") },
		{ TEXT("Invert"), TEXT("反転") },
		{ TEXT("Increment"), TEXT("増加") },
		{ TEXT("Decrement"), TEXT("減少") },
		{ TEXT("Saturate"), TEXT("飽和") },
		{ TEXT("Wrap"), TEXT("循環") },
		{ TEXT("One"), TEXT("1") },
		{ TEXT("Two"), TEXT("2") },
		{ TEXT("Minus"), TEXT("マイナス") },
		{ TEXT("Src"), TEXT("入力元") },
		{ TEXT("Dst"), TEXT("出力先") },
		{ TEXT("Color"), TEXT("カラー") },
		{ TEXT("Texture"), TEXT("テクスチャ") },
		{ TEXT("Strength"), TEXT("強度") },
		{ TEXT("Distance"), TEXT("距離") },
		{ TEXT("View"), TEXT("ビュー") },
		{ TEXT("Depth"), TEXT("深度") },
		{ TEXT("Position"), TEXT("位置") },
		{ TEXT("Point"), TEXT("点") },
		{ TEXT("Line"), TEXT("線") },
		{ TEXT("Vertex"), TEXT("頂点") },
		{ TEXT("Pixel"), TEXT("ピクセル") },
		{ TEXT("Pass"), TEXT("パス") },
		{ TEXT("Mono"), TEXT("モノクロ") },
		{ TEXT("Fixed"), TEXT("固定") },
		{ TEXT("Mask"), TEXT("マスク") },
		{ TEXT("Spectrum"), TEXT("スペクトラム") },
		{ TEXT("Red"), TEXT("赤") },
		{ TEXT("Width"), TEXT("幅") },
		{ TEXT("Rgb"), TEXT("RGB") },
		{ TEXT("Direction"), TEXT("方向") },
		{ TEXT("By"), TEXT("基準") },
		{ TEXT("Component"), TEXT("コンポーネント") },
		{ TEXT("Bounds"), TEXT("境界") },
		{ TEXT("Mesh"), TEXT("メッシュ") },
		{ TEXT("Section"), TEXT("セクション") },
		{ TEXT("Triangle"), TEXT("三角形") },
		{ TEXT("Approx"), TEXT("近似") },
		{ TEXT("Manual"), TEXT("手動") },
		{ TEXT("Priority"), TEXT("優先度") },
		{ TEXT("Flat"), TEXT("フラット") },
		{ TEXT("Lighten"), TEXT("明るい方") },
		{ TEXT("Compatible"), TEXT("互換") },
		{ TEXT("Gamma"), TEXT("ガンマ") },
		{ TEXT("Linear"), TEXT("リニア") },
		{ TEXT("Full"), TEXT("Full") },
		{ TEXT("Lite"), TEXT("Lite") }
	};

	TArray<FString> Words;
	Token.ParseIntoArray(Words, TEXT(" "), true);
	for (FString& Word : Words)
	{
		if (const FString* Translation = Translations.Find(Word))
		{
			Word = *Translation;
		}
	}
	return FString::Join(Words, TEXT(" "));
}

template <typename ReadValueType>
bool EvaluateConditionImpl(const TCHAR* Condition, ReadValueType&& ReadValue)
{
	if (!Condition || Condition[0] == TEXT('\0'))
	{
		return true;
	}

	TArray<FString> Terms;
	FString(Condition).ParseIntoArray(Terms, TEXT("||"), true);
	if (Terms.Num() > 1)
	{
		for (const FString& Alternative : Terms)
		{
			if (EvaluateConditionImpl(*Alternative, ReadValue)) return true;
		}
		return false;
	}
	Terms.Reset();
	FString(Condition).ParseIntoArray(Terms, TEXT("&&"), true);
	for (FString Term : Terms)
	{
		Term.TrimStartAndEndInline();
		FString PropertyPath = Term;
		FString Operator;
		FString Operand;
		if (Term.Split(TEXT(" in "), &PropertyPath, &Operand))
		{
			Operator = TEXT("in");
		}
		else if (Term.Split(TEXT("!="), &PropertyPath, &Operand))
		{
			Operator = TEXT("!=");
		}
		else if (Term.Split(TEXT("=="), &PropertyPath, &Operand))
		{
			Operator = TEXT("==");
		}
		PropertyPath.TrimStartAndEndInline();
		Operand.TrimStartAndEndInline();

		int64 Value = 0;
		if (!ReadValue(PropertyPath, Value))
		{
			return false;
		}

		if (Operator.IsEmpty())
		{
			if (Value == 0)
			{
				return false;
			}
			continue;
		}

		if (Operator == TEXT("in"))
		{
			Operand.RemoveFromStart(TEXT("("));
			Operand.RemoveFromEnd(TEXT(")"));
			TArray<FString> Values;
			Operand.ParseIntoArray(Values, TEXT(","), true);
			const bool bFound = Values.ContainsByPredicate(
				[Value](FString Candidate)
				{
					Candidate.TrimStartAndEndInline();
					int64 CandidateValue = 0;
					return LexTryParseString(CandidateValue, *Candidate) && CandidateValue == Value;
				});
			if (!bFound)
			{
				return false;
			}
			continue;
		}

		int64 ExpectedValue = 0;
		if (!LexTryParseString(ExpectedValue, *Operand) ||
			(Operator == TEXT("==") && Value != ExpectedValue) ||
			(Operator == TEXT("!=") && Value == ExpectedValue))
		{
			return false;
		}
	}
	return true;
}
}

namespace lilToon::Editor::MaterialEditorLayout
{
TConstArrayView<FlilToonMaterialEditorSection> GetSections()
{
	return MakeArrayView(GlilToonMaterialEditorSections);
}

TConstArrayView<const TCHAR*> GetTopLevelPropertyPaths()
{
	return MakeArrayView(GlilToonMaterialEditorTopLevelPropertyPaths);
}

TConstArrayView<FlilToonMaterialEditorProperty> GetProperties()
{
	return MakeArrayView(GlilToonMaterialEditorProperties);
}

TConstArrayView<FlilToonMaterialEditorComposite> GetComposites()
{
	return MakeArrayView(GlilToonMaterialEditorComposites);
}

const TCHAR* GetCondition(const int32 PropertyIndex)
{
	return PropertyIndex >= 0 && PropertyIndex < UE_ARRAY_COUNT(GlilToonMaterialEditorConditions)
		? GlilToonMaterialEditorConditions[PropertyIndex]
		: TEXT("");
}

const FlilToonMaterialEditorSection* FindSection(const TCHAR* SectionId)
{
	return GetSections().FindByPredicate(
		[SectionId](const FlilToonMaterialEditorSection& Section)
		{
			return FCString::Stricmp(Section.Id, SectionId) == 0;
		});
}

int32 FindPropertyIndex(const TCHAR* PropertyPath)
{
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties = GetProperties();
	for (int32 Index = 0; Index < Properties.Num(); ++Index)
	{
		if (FCString::Stricmp(Properties[Index].Path, PropertyPath) == 0)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

const FlilToonMaterialEditorProperty* FindProperty(const TCHAR* PropertyPath)
{
	const int32 Index = FindPropertyIndex(PropertyPath);
	return Index == INDEX_NONE ? nullptr : &GetProperties()[Index];
}

const FlilToonMaterialEditorComposite* FindComposite(const TCHAR* AnchorPath)
{
	return GetComposites().FindByPredicate(
		[AnchorPath](const FlilToonMaterialEditorComposite& Composite)
		{
			return FCString::Stricmp(Composite.AnchorPath, AnchorPath) == 0;
		});
}

bool IsJapaneseCulture()
{
	const FCultureRef Language = FInternationalization::Get().GetCurrentLanguage();
	return Language->GetTwoLetterISOLanguageName().Equals(TEXT("ja"), ESearchCase::IgnoreCase);
}

FText Localize(const TCHAR* English, const TCHAR* Japanese)
{
	return FText::FromString(IsJapaneseCulture() ? Japanese : English);
}

FText GetSectionLabel(const FlilToonMaterialEditorSection& Section)
{
	return Localize(Section.LabelEn, Section.LabelJa);
}

FText GetSectionTooltip(const FlilToonMaterialEditorSection& Section)
{
	return Localize(Section.TooltipEn, Section.TooltipJa);
}

FText GetPropertyLabel(const FlilToonMaterialEditorProperty& Property)
{
	return Localize(Property.LabelEn, Property.LabelJa);
}

FText GetPropertyTooltip(const FlilToonMaterialEditorProperty& Property)
{
	return Localize(Property.TooltipEn, Property.TooltipJa);
}

FText GetPropertyFilterText(const FlilToonMaterialEditorProperty& Property)
{
	return FText::FromString(FString::Printf(
		TEXT("%s %s %s %s"),
		Property.LabelEn,
		Property.LabelJa,
		Property.Path,
		Property.UnityAliases));
}

FText LocalizeEnumValue(const UEnum& Enum, const int64 Value)
{
	const FText EnglishText = Enum.GetDisplayNameTextByValue(Value);
	if (!IsJapaneseCulture())
	{
		return EnglishText;
	}
	return FText::FromString(TranslateEnumToken(EnglishText.ToString()));
}

bool EvaluateCondition(
	const TCHAR* Condition,
	const TMap<FString, TSharedPtr<IPropertyHandle>>& PropertyHandles)
{
	return EvaluateConditionImpl(
		Condition,
		[&PropertyHandles](const FString& PropertyPath, int64& OutValue)
		{
			const TSharedPtr<IPropertyHandle>* Handle = PropertyHandles.Find(PropertyPath);
			return Handle && TryReadIntegralValue(*Handle, OutValue);
		});
}

bool EvaluateCondition(
	const TCHAR* Condition,
	const TMap<FString, int64>& PropertyValues)
{
	return EvaluateConditionImpl(
		Condition,
		[&PropertyValues](const FString& PropertyPath, int64& OutValue)
		{
			if (const int64* Value = PropertyValues.Find(PropertyPath))
			{
				OutValue = *Value;
				return true;
			}
			return false;
		});
}

bool IsPropertyVisible(
	const int32 PropertyIndex,
	const bool bRawMode,
	const bool bFullProfile,
	const TMap<FString, TSharedPtr<IPropertyHandle>>& PropertyHandles)
{
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties = GetProperties();
	if (!Properties.IsValidIndex(PropertyIndex))
	{
		return false;
	}
	const FlilToonMaterialEditorProperty& Property = Properties[PropertyIndex];
	return bRawMode ||
		(!Property.bRawOnly && (!Property.bFullOnly || bFullProfile) &&
		 EvaluateCondition(GetCondition(PropertyIndex), PropertyHandles));
}

bool IsPropertyVisible(
	const int32 PropertyIndex,
	const bool bRawMode,
	const bool bFullProfile,
	const TMap<FString, int64>& PropertyValues)
{
	const TConstArrayView<FlilToonMaterialEditorProperty> Properties = GetProperties();
	if (!Properties.IsValidIndex(PropertyIndex))
	{
		return false;
	}
	const FlilToonMaterialEditorProperty& Property = Properties[PropertyIndex];
	return bRawMode ||
		(!Property.bRawOnly && (!Property.bFullOnly || bFullProfile) &&
		 EvaluateCondition(GetCondition(PropertyIndex), PropertyValues));
}
}
