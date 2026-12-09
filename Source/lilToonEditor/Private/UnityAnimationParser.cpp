#include "UnityAnimationParser.h"

#include "UnityAnimationCurves.h"
#include "UnityCompressedRotationCurve.h"
#include "UnityPackageArchiveReader.h"
#include "UnityYamlPrimitives.h"
#include "Algo/Find.h"
#include "Misc/Paths.h"
#include <limits>

namespace
{
using FYamlLines = TConstArrayView<FStringView>;

int32 Indent(FStringView Line)
{
	int32 Count = 0;
	while (Count < Line.Len() && Line[Count] == TEXT(' ')) { ++Count; }
	return Count;
}

bool IsHumanoidAttribute(const FString& Attribute)
{
	for (const TCHAR* Prefix : {TEXT("RootT."), TEXT("RootQ."), TEXT("MotionT."), TEXT("MotionQ."),
		TEXT("LeftHand."), TEXT("RightHand."), TEXT("LeftHandT."), TEXT("RightHandT."),
		TEXT("LeftHandQ."), TEXT("RightHandQ."), TEXT("LeftFootT."), TEXT("RightFootT."),
		TEXT("LeftFootQ."), TEXT("RightFootQ.")})
	{
		if (Attribute.StartsWith(Prefix)) { return true; }
	}
	if (Attribute == TEXT("Jaw Close") || Attribute.Contains(TEXT("TDOF"))) { return true; }
	for (const TCHAR* Suffix : {TEXT(" Front-Back"), TEXT(" Left-Right"), TEXT(" Down-Up"),
		TEXT(" In-Out"), TEXT(" Stretch"), TEXT(" Up-Down")})
	{
		if (Attribute.EndsWith(Suffix)) { return true; }
	}
	return false;
}

bool ReadNumber(FStringView Text, float& Value, bool bSlope = false)
{
	const FStringView Scalar = Text.TrimStartAndEnd();
	if (bSlope && (Scalar.Equals(TEXT("Infinity"), ESearchCase::IgnoreCase) ||
		Scalar.Equals(TEXT(".inf"), ESearchCase::IgnoreCase) ||
		Scalar.Equals(TEXT("-Infinity"), ESearchCase::IgnoreCase) ||
		Scalar.Equals(TEXT("-.inf"), ESearchCase::IgnoreCase)))
	{
		Value = std::numeric_limits<float>::infinity();
		return true;
	}
	return TryParseUnityFloat(Scalar, Value) && FMath::IsFinite(Value);
}

FString CanonicalTransformAttribute(FString Attribute)
{
	for (const TCHAR* Prefix : {TEXT("m_LocalEulerAngles."), TEXT("localEulerAnglesBaked.")})
	{
		if (Attribute.StartsWith(Prefix)) { return TEXT("localEulerAnglesRaw.") + Attribute.Right(1); }
	}
	return Attribute;
}

bool IsTransformAttribute(const FString& Attribute)
{
	return Attribute.StartsWith(TEXT("m_LocalPosition.")) || Attribute.StartsWith(TEXT("m_LocalRotation.")) ||
		Attribute.StartsWith(TEXT("m_LocalScale.")) || Attribute.StartsWith(TEXT("localEulerAnglesRaw."));
}

// GetUnityScalarKey(TEXT("- ") + Text) for a trimmed line.
FStringView GetScalarKey(FStringView Text)
{
	int32 Colon = INDEX_NONE;
	return Text.FindChar(TEXT(':'), Colon) ? Text.Left(Colon).TrimStartAndEnd() : FStringView();
}

// A curve record line without its "- " marker. The view is valid until the next call with the same Joined.
FStringView ReadRecordLine(FYamlLines Lines, int32& Index, int32 End, FString& Joined)
{
	FStringView Text = Lines[Index].TrimStartAndEnd();
	if (Text.StartsWith(TEXT("- "))) { Text.RightChopInline(2); }
	// Unity wraps long flow maps (especially quaternion tangents) onto the
	// following line. Read the whole map before selecting its component.
	int32 Brace = INDEX_NONE;
	if (Text.FindChar(TEXT('{'), Brace) && !Text.FindChar(TEXT('}'), Brace))
	{
		Joined = FString(Text);
		while (Index + 1 < End && !Joined.Contains(TEXT("}"))) { Joined += TEXT(" "); Joined += Lines[++Index].TrimStartAndEnd(); }
		Text = Joined;
	}
	return Text;
}

struct FKeyField
{
	FStringView Name;
	float FUnityAnimationCurveKey::* Member;
};

const FKeyField KeyFields[] = {
	{TEXTVIEW("value"), &FUnityAnimationCurveKey::Value},
	{TEXTVIEW("inSlope"), &FUnityAnimationCurveKey::InSlope},
	{TEXTVIEW("outSlope"), &FUnityAnimationCurveKey::OutSlope},
	{TEXTVIEW("inWeight"), &FUnityAnimationCurveKey::InWeight},
	{TEXTVIEW("outWeight"), &FUnityAnimationCurveKey::OutWeight}};

// Reads a curve record once for every component in Axes ("xyz" or "xyzw", one curve each);
// with no Axes, Curves holds the record's single scalar curve.
void ReadScalarCurves(FYamlLines Lines, int32 Begin, int32 End, FStringView Axes, bool bEditor,
	TArrayView<FUnityAnimationMorphCurveData> Curves)
{
	check(Curves.Num() == FMath::Max(Axes.Len(), 1));
	TArray<FUnityAnimationCurveKey, TInlineAllocator<4>> Keys;
	Keys.SetNum(Curves.Num());
	for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.bFromEditorCurve = bEditor; }
	bool bKey = false;
	auto Commit = [&]()
	{
		for (int32 Axis = 0; Axis < Curves.Num(); ++Axis)
		{
			if (bKey) { Curves[Axis].Keys.Add(Keys[Axis]); }
			Keys[Axis] = {};
		}
		bKey = false;
	};
	FString Joined;
	for (int32 Index = Begin; Index < End; ++Index)
	{
		const FStringView Text = ReadRecordLine(Lines, Index, End, Joined);
		FStringView Value;
		if (ExtractInlineValue(Text, TEXT("time"), Value))
		{
			Commit(); bKey = true;
			for (int32 Axis = 0; Axis < Curves.Num(); ++Axis) { Curves[Axis].bValid &= ReadNumber(Value, Keys[Axis].Time); }
			continue;
		}
		// Same as Text.StartsWith(Name + TEXT(":")) for each field name.
		const FKeyField* Field = Algo::FindByPredicate(KeyFields, [Text](const FKeyField& Candidate)
		{
			return Text.Len() > Candidate.Name.Len() && Text[Candidate.Name.Len()] == TEXT(':') && Text.StartsWith(Candidate.Name, ESearchCase::IgnoreCase);
		});
		if (Field)
		{
			if (!bKey) { for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.bValid = false; } continue; }
			const bool bSlope = Field->Name.EndsWith(TEXT("Slope"));
			for (int32 Axis = 0; Axis < Curves.Num(); ++Axis)
			{
				FStringView AxisValue;
				if (Axes.IsEmpty()) { ExtractInlineValue(Text, Field->Name, AxisValue); }
				else if (!ExtractInlineMapValue(Text, Axes.Mid(Axis, 1), AxisValue)) { Curves[Axis].bValid = false; continue; }
				Curves[Axis].bValid &= ReadNumber(AxisValue, Keys[Axis].*Field->Member, bSlope);
			}
		}
		else if (ExtractInlineValue(Text, TEXT("weightedMode"), Value))
		{
			const int32 WeightedMode = static_cast<int32>(ParseInt64Value(Value));
			for (FUnityAnimationCurveKey& Key : Keys) { Key.WeightedMode = WeightedMode; }
		}
		else if (ExtractInlineValue(Text, TEXT("m_PreInfinity"), Value))
		{
			const int32 PreInfinity = static_cast<int32>(ParseInt64Value(Value, 2));
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.PreInfinity = PreInfinity; }
		}
		else if (ExtractInlineValue(Text, TEXT("m_PostInfinity"), Value))
		{
			const int32 PostInfinity = static_cast<int32>(ParseInt64Value(Value, 2));
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.PostInfinity = PostInfinity; }
		}
		else if (ExtractInlineValue(Text, TEXT("m_RotationOrder"), Value))
		{
			const int32 RotationOrder = static_cast<int32>(ParseInt64Value(Value, 4));
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.RotationOrder = RotationOrder; }
		}
		else if (ExtractInlineValue(Text, TEXT("attribute"), Value))
		{
			const FString Attribute = StripUnityYamlScalar(FString(Value));
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.Attribute = Attribute; }
		}
		else if (ExtractInlineValue(Text, TEXT("path"), Value))
		{
			const FString Path = StripUnityYamlScalar(FString(Value));
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.Path = Path; }
		}
		else if (ExtractInlineValue(Text, TEXT("classID"), Value))
		{
			const int32 ClassId = static_cast<int32>(ParseInt64Value(Value));
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.ClassId = ClassId; }
		}
		else if (Text.StartsWith(TEXT("script:")))
		{
			const FUnityObjectRefLite Script = ParseUnityObjectRef(Text);
			for (FUnityAnimationMorphCurveData& Curve : Curves) { Curve.Script = Script; }
		}
	}
	Commit();
	for (FUnityAnimationMorphCurveData& Curve : Curves)
	{
		Curve.bValid &= Curve.PreInfinity >= 0 && Curve.PreInfinity <= 2 && Curve.PostInfinity >= 0 && Curve.PostInfinity <= 2;
		Curve.Keys.StableSort([](const auto& A, const auto& B) { return A.Time < B.Time; });
		for (int32 Index = 0; Index < Curve.Keys.Num(); ++Index)
		{
			const auto& K = Curve.Keys[Index];
			Curve.bValid &= K.WeightedMode >= 0 && K.WeightedMode <= 3 &&
				(!(K.WeightedMode & 1) || (K.InWeight >= 0 && K.InWeight <= 1)) &&
				(!(K.WeightedMode & 2) || (K.OutWeight >= 0 && K.OutWeight <= 1));
			if (Index > 0 && K.Time == Curve.Keys[Index - 1].Time) { Curve.bValid = false; }
		}
	}
}

