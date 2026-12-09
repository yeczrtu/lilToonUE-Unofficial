#pragma once
#include "UnityYamlPrimitives.h"

inline int32 UnityYamlRecordDepth(const FString& Line)
{
	int32 N = 0;
	while (N < Line.Len() && Line[N] == TEXT(' ')) { ++N; }
	return N;
}

/** Views keep nested arrays separate; property names in a child never shadow a parent. */
struct FUnityYamlRecord
{
	TSharedPtr<TArray<FString>> Lines;
	int32 Begin = 0, End = 0, Level = 2;
	bool bItem = false;

	FString Text(int32 Index) const
	{
		FString Result = (*Lines)[Index].TrimStartAndEnd();
		if (Index == Begin && bItem && Result.StartsWith(TEXT("- "))) { Result.RightChopInline(2); }
		return Result;
	}
	int32 LevelAt(int32 Index) const { return UnityYamlRecordDepth((*Lines)[Index]) + (bItem && Index == Begin ? 2 : 0); }
	int32 Find(const TCHAR* Key) const
	{
		const FString Prefix = FString(Key) + TEXT(":");
		for (int32 I = Begin; I < End; ++I)
		{
			if (LevelAt(I) == Level && Text(I).StartsWith(Prefix)) { return I; }
		}
		return INDEX_NONE;
	}
	FString Get(const TCHAR* Key, const FString& Default = FString()) const
	{
		const int32 I = Find(Key);
		return I == INDEX_NONE ? Default : StripUnityYamlScalar(Text(I).Mid(FCString::Strlen(Key) + 1).TrimStartAndEnd());
	}
	float Float(const TCHAR* Key, float Default = 0) const { return ParseFloatValue(Get(Key), Default); }
	int32 Int(const TCHAR* Key, int32 Default = 0) const { return static_cast<int32>(ParseInt64Value(Get(Key), Default)); }
	bool Bool(const TCHAR* Key, bool Default = false) const { return Int(Key, Default ? 1 : 0) != 0; }
	FUnityYamlRecord Child(const TCHAR* Key) const
	{
		const int32 Field = Find(Key);
		if (Field == INDEX_NONE) { return {Lines, End, End, Level + 2, false}; }
		int32 Stop = Field + 1;
		while (Stop < End && (Text(Stop).IsEmpty() || UnityYamlRecordDepth((*Lines)[Stop]) > Level)) { ++Stop; }
		return {Lines, Field + 1, Stop, Level + 2, false};
	}
	TArray<FUnityYamlRecord> Array(const TCHAR* Key) const
	{
		TArray<FUnityYamlRecord> Result;
		const int32 Field = Find(Key);
		if (Field == INDEX_NONE) { return Result; }
		int32 I = Field + 1;
		while (I < End && Text(I).IsEmpty()) { ++I; }
		if (I >= End || !Text(I).StartsWith(TEXT("-"))) { return Result; }
		const int32 ItemLevel = UnityYamlRecordDepth((*Lines)[I]);
		if (ItemLevel < Level) { return Result; }
		while (I < End && UnityYamlRecordDepth((*Lines)[I]) == ItemLevel && (*Lines)[I].TrimStartAndEnd().StartsWith(TEXT("-")))
		{
			int32 Stop = I + 1;
			while (Stop < End && (Text(Stop).IsEmpty() || UnityYamlRecordDepth((*Lines)[Stop]) > ItemLevel)) { ++Stop; }
			Result.Add({Lines, I, Stop, ItemLevel + 2, true});
			I = Stop;
		}
		return Result;
	}
};
