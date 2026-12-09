#include "UnityCompressedRotationCurve.h"

// m_CompressedRotationCurves uses a publicly known packed format that open-source
// tools such as AssetStudio (MIT) also read; this decoder is written
// independently and checked against AnimationUtility.GetEditorCurve
// on clips saved by Unity 2022.3.

#include "UnityYamlPrimitives.h"
#include "Misc/DefaultValueHelper.h"

namespace
{
namespace UnityCompressedRotationPrivate
{
struct FPackedVector
{
	uint32 Count = 0;
	uint32 Bits = 0;
	float Start = 0;
	float Range = 0;
	FString Hex;
	TArray<uint8> Data;
	uint32 Fields = 0;
};

bool ReadUnsigned(const FString& Text, uint32& Out)
{
	if (Text.IsEmpty()) { return false; }
	uint64 Value = 0;
	for (TCHAR C : Text)
	{
		if (C < TEXT('0') || C > TEXT('9')) { return false; }
		Value = Value * 10 + (C - TEXT('0'));
		if (Value > MAX_uint32) { return false; }
	}
	Out = static_cast<uint32>(Value);
	return true;
}

bool ReadFinite(const FString& Text, float& Out)
{
	return FDefaultValueHelper::ParseFloat(Text, Out) && FMath::IsFinite(Out);
}

bool ReadBytes(FPackedVector& Vector, uint64 RequiredBits)
{
	const uint64 RequiredBytes = (RequiredBits + 7) / 8;
	// Validate the complete payload before allocating from serialized counts.
	uint64 Digits = 0;
	for (TCHAR C : Vector.Hex)
	{
		if (FChar::IsWhitespace(C)) { continue; }
		if (!FChar::IsHexDigit(C)) { return false; }
		++Digits;
	}
	if (Digits != RequiredBytes * 2 || RequiredBytes > MAX_int32) { return false; }
	Vector.Data.Reserve(static_cast<int32>(RequiredBytes));
	int32 High = INDEX_NONE;
	for (TCHAR C : Vector.Hex)
	{
		if (FChar::IsWhitespace(C)) { continue; }
		if (High == INDEX_NONE) { High = FParse::HexDigit(C); }
		else { Vector.Data.Add(static_cast<uint8>((High << 4) | FParse::HexDigit(C))); High = INDEX_NONE; }
	}
	return true;
}

struct FRotationBitReader
{
	const TArray<uint8>& Data;
	uint64 Position = 0;
	bool Read(uint32 Count, uint32& Out)
	{
		Out = 0;
		if (Count > 32 || Position + Count > static_cast<uint64>(Data.Num()) * 8) { return false; }
		uint32 Shift = 0;
		while (Count)
		{
			const uint32 Offset = static_cast<uint32>(Position & 7);
			const uint32 Take = FMath::Min(Count, 8u - Offset);
			Out |= ((Data[static_cast<int32>(Position / 8)] >> Offset) & ((1u << Take) - 1)) << Shift;
			Position += Take; Shift += Take; Count -= Take;
		}
		return true;
	}
};
}
}

