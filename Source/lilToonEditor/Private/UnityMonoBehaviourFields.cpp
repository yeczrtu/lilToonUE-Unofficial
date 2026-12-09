#include "UnityMonoBehaviourFields.h"

#include "UnityYamlPrimitives.h"

namespace
{
int32 IndentOf(const FString& Line)
{
	int32 Count = 0;
	while (Count < Line.Len() && Line[Count] == TEXT(' ')) { ++Count; }
	return Count;
}

FString DataPath(const FString& Base, int32 Index)
{
	return FString::Printf(TEXT("%s.Array.data[%d]"), *Base, Index);
}

FString Unquote(FString Text)
{
	Text.TrimStartAndEndInline();
	if (Text.Len() >= 2 && ((Text.StartsWith(TEXT("'")) && Text.EndsWith(TEXT("'"))) || (Text.StartsWith(TEXT("\"")) && Text.EndsWith(TEXT("\"")))))
	{
		const bool bSingle = Text[0] == TEXT('\'');
		Text = Text.Mid(1, Text.Len() - 2);
		if (bSingle) { Text.ReplaceInline(TEXT("''"), TEXT("'")); }
	}
	return Text;
}

/** Splits "key: value" (or "key:") outside flow collections and quotes. */
bool SplitKey(const FString& Text, FString& OutKey, FString& OutValue)
{
	for (int32 I = 0; I < Text.Len(); ++I)
	{
		const TCHAR C = Text[I];
		if (C == TEXT('{') || C == TEXT('[') || C == TEXT('"') || C == TEXT('\'')) { return false; }
		if (C == TEXT(':') && (I + 1 == Text.Len() || Text[I + 1] == TEXT(' ')))
		{
			OutKey = Text.Left(I).TrimEnd();
			OutValue = Text.Mid(I + 1).TrimStartAndEnd();
			return !OutKey.IsEmpty();
		}
	}
	return false;
}

/** Splits a flow collection body at top-level commas. */
TArray<FString> SplitFlow(const FString& Body)
{
	TArray<FString> Items;
	int32 Depth = 0, Start = 0;
	for (int32 I = 0; I <= Body.Len(); ++I)
	{
		const TCHAR C = I < Body.Len() ? Body[I] : TEXT(',');
		if (C == TEXT('{') || C == TEXT('[')) { ++Depth; }
		else if (C == TEXT('}') || C == TEXT(']')) { --Depth; }
		else if (C == TEXT(',') && Depth == 0)
		{
			FString Item = Body.Mid(Start, I - Start).TrimStartAndEnd();
			if (!Item.IsEmpty()) { Items.Add(MoveTemp(Item)); }
			Start = I + 1;
		}
	}
	return Items;
}

int32 FlowDepth(const FString& Line)
{
	int32 Depth = 0;
	bool bQuoted = false;
	for (const TCHAR C : Line)
	{
		if (C == TEXT('"') || C == TEXT('\'')) { bQuoted = !bQuoted; }
		else if (!bQuoted && (C == TEXT('{') || C == TEXT('['))) { ++Depth; }
		else if (!bQuoted && (C == TEXT('}') || C == TEXT(']'))) { --Depth; }
	}
	return Depth;
}

/** Unity wraps long flow mappings such as object references onto continuation lines. */
void JoinFlowLines(TArray<FString>& Lines)
{
	for (int32 I = 0; I < Lines.Num(); ++I)
	{
		int32 Depth = FlowDepth(Lines[I]);
		while (Depth > 0 && I + 1 < Lines.Num())
		{
			Depth += FlowDepth(Lines[I + 1]);
			Lines[I] += TEXT(" ") + Lines[I + 1].TrimStartAndEnd();
			Lines.RemoveAt(I + 1);
		}
	}
}

bool IsBlank(const FString& Line)
{
	const FString Text = Line.TrimStartAndEnd();
	return Text.IsEmpty() || Text.StartsWith(TEXT("#"));
}

struct FFlattener
{
	TArray<FString>& Lines;
	const FString& OwnerGuid;
	FUnitySerializedFieldMap& Out;