FUnityAnimationObjectCurveData ReadObjectCurve(FYamlLines Lines, int32 Begin, int32 End)
{
	FUnityAnimationObjectCurveData Curve;
	FUnityAnimationObjectKey Key;
	bool bKey = false;
	FString Joined;
	for (int32 Index = Begin; Index < End; ++Index)
	{
		const FStringView Text = ReadRecordLine(Lines, Index, End, Joined);
		FStringView Value;
		if (ExtractInlineValue(Text, TEXT("time"), Value))
		{
			if (bKey) { Curve.Keys.Add(Key); }
			Key = {}; bKey = true; Curve.bValid &= ReadNumber(Value, Key.Time);
		}
		else if (Text.StartsWith(TEXT("value:"))) { if (!bKey) { Curve.bValid = false; } Key.Value = ParseUnityObjectRef(Text); }
		else if (ExtractInlineValue(Text, TEXT("attribute"), Value)) { Curve.Attribute = StripUnityYamlScalar(FString(Value)); }
		else if (ExtractInlineValue(Text, TEXT("path"), Value)) { Curve.Path = StripUnityYamlScalar(FString(Value)); }
		else if (ExtractInlineValue(Text, TEXT("classID"), Value)) { Curve.ClassId = static_cast<int32>(ParseInt64Value(Value)); }
		else if (Text.StartsWith(TEXT("script:"))) { Curve.Script = ParseUnityObjectRef(Text); }
	}
	if (bKey) { Curve.Keys.Add(Key); }
	Curve.Keys.StableSort([](const auto& A, const auto& B) { return A.Time < B.Time; });
	for (int32 Index = 1; Index < Curve.Keys.Num(); ++Index)
	{
		if (Curve.Keys[Index].Time == Curve.Keys[Index - 1].Time) { Curve.bValid = false; }
	}
	return Curve;
}

