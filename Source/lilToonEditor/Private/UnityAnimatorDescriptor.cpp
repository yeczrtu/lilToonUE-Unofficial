#include "UnityAnimatorDescriptor.h"
#include "UnityYamlPrimitives.h"

namespace
{
bool SplitProperty(const FString& Property, bool& bSpecial, int32& Index, FString& Field)
{
	bSpecial = Property.StartsWith(TEXT("specialAnimationLayers."), ESearchCase::CaseSensitive);
	const FString Prefix = bSpecial ? TEXT("specialAnimationLayers.") : TEXT("baseAnimationLayers.");
	if (!Property.StartsWith(Prefix, ESearchCase::CaseSensitive)) { return false; }
	const FString Tail = Property.Mid(Prefix.Len());
	if (Tail == TEXT("Array.size")) { Index = INDEX_NONE; Field = Tail; return true; }
	if (!Tail.StartsWith(TEXT("Array.data["), ESearchCase::CaseSensitive)) { return false; }
	Index = ParseUnityArrayDataIndex(Tail); int32 End = INDEX_NONE;
	if (Index < 0 || !Tail.FindChar(TEXT(']'), End) || Tail.Mid(End, 2) != TEXT("].")) { return false; }
	Field = Tail.Mid(End + 2);
	return Field == TEXT("animatorController") || Field == TEXT("isDefault") || Field == TEXT("type");
}
}

FUnityAnimatorDescriptorData ParseUnityAnimatorDescriptor(const FString& Block, const FString& Guid)
{
	FUnityAnimatorDescriptorData Result;
	Result.bPresent = Block.Contains(TEXT("baseAnimationLayers:")) && Block.Contains(TEXT("customEyeLookSettings:"));
	if (!Result.bPresent) { return Result; }
	TArray<FString> Lines; Block.ParseIntoArrayLines(Lines);
	FoldUnityYamlPlainScalarLines(Lines);
	TArray<FUnityAnimatorDescriptorSlot>* Slots = nullptr;
	int32 SectionIndent = INDEX_NONE;
	for (const FString& Line : Lines)
	{
		FString Text = Line.TrimStartAndEnd();
		const int32 Indent = Line.Len() - Line.TrimStart().Len();
		if (Text.StartsWith(TEXT("customizeAnimationLayers:"))) { Result.bCustomize = ParseUnityBoolValue(Text, TEXT("customizeAnimationLayers"), false); }
		if (Text.StartsWith(TEXT("baseAnimationLayers:")) || Text.StartsWith(TEXT("specialAnimationLayers:")))
		{
			Slots = Text.StartsWith(TEXT("baseAnimationLayers:")) ? &Result.BaseLayers : &Result.SpecialLayers;
			SectionIndent = Indent; continue;
		}
		if (!Slots || Text.IsEmpty()) { continue; }
		if (Indent <= SectionIndent && !Text.StartsWith(TEXT("- "))) { Slots = nullptr; continue; }
		if (Text.RemoveFromStart(TEXT("- "))) { Slots->AddDefaulted(); }
		if (Slots->IsEmpty()) { continue; }
		auto& Slot = Slots->Last();
		if (Text.StartsWith(TEXT("isDefault:"))) { Slot.bDefault = ParseUnityBoolValue(Text, TEXT("isDefault"), true); }
		else if (Text.StartsWith(TEXT("type:"))) { FString Value; ExtractInlineValue(Text, TEXT("type"), Value); Slot.Type = FCString::Atoi(*Value); }
		else if (Text.StartsWith(TEXT("animatorController:")))
		{
			Slot.Controller = ParseUnityObjectRef(Text);
			if (Slot.Controller.FileId && Slot.Controller.Guid.IsEmpty()) { Slot.Controller.Guid = Guid; }
		}
	}
	return Result;
}

bool IsUnityAnimatorDescriptorProperty(const FString& Property)
{
	if (Property == TEXT("customizeAnimationLayers")) { return true; }
	bool bSpecial; int32 Index; FString Field; return SplitProperty(Property, bSpecial, Index, Field);
}

bool ApplyUnityAnimatorDescriptorOverride(FUnityAnimatorDescriptorData& Data, const FUnityAnimatorDescriptorOverride& Override)
{
	if (!Data.bPresent) { return false; }
	if (Override.Property == TEXT("customizeAnimationLayers")) { Data.bCustomize = Override.Value != 0; return true; }
	bool bSpecial; int32 Index; FString Field;
	if (!SplitProperty(Override.Property, bSpecial, Index, Field)) { return false; }
	auto& Slots = bSpecial ? Data.SpecialLayers : Data.BaseLayers;
	if (Field == TEXT("Array.size"))
	{
		if (Override.Value < 0 || Override.Value > 1024) { return false; }
		const int32 Previous = Slots.Num(); const FUnityAnimatorDescriptorSlot Last = Previous ? Slots.Last() : FUnityAnimatorDescriptorSlot();
		Slots.SetNum(Override.Value);
		for (int32 I = Previous; I < Slots.Num(); ++I) { Slots[I] = Last; }
		return true;
	}
	if (!Slots.IsValidIndex(Index)) { return false; }
	if (Field == TEXT("animatorController")) { Slots[Index].Controller = Override.Reference; }
	else if (Field == TEXT("isDefault")) { Slots[Index].bDefault = Override.Value != 0; }
	else { Slots[Index].Type = Override.Value; }
	return true;
}