	void AddValue(const FString& Path, const FString& RawValue)
	{
		const FString Value = RawValue.TrimStartAndEnd();
		if (Value.StartsWith(TEXT("{")))
		{
			if (Value.Contains(TEXT("fileID:")))
			{
				FUnityObjectRefLite Reference = ParseUnityObjectRef(Value);
				if (Reference.FileId != 0 && Reference.Guid.IsEmpty()) { Reference.Guid = OwnerGuid; }
				Out.References.Add(Path, Reference);
				return;
			}
			FString Body = Value.Mid(1);
			Body.RemoveFromEnd(TEXT("}"));
			for (const FString& Pair : SplitFlow(Body))
			{
				FString Key, Inner;
				if (SplitKey(Pair, Key, Inner)) { AddValue(Path + TEXT(".") + Key, Inner); }
			}
			return;
		}
		if (Value.StartsWith(TEXT("[")))
		{
			FString Body = Value.Mid(1);
			Body.RemoveFromEnd(TEXT("]"));
			const TArray<FString> Items = SplitFlow(Body);
			for (int32 Index = 0; Index < Items.Num(); ++Index) { AddValue(DataPath(Path, Index), Items[Index]); }
			Out.Values.Add(Path + TEXT(".Array.size"), FString::FromInt(Items.Num()));
			return;
		}
		Out.Values.Add(Path, Unquote(Value));
	}

	/** Lines in [Begin, End) at exactly Level are keys of one mapping. */
	void ParseMapping(int32 Begin, int32 End, int32 Level, const FString& Prefix)
	{
		int32 I = Begin;
		while (I < End)
		{
			if (IsBlank(Lines[I])) { ++I; continue; }
			const int32 LineLevel = IndentOf(Lines[I]);
			if (LineLevel < Level) { break; }
			const FString Text = Lines[I].TrimStartAndEnd();
			FString Key, Value;
			if (LineLevel > Level || Text.StartsWith(TEXT("-")) || !SplitKey(Text, Key, Value)) { ++I; continue; }
			const FString Path = Prefix + Key;
			if (!Value.IsEmpty())
			{
				AddValue(Path, Value);
				++I;
				continue;
			}
			int32 Next = I + 1;
			while (Next < End && IsBlank(Lines[Next])) { ++Next; }
			const FString NextText = Next < End ? Lines[Next].TrimStartAndEnd() : FString();
			if (Next < End && IndentOf(Lines[Next]) >= Level && (NextText == TEXT("-") || NextText.StartsWith(TEXT("- "))))
			{
				// Unity writes block sequences at the key's own indentation.
				I = ParseSequence(Next, End, IndentOf(Lines[Next]), Path);
			}
			else if (Next < End && IndentOf(Lines[Next]) > Level)
			{
				int32 Stop = Next;
				while (Stop < End && (IsBlank(Lines[Stop]) || IndentOf(Lines[Stop]) > Level)) { ++Stop; }
				ParseMapping(Next, Stop, IndentOf(Lines[Next]), Path + TEXT("."));
				I = Stop;
			}
			else
			{
				Out.Values.Add(Path, FString());
				++I;
			}
		}
	}

	int32 ParseSequence(int32 Begin, int32 End, int32 ItemLevel, const FString& Path)
	{
		int32 I = Begin, Count = 0;
		while (I < End)
		{
			if (IsBlank(Lines[I])) { ++I; continue; }
			const FString Text = Lines[I].TrimStartAndEnd();
			if (IndentOf(Lines[I]) != ItemLevel || !(Text == TEXT("-") || Text.StartsWith(TEXT("- ")))) { break; }
			int32 Stop = I + 1;
			while (Stop < End && (IsBlank(Lines[Stop]) || IndentOf(Lines[Stop]) > ItemLevel)) { ++Stop; }
			const FString Element = DataPath(Path, Count++);
			const FString Item = Text.Mid(1).TrimStart();
			FString Key, Value;
			if (!Item.IsEmpty() && SplitKey(Item, Key, Value))
			{
				// "- key: value" opens a mapping whose keys align two columns right of the dash.
				Lines[I] = FString::ChrN(ItemLevel + 2, TEXT(' ')) + Item;
				ParseMapping(I, Stop, ItemLevel + 2, Element + TEXT("."));
			}
			else if (Item.IsEmpty() && Stop > I + 1)
			{
				int32 First = I + 1;
				while (First < Stop && IsBlank(Lines[First])) { ++First; }
				if (First < Stop) { ParseMapping(First, Stop, IndentOf(Lines[First]), Element + TEXT(".")); }
			}
			else
			{
				AddValue(Element, Item);
			}
			I = Stop;
		}
		Out.Values.Add(Path + TEXT(".Array.size"), FString::FromInt(Count));
		return I;
	}
};

float ParseCurveFloat(const FString* Text, float Default)
{
	if (!Text) { return Default; }
	const FString Value = Text->TrimStartAndEnd();
	// Stepped tangents are serialized as Infinity, which the finite-only parser rejects.
	if (Value == TEXT("Infinity") || Value == TEXT("+Infinity")) { return std::numeric_limits<float>::infinity(); }
	if (Value == TEXT("-Infinity")) { return -std::numeric_limits<float>::infinity(); }
	return ParseFloatValue(Value, Default);
}

bool SameReference(const FUnityObjectRefLite& Left, const FUnityObjectRefLite& Right)
{
	return Left.FileId == Right.FileId && Left.Guid.Equals(Right.Guid, ESearchCase::IgnoreCase);
}
}