void ParseBlock(TArray<FUnityAnimationClipData>& Clips, FUnityPackageFileEntry& Entry, FStringView Block)
{
	FUnityAnimationClipData Clip;
	Clip.Source = &Entry;
	Clip.FileId = ParseUnityBlockFileId(Block);
	Clip.Name = FPaths::GetBaseFilename(Entry.UnityPath);
	// Lines view Block, or FoldedLines for folded plain scalars.
	TArray<FStringView> Lines;
	TArray<FString> FoldedLines;
	SplitUnityYamlLines(Block, Lines);
	FoldUnityYamlPlainScalarLines(Lines, FoldedLines);
	TMap<FString, FUnityAnimationMorphCurveData> Curves;
	TSet<FString> InvalidCompressedRotationPaths;
	bool bUnknownCompressedRotationPath = false;
	int32 RemainingCompressedKeys = 1000000;
	float StopTime = 0.0f;
	bool bStopTime = false;
	auto ReadSetting = [&](const FString& Name, FStringView Text, float& Destination)
	{
		if (ReadNumber(Text, Destination)) { return true; }
		Clip.bHasUnsupportedSerializedData = true;
		Clip.ParseWarnings.Add(TEXT("Invalid clip setting: ") + Name + TEXT(" = ") + FString(Text));
		return false;
	};
	auto IsBlockedEditorRotation = [&](const FUnityAnimationMorphCurveData& Curve)
	{
		return Curve.bFromEditorCurve && Curve.ClassId == 4 && !Curve.Script.IsValid() &&
			(Curve.Attribute.StartsWith(TEXT("m_LocalRotation.")) || Curve.Attribute.StartsWith(TEXT("localEulerAnglesRaw."))) &&
			(bUnknownCompressedRotationPath || InvalidCompressedRotationPaths.Contains(Curve.Path));
	};
	auto RejectCompressedRotation = [&](const FString& Path, const FString& Error, bool bHasPath)
	{
		Clip.bHasUnsupportedSerializedData = true;
		Clip.ParseWarnings.Add(FString::Printf(TEXT("Compressed rotation '%s': %s"), bHasPath ? *Path : TEXT("<unknown>"), *Error));
		if (bHasPath) { InvalidCompressedRotationPaths.Add(Path); }
		else { bUnknownCompressedRotationPath = true; }
		// An editor duplicate is not evidence of the runtime pose of a broken record.
		for (auto It = Curves.CreateIterator(); It; ++It)
		{
			if (IsBlockedEditorRotation(It.Value())) { It.RemoveCurrent(); }
		}
	};
	// Components of the runtime curve record behind each binding (absent: editor or compressed curve).
	TMap<FString, int32> RuntimeComponents;
	auto Store = [&](FUnityAnimationMorphCurveData Curve, int32 Components = 0)
	{
		if (Curve.Keys.IsEmpty()) { return false; }
		// Clip playback (SampleAnimation, legacy Animation, Animator) holds the first/last key outside a
		// curve's keys. m_PreInfinity/m_PostInfinity only affect AnimationCurve.Evaluate.
		Curve.PreInfinity = Curve.PostInfinity = 2;
		Curve.Attribute = CanonicalTransformAttribute(Curve.Attribute);
		if (IsBlockedEditorRotation(Curve)) { return false; }
		const FString Binding = MakeUnityAnimationBindingKey(Curve);
		if (auto* Existing = Curves.Find(Binding))
		{
			// Runtime bindings are authoritative; editor curves fill absent bindings.
			if (Curve.bFromEditorCurve || !Existing->bFromEditorCurve) { return false; }
		}
		if (Components > 0 && !Curve.bFromEditorCurve) { RuntimeComponents.Add(Binding, Components); }
		Curves.Add(Binding, MoveTemp(Curve));
		return true;
	};
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FStringView Text = Lines[Index].TrimStartAndEnd();
		const int32 Depth = Indent(Lines[Index]);
		// Unhandled editor-only arrays can contain records at the same indentation
		// as clip fields. Their serializedVersion belongs to the record, not the clip.
		if (Depth == 2 && Text.StartsWith(TEXT("- "))) { continue; }
		FStringView Value;
		if (Depth == 2 && ExtractInlineValue(Text, TEXT("m_Name"), Value)) { Clip.Name = StripUnityYamlScalar(FString(Value)); }
		else if (Depth == 2 && ExtractInlineValue(Text, TEXT("serializedVersion"), Value)) { Clip.SerializedVersion = static_cast<int32>(ParseInt64Value(Value)); }
		else if (Depth == 2 && Text.StartsWith(TEXT("m_UseHighQualityCurve:"))) { Clip.bUseHighQualityCurve = ParseUnityBoolValue(Text, TEXT("m_UseHighQualityCurve"), true); }
		else if (Depth == 2 && ExtractInlineValue(Text, TEXT("m_SampleRate"), Value))
		{
			if (!ReadNumber(Value, Clip.SampleRate) || Clip.SampleRate <= 0 || Clip.SampleRate > 1000)
			{
				Clip.SampleRate = 60; Clip.bHasUnsupportedSerializedData = true; Clip.ParseWarnings.Add(TEXT("Invalid sample rate"));
			}
		}
		else if (Depth == 4 && ExtractInlineValue(Text, TEXT("m_StartTime"), Value)) { ReadSetting(TEXT("m_StartTime"), Value, Clip.StartTime); }
		else if (Depth == 4 && ExtractInlineValue(Text, TEXT("m_StopTime"), Value)) { bStopTime = ReadSetting(TEXT("m_StopTime"), Value, StopTime); }
		else if (Depth == 4 && ExtractInlineValue(Text, TEXT("m_OrientationOffsetY"), Value)) { ReadSetting(TEXT("m_OrientationOffsetY"), Value, Clip.OrientationOffsetY); }
		else if (Depth == 4 && ExtractInlineValue(Text, TEXT("m_Level"), Value)) { ReadSetting(TEXT("m_Level"), Value, Clip.Level); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_LoopTime:"))) { Clip.bLoopTime = ParseUnityBoolValue(Text, TEXT("m_LoopTime"), false); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_LoopBlend:"))) { Clip.bLoopBlend = ParseUnityBoolValue(Text, TEXT("m_LoopBlend"), false); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_LoopBlendOrientation:"))) { Clip.bBakeRootRotation = ParseUnityBoolValue(Text, TEXT("m_LoopBlendOrientation"), true); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_LoopBlendPositionY:"))) { Clip.bBakeRootPositionY = ParseUnityBoolValue(Text, TEXT("m_LoopBlendPositionY"), true); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_LoopBlendPositionXZ:"))) { Clip.bBakeRootPositionXZ = ParseUnityBoolValue(Text, TEXT("m_LoopBlendPositionXZ"), true); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_KeepOriginalOrientation:"))) { Clip.bKeepOriginalOrientation = ParseUnityBoolValue(Text, TEXT("m_KeepOriginalOrientation"), true); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_KeepOriginalPositionY:"))) { Clip.bKeepOriginalPositionY = ParseUnityBoolValue(Text, TEXT("m_KeepOriginalPositionY"), true); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_KeepOriginalPositionXZ:"))) { Clip.bKeepOriginalPositionXZ = ParseUnityBoolValue(Text, TEXT("m_KeepOriginalPositionXZ"), true); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_HeightFromFeet:"))) { Clip.bHeightFromFeet = ParseUnityBoolValue(Text, TEXT("m_HeightFromFeet"), false); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_Mirror:"))) { Clip.bMirror = ParseUnityBoolValue(Text, TEXT("m_Mirror"), false); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_HasAdditiveReferencePose:"))) { Clip.bHasAdditiveReferencePose = ParseUnityBoolValue(Text, TEXT("m_HasAdditiveReferencePose"), false); }
		else if (Depth == 4 && Text.StartsWith(TEXT("m_AdditiveReferencePoseClip:")))
		{
			Clip.AdditiveReferencePoseClip = ParseUnityObjectRef(Text);
			// {fileID: 7400000} without a GUID is this file's clip.
			if (!Clip.AdditiveReferencePoseClip.IsValid() && Clip.AdditiveReferencePoseClip.FileId != 0) { Clip.AdditiveReferencePoseClip.Guid = Entry.UnityGuid; }
		}
		else if (Depth == 4 && ExtractInlineValue(Text, TEXT("m_AdditiveReferencePoseTime"), Value)) { ReadSetting(TEXT("m_AdditiveReferencePoseTime"), Value, Clip.AdditiveReferencePoseTime); }
		else if (Depth == 4 && ExtractInlineValue(Text, TEXT("m_CycleOffset"), Value)) { ReadSetting(TEXT("m_CycleOffset"), Value, Clip.CycleOffset); }
		else if (Depth == 2 && Text.StartsWith(TEXT("m_Events:"))) { Clip.bHasEvents = !Text.EndsWith(TEXT("[]")); }
		if (Depth != 2) { continue; }
		const FStringView Section = GetScalarKey(Text);
		const auto IsSection = [Section](const TCHAR* Name) { return Section.Equals(Name, ESearchCase::IgnoreCase); };
		FString Prefix;
		if (IsSection(TEXT("m_PositionCurves"))) { Prefix = TEXT("m_LocalPosition."); }
		else if (IsSection(TEXT("m_RotationCurves"))) { Prefix = TEXT("m_LocalRotation."); }
		else if (IsSection(TEXT("m_EulerCurves"))) { Prefix = TEXT("localEulerAnglesRaw."); }
		else if (IsSection(TEXT("m_ScaleCurves"))) { Prefix = TEXT("m_LocalScale."); }
		const bool bEditor = IsSection(TEXT("m_EditorCurves"));
		const bool bObjects = IsSection(TEXT("m_PPtrCurves"));
		const bool bCompressed = IsSection(TEXT("m_CompressedRotationCurves"));
		if (Prefix.IsEmpty() && !bEditor && !bObjects && !bCompressed && !IsSection(TEXT("m_FloatCurves"))) { continue; }
		if (bCompressed)
		{
			ExtractInlineValue(Text, Section, Value);
			if (Value.Equals(TEXT("[]"))) { continue; }
			if (!Value.IsEmpty())
			{
				RejectCompressedRotation(FString(), TEXT("Expected a block array of compressed rotation records."), false);
				continue;
			}
		}
		if (Text.EndsWith(TEXT("[]"))) { continue; }
		int32 SectionEnd = Index + 1;
		while (SectionEnd < Lines.Num() && (Indent(Lines[SectionEnd]) > 2 || Lines[SectionEnd].TrimStartAndEnd().StartsWith(TEXT("- ")))) { ++SectionEnd; }
		int32 Records = 0;
		for (int32 Record = Index + 1; Record < SectionEnd;)
		{
			if (Indent(Lines[Record]) != 2 || !Lines[Record].TrimStartAndEnd().StartsWith(TEXT("- ")))
			{
				if (bCompressed) { RejectCompressedRotation(FString(), TEXT("Invalid compressed rotation record indentation."), false); }
				++Record; continue;
			}
			++Records;
			int32 End = Record + 1;
			while (End < SectionEnd && Indent(Lines[End]) > 2) { ++End; }
			if (bCompressed)
			{
				TArray<FString> RecordLines;
				RecordLines.Reserve(End - Record);
				for (int32 Line = Record; Line < End; ++Line) { RecordLines.Emplace(Lines[Line]); }
				FUnityAnimationTransformCurveData Rotation;
				FString Error;
				if (DecodeUnityCompressedRotationCurve(RecordLines, Clip.SerializedVersion, RemainingCompressedKeys, Rotation, Error))
				{
					const int32 KeyCount = Rotation.ComponentCurves.FindChecked(TEXT("m_LocalRotation.x")).Keys.Num();
					RemainingCompressedKeys -= KeyCount;
					for (auto& Component : Rotation.ComponentCurves)
					{
						Clip.bHasDecodedCompressedRotations |= Store(MoveTemp(Component.Value));
					}
				}
				else
				{
					int32 PathCount = 0;
					for (int32 Line = Record; Line < End; ++Line)
					{
						FStringView Field = Lines[Line].TrimStartAndEnd();
						if (Field.StartsWith(TEXT("- "))) { Field.RightChopInline(2); }
						if ((Line == Record || Indent(Lines[Line]) == 4) && Field.StartsWith(TEXT("m_Path:"))) { ++PathCount; }
					}
					RejectCompressedRotation(Rotation.Path, Error, PathCount == 1);
				}
			}
			else if (bObjects) { Clip.ObjectCurves.Add(ReadObjectCurve(Lines, Record, End)); }
			else if (Prefix.IsEmpty())
			{
				FUnityAnimationMorphCurveData Curve;
				ReadScalarCurves(Lines, Record, End, FStringView(), bEditor, MakeArrayView(&Curve, 1));
				Store(MoveTemp(Curve), 1);
			}
			else
			{
				const FStringView Axes = Prefix == TEXT("m_LocalRotation.") ? TEXT("xyzw") : TEXT("xyz");
				TArray<FUnityAnimationMorphCurveData, TInlineAllocator<4>> AxisCurves;
				AxisCurves.SetNum(Axes.Len());
				ReadScalarCurves(Lines, Record, End, Axes, false, AxisCurves);
				for (int32 Component = 0; Component < Axes.Len(); ++Component)
				{
					auto& Curve = AxisCurves[Component];
					Curve.ClassId = 4; Curve.Attribute = Prefix + FString::Chr(Axes[Component]); Store(MoveTemp(Curve), Axes.Len());
				}
			}
			Record = End;
		}
		if (bCompressed && Records == 0) { RejectCompressedRotation(FString(), TEXT("Missing compressed rotation records."), false); }
		Index = SectionEnd - 1;
	}
	TArray<FString> Bindings;
	if (Clip.SerializedVersion != 6 && Clip.SerializedVersion != 7)
	{
		Clip.bHasUnsupportedSerializedData = true; Clip.ParseWarnings.Add(FString::Printf(TEXT("Unsupported AnimationClip serialized version: %d"), Clip.SerializedVersion));
	}
	Curves.GetKeys(Bindings); Bindings.Sort();
	float LastKeyTime = 0.0f;
	for (const FString& Binding : Bindings)
	{
		auto Curve = MoveTemp(Curves.FindChecked(Binding));
		LastKeyTime = FMath::Max(LastKeyTime, Curve.Keys.Last().Time);
		// Without "Use High Quality Curve" Unity plays eligible runtime curves from dense samples.
		const int32* Components = RuntimeComponents.Find(Binding);
		if (!Clip.bUseHighQualityCurve && Components && MakeUnityDenseAnimationCurve(Curve, *Components, Clip.SampleRate)) { ++Clip.DenseCurveCount; }
		if (!Curve.bValid) { Clip.ParseWarnings.Add(TEXT("Invalid curve: ") + DescribeUnityAnimationBinding(Curve)); }
		if (Curve.Script.IsValid())
		{
			Clip.PropertyCurves.Add(MoveTemp(Curve));
		}
		else if (Curve.ClassId == 4 && IsTransformAttribute(Curve.Attribute))
		{
			auto& Transform = Clip.TransformCurvesByPath.FindOrAdd(Curve.Path);
			Transform.Path = Curve.Path;
			Transform.ComponentCurves.Add(Curve.Attribute, MoveTemp(Curve));
		}
		else if ((Curve.ClassId == 137 || Curve.ClassId == 0) && Curve.Attribute.StartsWith(TEXT("blendShape.")))
		{
			Curve.MorphName = Curve.Attribute.Mid(11); Clip.MorphCurves.Add(MoveTemp(Curve));
		}
		else if ((Curve.ClassId == 95 || Curve.ClassId == 0) && Curve.Path.IsEmpty() && IsHumanoidAttribute(Curve.Attribute))
		{
			if (Clip.HumanoidCurvesByAttribute.Contains(Curve.Attribute))
			{
				Clip.bHasUnsupportedSerializedData = true;
				Clip.ParseWarnings.Add(TEXT("Multiple Animator paths: ") + DescribeUnityAnimationBinding(Curve));
				Clip.PropertyCurves.Add(MoveTemp(Curve));
			}
			else { Clip.HumanoidCurvesByAttribute.Add(Curve.Attribute, MoveTemp(Curve)); }
		}
		else { Clip.PropertyCurves.Add(MoveTemp(Curve)); }
	}
	for (const auto& Curve : Clip.ObjectCurves)
	{
		if (!Curve.Keys.IsEmpty()) { LastKeyTime = FMath::Max(LastKeyTime, Curve.Keys.Last().Time); }
	}
	if (!bStopTime) { StopTime = LastKeyTime; }
	if (StopTime < Clip.StartTime)
	{
		Clip.bHasUnsupportedSerializedData = true; Clip.ParseWarnings.Add(TEXT("Clip ends before it starts"));
	}
	Clip.LengthSeconds = FMath::Max(0.0f, StopTime - Clip.StartTime);
	Clip.SkippedCurveCount = Clip.ParseWarnings.Num();
	Clips.Add(MoveTemp(Clip));
}
}

TArray<FUnityAnimationClipData> ParseUnityAnimationClips(FUnityPackageFileEntry& Entry)
{
	TArray<FUnityAnimationClipData> Clips;
	const FString Text = BytesToString(Entry.AssetBytes);
	TArray<FStringView> Blocks;
	SplitUnityYamlBlocks(Text, Blocks);
	for (const FStringView Block : Blocks)
	{
		if (HasUnityYamlClass(Block, TEXT("AnimationClip"))) { ParseBlock(Clips, Entry, Block); }
	}
	return Clips;
}