bool DecodeUnityCompressedRotationCurve(TConstArrayView<FString> Lines, int32 ClipVersion, int32 MaxKeys,
	FUnityAnimationTransformCurveData& Out, FString& Error)
{
	using namespace UnityCompressedRotationPrivate;
	Out = {}; Error.Reset();
	auto Fail = [&](const FString& Why) { Error = Why; return false; };
	FPackedVector Times, Values, Slopes;
	FPackedVector* Current = nullptr;
	uint32 Fields = 0, Pre = 2, Post = 2;
	FString ParseError;
	// Read the path even if another field is malformed, so editor duplicates can be suppressed.
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FString& Line = Lines[Index];
		FString Text = Line.TrimStartAndEnd();
		if (Text.IsEmpty()) { continue; }
		int32 Depth = Line.Len() - Line.TrimStart().Len();
		if (Index == 0 && Depth == 2 && Text.RemoveFromStart(TEXT("- "))) { Depth = 4; }
		FString Name, Value;
		if (!Text.Split(TEXT(":"), &Name, &Value)) { ParseError = TEXT("Expected a compressed rotation field."); continue; }
		Value.TrimStartAndEndInline();
		uint32 Flag = 0;
		bool bValid = true;
		if (Depth == 4)
		{
			Current = nullptr;
			if (Name == TEXT("m_Path")) { Flag = 1; Out.Path = StripUnityYamlScalar(Value); }
			else if (Name == TEXT("m_Times")) { Flag = 2; Current = &Times; bValid = Value.IsEmpty(); }
			else if (Name == TEXT("m_Values")) { Flag = 4; Current = &Values; bValid = Value.IsEmpty(); }
			else if (Name == TEXT("m_Slopes")) { Flag = 8; Current = &Slopes; bValid = Value.IsEmpty(); }
			else if (Name == TEXT("m_PreInfinity")) { Flag = 16; bValid = ReadUnsigned(Value, Pre) && Pre <= 2; }
			else if (Name == TEXT("m_PostInfinity")) { Flag = 32; bValid = ReadUnsigned(Value, Post) && Post <= 2; }
			else { bValid = false; }
			bValid &= (Fields & Flag) == 0; Fields |= Flag;
		}
		else if (Depth == 6 && Current)
		{
			if (Name == TEXT("m_NumItems")) { Flag = 1; bValid = ReadUnsigned(Value, Current->Count); }
			else if (Name == TEXT("m_Data")) { Flag = 2; Current->Hex = MoveTemp(Value); }
			else if (Name == TEXT("m_BitSize") && Current != &Values) { Flag = 4; bValid = ReadUnsigned(Value, Current->Bits) && Current->Bits <= 32; }
			else if (Name == TEXT("m_Start") && Current == &Slopes) { Flag = 8; bValid = ReadFinite(Value, Current->Start); }
			else if (Name == TEXT("m_Range") && Current == &Slopes) { Flag = 16; bValid = ReadFinite(Value, Current->Range) && Current->Range >= 0; }
			else { bValid = false; }
			bValid &= (Current->Fields & Flag) == 0; Current->Fields |= Flag;
		}
		else { bValid = false; }
		if (!bValid) { ParseError = TEXT("Invalid, duplicate or unknown compressed rotation field: ") + Name; }
	}
	if (!ParseError.IsEmpty()) { return Fail(ParseError); }
	if (ClipVersion != 7) { return Fail(TEXT("Compressed rotations require the verified AnimationClip v7 layout.")); }
	if (Fields != 63 || Times.Fields != 7 || Values.Fields != 3 || Slopes.Fields != 31)
	{
		return Fail(TEXT("Missing compressed rotation fields."));
	}
	const uint64 Count = Times.Count;
	if (MaxKeys < 0 || Count > static_cast<uint64>(MaxKeys) || Count != Values.Count || Count * 4 != Slopes.Count)
	{
		return Fail(TEXT("Inconsistent compressed rotation counts or the clip's decoded key budget is exceeded."));
	}
	if (Slopes.Bits == 0 && Slopes.Range != 0) { return Fail(TEXT("A zero-bit tangent vector must be constant.")); }
	if (!ReadBytes(Times, Count * Times.Bits) || !ReadBytes(Values, Count * 32) || !ReadBytes(Slopes, Count * 4 * Slopes.Bits))
	{
		return Fail(TEXT("Invalid hexadecimal payload or packed data length."));
	}
	FUnityAnimationTransformCurveData Decoded;
	Decoded.Path = Out.Path;
	Decoded.ComponentCurves.Reserve(4);
	FUnityAnimationMorphCurveData* Components[4];
	for (int32 Axis = 0; Axis < 4; ++Axis)
	{
		const FString Attribute = TEXT("m_LocalRotation.") + FString::Chr(TEXT("xyzw")[Axis]);
		auto& Curve = Decoded.ComponentCurves.Add(Attribute);
		Curve.Path = Out.Path; Curve.Attribute = Attribute; Curve.ClassId = 4;
		Curve.PreInfinity = static_cast<int32>(Pre); Curve.PostInfinity = static_cast<int32>(Post);
		Curve.Keys.Reserve(static_cast<int32>(Count)); Components[Axis] = &Curve;
	}
	FRotationBitReader TimeReader{Times.Data}, ValueReader{Values.Data}, SlopeReader{Slopes.Data};
	uint64 Centiseconds = 0;
	float PreviousTime = -1;
	for (uint64 Index = 0; Index < Count; ++Index)
	{
		uint32 Delta = 0, Flags = 0;
		if (!TimeReader.Read(Times.Bits, Delta) || !ValueReader.Read(3, Flags)) { return Fail(TEXT("Truncated packed rotation key.")); }
		// Unity 2022.3 writes delta times in centiseconds, and one shared in/out tangent per component.
		Centiseconds += Delta;
		if (Centiseconds > MAX_int32) { return Fail(TEXT("Compressed rotation time overflow.")); }
		// Divide the accumulated ticks, like Unity. Multiplying by 0.01f shifts loop/key boundaries.
		const float Time = static_cast<float>(Centiseconds) / 100.0f;
		if (!FMath::IsFinite(Time) || Time <= PreviousTime) { return Fail(TEXT("Compressed rotation times must be strictly increasing.")); }
		PreviousTime = Time;
		float Quaternion[4] = {};
		float Sum = 0;
		const uint32 Omitted = Flags & 3;
		for (uint32 Axis = 0; Axis < 4; ++Axis)
		{
			if (Axis == Omitted) { continue; }
			const uint32 Bits = Axis == (Omitted + 1) % 4 ? 9 : 10;
			uint32 Value = 0;
			if (!ValueReader.Read(Bits, Value)) { return Fail(TEXT("Truncated packed quaternion.")); }
			Quaternion[Axis] = static_cast<float>(Value) / (0.5f * ((1u << Bits) - 1)) - 1.0f;
			Sum += Quaternion[Axis] * Quaternion[Axis];
		}
		if (Sum > 1.0f) { return Fail(TEXT("Packed quaternion has no real omitted component.")); }
		Quaternion[Omitted] = FMath::Sqrt(1.0f - Sum) * ((Flags & 4) ? -1.0f : 1.0f);
		for (int32 Axis = 0; Axis < 4; ++Axis)
		{
			uint32 PackedSlope = 0;
			if (!SlopeReader.Read(Slopes.Bits, PackedSlope)) { return Fail(TEXT("Truncated packed tangent.")); }
			const double MaxValue = static_cast<double>((uint64(1) << Slopes.Bits) - 1);
			const float Slope = Slopes.Bits == 0 ? Slopes.Start :
				static_cast<float>(static_cast<double>(PackedSlope) * Slopes.Range / MaxValue + Slopes.Start);
			if (!FMath::IsFinite(Slope)) { return Fail(TEXT("Nonfinite decoded tangent.")); }
			FUnityAnimationCurveKey Key;
			Key.Time = Time; Key.Value = Quaternion[Axis]; Key.InSlope = Slope; Key.OutSlope = Slope;
			Components[Axis]->Keys.Add(Key);
		}
	}
	Out = MoveTemp(Decoded);
	return true;
}