float FUnitySerializedFieldMap::GetFloat(const FString& Path, float Default) const
{
	const FString* Value = Values.Find(Path);
	return Value ? ParseFloatValue(*Value, Default) : Default;
}

int64 FUnitySerializedFieldMap::GetInt(const FString& Path, int64 Default) const
{
	const FString* Value = Values.Find(Path);
	return Value ? ParseInt64Value(*Value, Default) : Default;
}

FVector FUnitySerializedFieldMap::GetVector(const FString& Path, const FVector& Default) const
{
	return FVector(GetFloat(Path + TEXT(".x"), Default.X), GetFloat(Path + TEXT(".y"), Default.Y), GetFloat(Path + TEXT(".z"), Default.Z));
}

FVector4 FUnitySerializedFieldMap::GetQuaternion(const FString& Path, const FVector4& Default) const
{
	return FVector4(GetFloat(Path + TEXT(".x"), Default.X), GetFloat(Path + TEXT(".y"), Default.Y),
		GetFloat(Path + TEXT(".z"), Default.Z), GetFloat(Path + TEXT(".w"), Default.W));
}

FUnityObjectRefLite FUnitySerializedFieldMap::GetReference(const FString& Path) const
{
	const FUnityObjectRefLite* Reference = References.Find(Path);
	return Reference ? *Reference : FUnityObjectRefLite();
}

int32 FUnitySerializedFieldMap::GetArraySize(const FString& Path) const
{
	if (const FString* Size = Values.Find(Path + TEXT(".Array.size")))
	{
		return static_cast<int32>(FMath::Clamp<int64>(ParseInt64Value(*Size, 0), 0, MAX_int32));
	}
	const FString Prefix = Path + TEXT(".Array.data[");
	int32 Count = 0;
	auto Visit = [&](const FString& Key)
	{
		if (Key.StartsWith(Prefix, ESearchCase::CaseSensitive)) { Count = FMath::Max(Count, FCString::Atoi(*Key.Mid(Prefix.Len())) + 1); }
	};
	for (const TPair<FString, FString>& Pair : Values) { Visit(Pair.Key); }
	for (const TPair<FString, FUnityObjectRefLite>& Pair : References) { Visit(Pair.Key); }
	return Count;
}

TArray<FUnityObjectRefLite> FUnitySerializedFieldMap::GetReferenceArray(const FString& Path) const
{
	TArray<FUnityObjectRefLite> Result;
	const int32 Count = GetArraySize(Path);
	for (int32 Index = 0; Index < Count; ++Index) { Result.Add(GetReference(DataPath(Path, Index))); }
	return Result;
}

bool FUnitySerializedFieldMap::GetCurve(const FString& Path, FlilToonUnityCurve& OutCurve) const
{
	const FString KeysPath = Path + TEXT(".m_Curve");
	if (!Values.Contains(KeysPath + TEXT(".Array.size")) && !Values.Contains(Path + TEXT(".m_PreInfinity"))) { return false; }
	OutCurve = FlilToonUnityCurve();
	const int32 Count = GetArraySize(KeysPath);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FString Key = DataPath(KeysPath, Index) + TEXT(".");
		FlilToonUnityCurveKey& Out = OutCurve.Keys.AddDefaulted_GetRef();
		Out.Time = ParseCurveFloat(Values.Find(Key + TEXT("time")), 0.f);
		Out.Value = ParseCurveFloat(Values.Find(Key + TEXT("value")), 0.f);
		Out.InSlope = ParseCurveFloat(Values.Find(Key + TEXT("inSlope")), 0.f);
		Out.OutSlope = ParseCurveFloat(Values.Find(Key + TEXT("outSlope")), 0.f);
		Out.InWeight = ParseCurveFloat(Values.Find(Key + TEXT("inWeight")), 1.f / 3.f);
		Out.OutWeight = ParseCurveFloat(Values.Find(Key + TEXT("outWeight")), 1.f / 3.f);
		Out.WeightedMode = static_cast<int32>(GetInt(Key + TEXT("weightedMode"), 0));
		if (!FMath::IsFinite(Out.Time) || !FMath::IsFinite(Out.Value)) { return false; }
	}
	OutCurve.PreInfinity = static_cast<int32>(GetInt(Path + TEXT(".m_PreInfinity"), 2));
	OutCurve.PostInfinity = static_cast<int32>(GetInt(Path + TEXT(".m_PostInfinity"), 2));
	return true;
}

void FUnitySerializedFieldMap::ExportRaw(TMap<FString, FString>& OutValues, TMap<FString, FString>& OutReferences) const
{
	OutValues = Values;
	OutReferences.Reset();
	for (const TPair<FString, FUnityObjectRefLite>& Pair : References)
	{
		OutReferences.Add(Pair.Key, FString::Printf(TEXT("%s:%lld"), *Pair.Value.Guid, Pair.Value.FileId));
	}
}

void FUnitySerializedFieldMap::ForEachReference(TFunctionRef<void(FUnityObjectRefLite&)> Visitor)
{
	for (TPair<FString, FUnityObjectRefLite>& Pair : References) { Visitor(Pair.Value); }
}

bool FUnitySerializedFieldMap::Equals(const FUnitySerializedFieldMap& Other) const
{
	if (!Values.OrderIndependentCompareEqual(Other.Values) || References.Num() != Other.References.Num()) { return false; }
	for (const TPair<FString, FUnityObjectRefLite>& Pair : References)
	{
		const FUnityObjectRefLite* Match = Other.References.Find(Pair.Key);
		if (!Match || !SameReference(Pair.Value, *Match)) { return false; }
	}
	return true;
}

FUnitySerializedFieldMap FlattenUnityMonoBehaviourFields(const FString& Block, const FString& OwnerGuid)
{
	FUnitySerializedFieldMap Result;
	TArray<FString> Lines;
	Block.ParseIntoArrayLines(Lines, false);
	JoinFlowLines(Lines);
	FoldUnityYamlPlainScalarLines(Lines);
	const int32 Start = Lines.IndexOfByPredicate([](const FString& Line) { return Line.StartsWith(TEXT("MonoBehaviour:")); });
	if (Start == INDEX_NONE) { return Result; }
	FFlattener Flattener{Lines, OwnerGuid, Result};
	Flattener.ParseMapping(Start + 1, Lines.Num(), 2, FString());
	return Result;
}

bool ApplyUnitySerializedFieldOverride(FUnitySerializedFieldMap& Fields, const FString& PropertyPath,
	const FString& Value, const FUnityObjectRefLite& Reference)
{
	const FString SizeSuffix = TEXT(".Array.size");
	if (PropertyPath.EndsWith(SizeSuffix, ESearchCase::CaseSensitive))
	{
		const int64 NewSize = ParseInt64Value(Value, -1);
		if (NewSize < 0 || NewSize > 65535) { return false; }
		const FString Base = PropertyPath.LeftChop(SizeSuffix.Len());
		const int32 OldSize = Fields.GetArraySize(Base);
		const FString DataPrefix = Base + TEXT(".Array.data[");
		auto ElementIndex = [&DataPrefix](const FString& Key)
		{
			return Key.StartsWith(DataPrefix, ESearchCase::CaseSensitive) ? FCString::Atoi(*Key.Mid(DataPrefix.Len())) : INDEX_NONE;
		};
		if (NewSize < OldSize)
		{
			for (auto It = Fields.Values.CreateIterator(); It; ++It) { if (ElementIndex(It.Key()) >= NewSize) { It.RemoveCurrent(); } }
			for (auto It = Fields.References.CreateIterator(); It; ++It) { if (ElementIndex(It.Key()) >= NewSize) { It.RemoveCurrent(); } }
		}
		// Grown elements get no entries: when Unity loads a size-only growth the new
		// elements hold default values (0, empty, null), not copies of the last one
		// (measured in Unity 2022.3).
		Fields.Values.Add(PropertyPath, FString::FromInt(static_cast<int32>(NewSize)));
		return true;
	}
	if (Fields.References.Contains(PropertyPath) || Reference.FileId != 0)
	{
		Fields.Values.Remove(PropertyPath);
		Fields.References.Add(PropertyPath, Reference);
		return true;
	}
	Fields.Values.Add(PropertyPath, Value);
	return true;
}
