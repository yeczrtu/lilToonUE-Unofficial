#include "UnityYamlPrimitives.h"

#include "Misc/StringBuilder.h"

namespace
{
struct FUnityYamlFoldLine
{
	FStringView Trimmed;
	int32 Indent = 0;
	bool bContinuation = false;
	bool bStartsPlainScalar = false;
};

FUnityYamlFoldLine AnalyzeUnityYamlFoldLine(FStringView Line)
{
	FUnityYamlFoldLine Result;
	const FStringView Start = Line.TrimStart();
	Result.Indent = Line.Len() - Start.Len();
	Result.Trimmed = Start.TrimEnd();
	const FStringView Trimmed = Result.Trimmed;
	int32 Colon = INDEX_NONE;
	for (int32 I = 0; I < Trimmed.Len(); ++I)
	{
		if (Trimmed[I] == TEXT(':') && (I + 1 == Trimmed.Len() || FChar::IsWhitespace(Trimmed[I + 1]))) { Colon = I; break; }
	}
	Result.bContinuation = !Trimmed.IsEmpty() && !Trimmed.StartsWith(TEXT('#')) &&
		!Trimmed.StartsWith(TEXT("- ")) && !Trimmed.Equals(TEXT("-")) && Colon == INDEX_NONE;
	if (Colon != INDEX_NONE)
	{
		const FStringView Value = Trimmed.Mid(Colon + 1).TrimStart();
		// Flow collections, quoted strings and literal blocks have different folding rules.
		int32 Unused;
		Result.bStartsPlainScalar = !Value.IsEmpty() && !FStringView(TEXT("[{\"'|>#&*!")).FindChar(Value[0], Unused);
	}
	return Result;
}

// FString::Find(Key + TEXT(":"), ESearchCase::IgnoreCase) from StartIndex, without building the pattern.
// Every occurrence ends at a colon, so only the characters before each colon are compared.
int32 FindUnityYamlKey(FStringView Line, FStringView Key, int32 StartIndex = 0)
{
	const TCHAR* const Data = Line.GetData();
	for (int32 Colon = StartIndex + Key.Len(); Colon < Line.Len(); ++Colon)
	{
		if (Data[Colon] == TEXT(':') && FCString::Strnicmp(Data + Colon - Key.Len(), Key.GetData(), Key.Len()) == 0)
		{
			return Colon - Key.Len();
		}
	}
	return INDEX_NONE;
}

// The text before the first ',' or '}' that ends a flow map entry.
FStringView CutAtFlowSeparator(FStringView Text)
{
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		if (Text[Index] == TEXT(',') || Text[Index] == TEXT('}'))
		{
			return Text.Left(Index);
		}
	}
	return Text;
}

FStringView MakeUnityNumericLiteral(FStringView Text)
{
	Text.TrimStartAndEndInline();
	if (Text.Len() >= 2 &&
		((Text.StartsWith(TEXT('"')) && Text.EndsWith(TEXT('"'))) ||
		 (Text.StartsWith(TEXT('\'')) && Text.EndsWith(TEXT('\'')))))
	{
		Text = Text.Mid(1, Text.Len() - 2);
		Text.TrimStartAndEndInline();
	}

	if (Text.StartsWith(TEXT('{')))
	{
		int32 ColonIndex = INDEX_NONE;
		if (Text.FindChar(TEXT(':'), ColonIndex))
		{
			Text = Text.Mid(ColonIndex + 1);
			Text.TrimStartAndEndInline();
		}
	}

	return CutAtFlowSeparator(Text).TrimStartAndEnd();
}
}

void SplitUnityYamlBlocks(FStringView Text, TArray<FStringView>& OutBlocks)
{
	const FStringView Separator = TEXTVIEW("--- !u!");
	OutBlocks.Reset();
	const TCHAR* const Data = Text.GetData();
	int32 BlockStart = 0;
	for (int32 Index = 0; Index < Text.Len();)
	{
		if (Data[Index] == TEXT('-') && Text.Len() - Index >= Separator.Len() &&
			FCString::Strnicmp(Data + Index, Separator.GetData(), Separator.Len()) == 0)
		{
			if (Index > BlockStart) { OutBlocks.Add(Text.Mid(BlockStart, Index - BlockStart)); }
			Index += Separator.Len();
			BlockStart = Index;
			continue;
		}
		++Index;
	}
	if (Text.Len() > BlockStart) { OutBlocks.Add(Text.Mid(BlockStart)); }
}

void SplitUnityYamlLines(FStringView Text, TArray<FStringView>& OutLines)
{
	OutLines.Reset();
	int32 LineStart = 0;
	for (int32 Index = 0; Index < Text.Len();)
	{
		if (Text[Index] != TEXT('\r') && Text[Index] != TEXT('\n'))
		{
			++Index;
			continue;
		}
		OutLines.Add(Text.Mid(LineStart, Index - LineStart));
		Index += Text[Index] == TEXT('\r') && Index + 1 < Text.Len() && Text[Index + 1] == TEXT('\n') ? 2 : 1;
		LineStart = Index;
	}
	OutLines.Add(Text.Mid(LineStart));
}

namespace
{
// Unity writes YAML 1.1. A scalar or flow collection may continue on following
// lines: plain scalars fold at more-indented continuation lines, quoted scalars
// continue until their closing quote (with YAML line folding and the
// double-quoted escaped line break), and flow collections continue until their
// brackets balance. Folding turns each such construct back into one logical
// line, so line-oriented readers see the whole value.
enum class EUnityYamlQuote : uint8
{
	None,
	Single,
	Double
};

struct FUnityYamlScanState
{
	EUnityYamlQuote Quote = EUnityYamlQuote::None;
	int32 FlowDepth = 0;
	bool bAtScalarStart = true;

	bool NeedsContinuation() const
	{
		return Quote != EUnityYamlQuote::None || FlowDepth > 0;
	}
};

struct FUnityYamlFoldWriter
{
	FString Out;
	// Value of the quoted scalar that is still open.
	FString Decoded;
	// Decoded length without the current line's trailing unescaped white space.
	int32 KeepLength = 0;
	bool bEscapedBreak = false;
};

bool IsUnityYamlSpace(TCHAR C)
{
	return C == TEXT(' ') || C == TEXT('\t');
}

bool IsUnityYamlBlankLine(FStringView Line)
{
	for (const TCHAR C : Line)
	{
		if (!IsUnityYamlSpace(C) && C != TEXT('\r'))
		{
			return false;
		}
	}
	return true;
}

int32 GetUnityYamlIndent(FStringView Line)
{
	int32 Indent = 0;
	while (Indent < Line.Len() && IsUnityYamlSpace(Line[Indent]))
	{
		++Indent;
	}
	return Indent;
}

bool IsUnityYamlStructureLine(FStringView Line)
{
	return Line.StartsWith(TEXT("---")) || Line.StartsWith(TEXT("...")) ||
		Line.StartsWith(TEXT("%"));
}

void AppendUnityYamlCodePoint(FString& Out, uint32 CodePoint)
{
	if (CodePoint == 0)
	{
		// FString cannot hold NUL; Unity never writes it in names or paths.
		return;
	}
	if (CodePoint > 0xFFFF && sizeof(TCHAR) == 2)
	{
		CodePoint -= 0x10000;
		Out.AppendChar(static_cast<TCHAR>(0xD800 + (CodePoint >> 10)));
		Out.AppendChar(static_cast<TCHAR>(0xDC00 + (CodePoint & 0x3FF)));
		return;
	}
	Out.AppendChar(static_cast<TCHAR>(CodePoint));
}

/**
 * Decodes the escape that starts at Text[Index] == '\\' into Out and returns
 * how many characters it used, or 0 when the backslash ends Text (an escaped
 * line break). Escapes YAML does not define are kept as written.
 */
int32 DecodeUnityYamlEscape(FStringView Text, int32 Index, FString& Out)
{
	if (Index + 1 >= Text.Len())
	{
		return 0;
	}
	const TCHAR Escape = Text[Index + 1];
	auto DecodeHex = [&Text, &Out, Index](int32 Digits) -> int32
	{
		if (Index + 2 + Digits > Text.Len())
		{
			return 0;
		}
		uint32 CodePoint = 0;
		for (int32 Offset = 0; Offset < Digits; ++Offset)
		{
			const TCHAR C = Text[Index + 2 + Offset];
			uint32 Nibble = 0;
			if (C >= TEXT('0') && C <= TEXT('9')) { Nibble = C - TEXT('0'); }
			else if (C >= TEXT('a') && C <= TEXT('f')) { Nibble = 10 + C - TEXT('a'); }
			else if (C >= TEXT('A') && C <= TEXT('F')) { Nibble = 10 + C - TEXT('A'); }
			else { return 0; }
			CodePoint = (CodePoint << 4) | Nibble;
		}
		AppendUnityYamlCodePoint(Out, CodePoint);
		return 2 + Digits;
	};
	switch (Escape)
	{
	case TEXT('0'): return 2;
	case TEXT('a'): Out.AppendChar(static_cast<TCHAR>(0x07)); return 2;
	case TEXT('b'): Out.AppendChar(static_cast<TCHAR>(0x08)); return 2;
	case TEXT('t'):
	case TEXT('\t'): Out.AppendChar(TEXT('\t')); return 2;
	case TEXT('n'): Out.AppendChar(TEXT('\n')); return 2;
	case TEXT('v'): Out.AppendChar(static_cast<TCHAR>(0x0B)); return 2;
	case TEXT('f'): Out.AppendChar(static_cast<TCHAR>(0x0C)); return 2;
	case TEXT('r'): Out.AppendChar(TEXT('\r')); return 2;
	case TEXT('e'): Out.AppendChar(static_cast<TCHAR>(0x1B)); return 2;
	case TEXT(' '): Out.AppendChar(TEXT(' ')); return 2;
	case TEXT('"'): Out.AppendChar(TEXT('"')); return 2;
	case TEXT('/'): Out.AppendChar(TEXT('/')); return 2;
	case TEXT('\\'): Out.AppendChar(TEXT('\\')); return 2;
	case TEXT('N'): Out.AppendChar(static_cast<TCHAR>(0x85)); return 2;
	case TEXT('_'): Out.AppendChar(static_cast<TCHAR>(0xA0)); return 2;
	case TEXT('L'): Out.AppendChar(static_cast<TCHAR>(0x2028)); return 2;
	case TEXT('P'): Out.AppendChar(static_cast<TCHAR>(0x2029)); return 2;
	case TEXT('x'): if (const int32 Used = DecodeHex(2)) { return Used; } break;
	case TEXT('u'): if (const int32 Used = DecodeHex(4)) { return Used; } break;
	case TEXT('U'): if (const int32 Used = DecodeHex(8)) { return Used; } break;
	default: break;
	}
	Out.AppendChar(TEXT('\\'));
	Out.AppendChar(Escape);
	return 2;
}

void AppendUnityYamlDoubleQuoted(FString& Out, const FString& Value)
{
	Out.AppendChar(TEXT('"'));
	for (const TCHAR C : Value)
	{
		switch (C)
		{
		case TEXT('\\'): Out += TEXT("\\\\"); break;
		case TEXT('"'): Out += TEXT("\\\""); break;
		case TEXT('\n'): Out += TEXT("\\n"); break;
		case TEXT('\r'): Out += TEXT("\\r"); break;
		case TEXT('\t'): Out += TEXT("\\t"); break;
		default:
			if (C < 0x20)
			{
				Out += FString::Printf(TEXT("\\u%04X"), static_cast<uint32>(C));
			}
			else
			{
				Out.AppendChar(C);
			}
			break;
		}
	}
	Out.AppendChar(TEXT('"'));
}

/**
 * Scans one physical line, or the rest of a continuation line, and updates the
 * quote and flow state. With a writer it also appends the logical text; quoted
 * scalars are re-emitted as one double-quoted scalar with the same value.
 */
void ScanUnityYamlSegment(
	FStringView Segment,
	FUnityYamlScanState& State,
	FUnityYamlFoldWriter* Writer)
{
	for (int32 Index = 0; Index < Segment.Len(); ++Index)
	{
		const TCHAR C = Segment[Index];
		if (State.Quote == EUnityYamlQuote::Double)
		{
			if (C == TEXT('\\'))
			{
				if (Index + 1 >= Segment.Len())
				{
					if (Writer)
					{
						Writer->bEscapedBreak = true;
					}
					return;
				}
				if (Writer)
				{
					Index += DecodeUnityYamlEscape(Segment, Index, Writer->Decoded) - 1;
					Writer->KeepLength = Writer->Decoded.Len();
				}
				else
				{
					++Index;
				}
				continue;
			}
			if (C == TEXT('"'))
			{
				State.Quote = EUnityYamlQuote::None;
				State.bAtScalarStart = false;
				if (Writer)
				{
					AppendUnityYamlDoubleQuoted(Writer->Out, Writer->Decoded);
					Writer->Decoded.Reset();
				}
				continue;
			}
			if (Writer)
			{
				Writer->Decoded.AppendChar(C);
				if (!IsUnityYamlSpace(C))
				{
					Writer->KeepLength = Writer->Decoded.Len();
				}
			}
			continue;
		}
		if (State.Quote == EUnityYamlQuote::Single)
		{
			if (C == TEXT('\''))
			{
				if (Index + 1 < Segment.Len() && Segment[Index + 1] == TEXT('\''))
				{
					if (Writer)
					{
						Writer->Decoded.AppendChar(TEXT('\''));
						Writer->KeepLength = Writer->Decoded.Len();
					}
					++Index;
					continue;
				}
				State.Quote = EUnityYamlQuote::None;
				State.bAtScalarStart = false;
				if (Writer)
				{
					AppendUnityYamlDoubleQuoted(Writer->Out, Writer->Decoded);
					Writer->Decoded.Reset();
				}
				continue;
			}
			if (Writer)
			{
				Writer->Decoded.AppendChar(C);
				if (!IsUnityYamlSpace(C))
				{
					Writer->KeepLength = Writer->Decoded.Len();
				}
			}
			continue;
		}

		const bool bNextIsBreakOrSpace =
			Index + 1 >= Segment.Len() || IsUnityYamlSpace(Segment[Index + 1]);
		if (IsUnityYamlSpace(C) || C == TEXT('\r'))
		{
			if (Writer && C != TEXT('\r'))
			{
				Writer->Out.AppendChar(C);
			}
			continue;
		}
		if (C == TEXT('#') && (Index == 0 || IsUnityYamlSpace(Segment[Index - 1])))
		{
			if (Writer)
			{
				Writer->Out += Segment.Mid(Index);
			}
			return;
		}
		if (State.bAtScalarStart && (C == TEXT('"') || C == TEXT('\'')))
		{
			State.Quote = C == TEXT('"')
				? EUnityYamlQuote::Double
				: EUnityYamlQuote::Single;
			if (Writer)
			{
				Writer->Decoded.Reset();
				Writer->KeepLength = 0;
			}
			continue;
		}
		if ((C == TEXT('{') || C == TEXT('[')) &&
			(State.bAtScalarStart || State.FlowDepth > 0))
		{
			++State.FlowDepth;
			State.bAtScalarStart = true;
		}
		else if ((C == TEXT('}') || C == TEXT(']')) && State.FlowDepth > 0)
		{
			--State.FlowDepth;
			State.bAtScalarStart = false;
		}
		else if (C == TEXT(',') && State.FlowDepth > 0)
		{
			State.bAtScalarStart = true;
		}
		else if (C == TEXT(':') &&
			(bNextIsBreakOrSpace ||
			 (State.FlowDepth > 0 &&
			  (Segment[Index + 1] == TEXT(',') ||
			   Segment[Index + 1] == TEXT('}') ||
			   Segment[Index + 1] == TEXT(']')))))
		{
			State.bAtScalarStart = true;
		}
		else if ((C == TEXT('-') || C == TEXT('?')) &&
			State.bAtScalarStart && bNextIsBreakOrSpace)
		{
			// A block sequence entry or an explicit key: a scalar may still start.
		}
		else
		{
			State.bAtScalarStart = false;
		}
		if (Writer)
		{
			Writer->Out.AppendChar(C);
		}
	}
}

/**
 * Folds the quoted scalar or flow collection that Lines[StartIndex] leaves
 * open. Returns the index of the last physical line used, or INDEX_NONE when
 * no more-indented continuation closes the construct.
 */
int32 FoldUnityYamlConstruct(
	TConstArrayView<FStringView> Lines,
	int32 StartIndex,
	FString& OutLogicalLine)
{
	const FStringView StartLine = Lines[StartIndex];
	const int32 StartIndent = GetUnityYamlIndent(StartLine);
	FUnityYamlScanState State;
	FUnityYamlFoldWriter Writer;
	ScanUnityYamlSegment(StartLine, State, &Writer);
	int32 Current = StartIndex;
	while (State.NeedsContinuation())
	{
		int32 Next = Current + 1;
		int32 BlankLines = 0;
		while (Next < Lines.Num() && IsUnityYamlBlankLine(Lines[Next]))
		{
			++BlankLines;
			++Next;
		}
		if (Next >= Lines.Num() ||
			IsUnityYamlStructureLine(Lines[Next]) ||
			GetUnityYamlIndent(Lines[Next]) <= StartIndent)
		{
			return INDEX_NONE;
		}

		if (State.Quote != EUnityYamlQuote::None)
		{
			// YAML line folding inside a quoted scalar: trailing white space is
			// dropped, a single break becomes a space, and each empty line a
			// newline. A double-quoted break escaped with '\' joins directly.
			if (!Writer.bEscapedBreak)
			{
				Writer.Decoded.LeftInline(Writer.KeepLength, EAllowShrinking::No);
				if (BlankLines == 0)
				{
					Writer.Decoded.AppendChar(TEXT(' '));
				}
			}
			for (int32 Blank = 0; Blank < BlankLines; ++Blank)
			{
				Writer.Decoded.AppendChar(TEXT('\n'));
			}
			Writer.bEscapedBreak = false;
			Writer.KeepLength = Writer.Decoded.Len();
		}
		else if (!Writer.Out.IsEmpty() &&
			!IsUnityYamlSpace(Writer.Out[Writer.Out.Len() - 1]))
		{
			Writer.Out.AppendChar(TEXT(' '));
		}

		FStringView Continuation = Lines[Next];
		Continuation.RightChopInline(GetUnityYamlIndent(Continuation));
		ScanUnityYamlSegment(Continuation, State, &Writer);
		Current = Next;
	}
	OutLogicalLine = MoveTemp(Writer.Out);
	return Current;
}

bool DoesUnityYamlLineLeaveConstructOpen(FStringView Line)
{
	if (IsUnityYamlStructureLine(Line))
	{
		return false;
	}
	FUnityYamlScanState State;
	ScanUnityYamlSegment(Line, State, nullptr);
	return State.NeedsContinuation();
}
}

int32 FoldUnityYamlLogicalLines(
	TArray<FStringView>& Lines,
	TArray<FString>& FoldedLines,
	TArray<int32>* OutUnterminatedLineIndices)
{
	// FoldedLines may already hold strings other views point at. Collect the new
	// strings first and point views at them once the array stops growing.
	TArray<FStringView> Output;
	Output.Reserve(Lines.Num());
	TArray<TPair<int32, FString>> NewStrings;
	TMap<int32, int32> NewStringByOutputIndex;
	int32 UnterminatedCount = 0;

	int32 ScalarOutputIndex = INDEX_NONE;
	int32 ScalarIndent = 0;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FStringView Line = Lines[Index];
		const FUnityYamlFoldLine Info = AnalyzeUnityYamlFoldLine(Line);
		if (ScalarOutputIndex != INDEX_NONE &&
			Info.Indent > ScalarIndent &&
			Info.bContinuation)
		{
			const int32* ExistingString = NewStringByOutputIndex.Find(ScalarOutputIndex);
			const int32 StringIndex = ExistingString
				? *ExistingString
				: NewStringByOutputIndex.Add(
					ScalarOutputIndex,
					NewStrings.Emplace(ScalarOutputIndex, FString(Output[ScalarOutputIndex])));
			FString& Joined = NewStrings[StringIndex].Value;
			Joined += TEXT(" ");
			Joined += Info.Trimmed;
			continue;
		}
		ScalarOutputIndex = INDEX_NONE;

		if (DoesUnityYamlLineLeaveConstructOpen(Line))
		{
			FString LogicalLine;
			const int32 LastIndex = FoldUnityYamlConstruct(Lines, Index, LogicalLine);
			if (LastIndex != INDEX_NONE)
			{
				const int32 OutputIndex = Output.Add(FStringView());
				NewStringByOutputIndex.Add(
					OutputIndex,
					NewStrings.Emplace(OutputIndex, MoveTemp(LogicalLine)));
				Index = LastIndex;
				continue;
			}
			++UnterminatedCount;
			if (OutUnterminatedLineIndices)
			{
				OutUnterminatedLineIndices->Add(Index);
			}
		}

		const int32 OutputIndex = Output.Add(Line);
		if (Info.bStartsPlainScalar)
		{
			ScalarOutputIndex = OutputIndex;
			ScalarIndent = Info.Indent;
		}
	}

	const int32 FirstNewString = FoldedLines.Num();
	for (TPair<int32, FString>& NewString : NewStrings)
	{
		FoldedLines.Add(MoveTemp(NewString.Value));
	}
	for (int32 NewIndex = 0; NewIndex < NewStrings.Num(); ++NewIndex)
	{
		Output[NewStrings[NewIndex].Key] = FoldedLines[FirstNewString + NewIndex];
	}
	Lines = MoveTemp(Output);
	return UnterminatedCount;
}

int32 FoldUnityYamlLogicalLines(
	TArray<FString>& Lines,
	TArray<int32>* OutUnterminatedLineIndices)
{
	TArray<FStringView> Views;
	Views.Reserve(Lines.Num());
	for (const FString& Line : Lines)
	{
		Views.Add(Line);
	}
	TArray<FString> FoldedLines;
	const int32 UnterminatedCount =
		FoldUnityYamlLogicalLines(Views, FoldedLines, OutUnterminatedLineIndices);
	TArray<FString> Result;
	Result.Reserve(Views.Num());
	for (const FStringView View : Views)
	{
		Result.Emplace(View);
	}
	Lines = MoveTemp(Result);
	return UnterminatedCount;
}

int32 SplitUnityYamlLogicalLines(
	const FString& Text,
	TArray<FString>& OutLines,
	TArray<int32>* OutUnterminatedLineIndices)
{
	OutLines.Reset();
	Text.ParseIntoArrayLines(OutLines, false);
	return FoldUnityYamlLogicalLines(OutLines, OutUnterminatedLineIndices);
}

void FoldUnityYamlPlainScalarLines(TArray<FString>& Lines)
{
	FoldUnityYamlLogicalLines(Lines);
}

void FoldUnityYamlPlainScalarLines(TArray<FStringView>& Lines, TArray<FString>& FoldedLines)
{
	FoldUnityYamlLogicalLines(Lines, FoldedLines);
}

void SplitUnityYamlDocuments(FStringView Text, TArray<FUnityYamlDocument>& OutDocuments)
{
	OutDocuments.Reset();
	TArray<FStringView> Blocks;
	SplitUnityYamlBlocks(Text, Blocks);
	for (const FStringView Block : Blocks)
	{
		// The "%YAML"/"%TAG" preamble before the first header is not a document.
		if (Block.IsEmpty() || !FChar::IsDigit(Block[0]))
		{
			continue;
		}
		int32 HeaderEnd = INDEX_NONE;
		if (!Block.FindChar(TEXT('\n'), HeaderEnd))
		{
			HeaderEnd = Block.Len();
		}
		const FStringView Header = Block.Left(HeaderEnd).TrimEnd();
		int32 ClassEnd = 0;
		while (ClassEnd < Header.Len() && FChar::IsDigit(Header[ClassEnd]))
		{
			++ClassEnd;
		}
		FUnityYamlDocument& Document = OutDocuments.AddDefaulted_GetRef();
		Document.ClassId = FCString::Atoi(*FString(Header.Left(ClassEnd)));
		Document.FileId = ParseUnityBlockFileId(Header);
		Document.bStripped = Header.Contains(TEXT(" stripped"));
		Document.Body = HeaderEnd < Block.Len()
			? Block.Mid(HeaderEnd + 1)
			: FStringView();
	}
}

FString DecodeUnityYamlScalar(FStringView Text)
{
	Text.TrimStartAndEndInline();
	if (Text.Len() >= 2 && Text[0] == TEXT('"') && Text[Text.Len() - 1] == TEXT('"'))
	{
		const FStringView Body = Text.Mid(1, Text.Len() - 2);
		FString Out;
		Out.Reserve(Body.Len());
		for (int32 Index = 0; Index < Body.Len(); ++Index)
		{
			if (Body[Index] != TEXT('\\'))
			{
				Out.AppendChar(Body[Index]);
				continue;
			}
			const int32 Used = DecodeUnityYamlEscape(Body, Index, Out);
			if (Used == 0)
			{
				Out.AppendChar(TEXT('\\'));
				continue;
			}
			Index += Used - 1;
		}
		return Out;
	}
	if (Text.Len() >= 2 && Text[0] == TEXT('\'') && Text[Text.Len() - 1] == TEXT('\''))
	{
		const FStringView Body = Text.Mid(1, Text.Len() - 2);
		FString Out;
		Out.Reserve(Body.Len());
		for (int32 Index = 0; Index < Body.Len(); ++Index)
		{
			Out.AppendChar(Body[Index]);
			if (Body[Index] == TEXT('\'') &&
				Index + 1 < Body.Len() &&
				Body[Index + 1] == TEXT('\''))
			{
				++Index;
			}
		}
		return Out;
	}
	return FString(Text);
}

bool IsUnityFloatLiteral(FStringView Text)
{
	if (Text.IsEmpty())
	{
		return false;
	}

	int32 Index = 0;
	if (Text[Index] == TEXT('+') || Text[Index] == TEXT('-'))
	{
		++Index;
	}

	bool bHasDigits = false;
	while (Index < Text.Len() && FChar::IsDigit(Text[Index]))
	{
		bHasDigits = true;
		++Index;
	}

	if (Index < Text.Len() && Text[Index] == TEXT('.'))
	{
		++Index;
		while (Index < Text.Len() && FChar::IsDigit(Text[Index]))
		{
			bHasDigits = true;
			++Index;
		}
	}

	if (!bHasDigits)
	{
		return false;
	}

	if (Index < Text.Len() && (Text[Index] == TEXT('e') || Text[Index] == TEXT('E')))
	{
		++Index;
		if (Index < Text.Len() && (Text[Index] == TEXT('+') || Text[Index] == TEXT('-')))
		{
			++Index;
		}

		bool bHasExponentDigits = false;
		while (Index < Text.Len() && FChar::IsDigit(Text[Index]))
		{
			bHasExponentDigits = true;
			++Index;
		}
		if (!bHasExponentDigits)
		{
			return false;
		}
	}

	return Index == Text.Len();
}

bool TryParseUnityFloat(FStringView Text, float& OutValue)
{
	const FStringView NumericText = MakeUnityNumericLiteral(Text);
	if (!IsUnityFloatLiteral(NumericText))
	{
		return false;
	}

	const double ParsedValue = FCString::Atod(*WriteToString<64>(NumericText));
	if (!FMath::IsFinite(ParsedValue))
	{
		return false;
	}

	OutValue = static_cast<float>(ParsedValue);
	return true;
}

float ParseFloatValue(FStringView Text, float DefaultValue)
{
	float ParsedValue = DefaultValue;
	return TryParseUnityFloat(Text, ParsedValue) ? ParsedValue : DefaultValue;
}

int64 ParseInt64Value(FStringView Text, int64 DefaultValue)
{
	FStringView NumericText = Text.TrimStartAndEnd();
	if (NumericText.EndsWith(TEXT(',')) || NumericText.EndsWith(TEXT('}')))
	{
		NumericText.LeftChopInline(1);
		NumericText.TrimStartAndEndInline();
	}
	if (NumericText.IsEmpty())
	{
		return DefaultValue;
	}

	auto TerminatedText = WriteToString<64>(NumericText);
	TCHAR* EndPtr = nullptr;
	const int64 ParsedValue = FCString::Strtoi64(*TerminatedText, &EndPtr, 10);
	return EndPtr != *TerminatedText ? ParsedValue : DefaultValue;
}

bool ExtractInlineValue(FStringView Line, FStringView Key, FStringView& OutValue)
{
	const int32 Index = FindUnityYamlKey(Line, Key);
	if (Index == INDEX_NONE)
	{
		return false;
	}
	OutValue = Line.Mid(Index + Key.Len() + 1).TrimStartAndEnd();
	if (OutValue.EndsWith(TEXT(',')))
	{
		OutValue.LeftChopInline(1);
	}
	return true;
}

bool ExtractInlineValue(FStringView Line, FStringView Key, FString& OutValue)
{
	FStringView Value;
	if (!ExtractInlineValue(Line, Key, Value))
	{
		return false;
	}
	OutValue = FString(Value);
	return true;
}

bool ExtractInlineMapValue(FStringView Line, FStringView Key, FStringView& OutValue)
{
	int32 BraceIndex = INDEX_NONE;
	const int32 Index = FindUnityYamlKey(Line, Key, Line.FindChar(TEXT('{'), BraceIndex) ? BraceIndex + 1 : 0);
	if (Index == INDEX_NONE)
	{
		return false;
	}

	OutValue = CutAtFlowSeparator(Line.Mid(Index + Key.Len() + 1).TrimStartAndEnd()).TrimStartAndEnd();
	return true;
}

bool ExtractInlineMapValue(FStringView Line, FStringView Key, FString& OutValue)
{
	FStringView Value;
	if (!ExtractInlineMapValue(Line, Key, Value))
	{
		return false;
	}
	OutValue = FString(Value);
	return true;
}

float ExtractInlineFloat(FStringView Line, FStringView Key, float DefaultValue)
{
	FStringView Value;
	return ExtractInlineMapValue(Line, Key, Value) ? ParseFloatValue(Value, DefaultValue) : DefaultValue;
}

FUnityObjectRefLite ParseUnityObjectRef(FStringView Line)
{
	FUnityObjectRefLite Ref;
	FStringView FileIdText;
	if (ExtractInlineMapValue(Line, TEXT("fileID"), FileIdText))
	{
		Ref.FileId = ParseInt64Value(FileIdText, 0);
	}
	FStringView Guid;
	if (ExtractInlineMapValue(Line, TEXT("guid"), Guid))
	{
		Ref.Guid = FString(Guid);
	}
	FStringView TypeText;
	if (ExtractInlineMapValue(Line, TEXT("type"), TypeText))
	{
		Ref.Type = static_cast<int32>(ParseInt64Value(TypeText, 0));
	}
	return Ref;
}

FVector2f ParseUnityVector2(const FString& Line, const FVector2f& DefaultValue)
{
	return FVector2f(ExtractInlineFloat(Line, TEXT("x"), DefaultValue.X), ExtractInlineFloat(Line, TEXT("y"), DefaultValue.Y));
}

FVector ParseUnityVector3(const FString& Line, const FVector& DefaultValue)
{
	return FVector(
		ExtractInlineFloat(Line, TEXT("x"), static_cast<float>(DefaultValue.X)),
		ExtractInlineFloat(Line, TEXT("y"), static_cast<float>(DefaultValue.Y)),
		ExtractInlineFloat(Line, TEXT("z"), static_cast<float>(DefaultValue.Z)));
}

FVector4 ParseUnityQuaternion(const FString& Line, const FVector4& DefaultValue)
{
	return FVector4(
		ExtractInlineFloat(Line, TEXT("x"), static_cast<float>(DefaultValue.X)),
		ExtractInlineFloat(Line, TEXT("y"), static_cast<float>(DefaultValue.Y)),
		ExtractInlineFloat(Line, TEXT("z"), static_cast<float>(DefaultValue.Z)),
		ExtractInlineFloat(Line, TEXT("w"), static_cast<float>(DefaultValue.W)));
}

FLinearColor ParseUnityColor(const FString& Line)
{
	return FLinearColor(
		ExtractInlineFloat(Line, TEXT("r"), 1.0f),
		ExtractInlineFloat(Line, TEXT("g"), 1.0f),
		ExtractInlineFloat(Line, TEXT("b"), 1.0f),
		ExtractInlineFloat(Line, TEXT("a"), 1.0f));
}

FLinearColor ToST(const FVector2f& Scale, const FVector2f& Offset)
{
	return FLinearColor(Scale.X, Scale.Y, Offset.X, Offset.Y);
}

FString GetUnityScalarKey(const FString& Line)
{
	FString Work = Line.TrimStartAndEnd();
	if (!Work.StartsWith(TEXT("- ")))
	{
		return FString();
	}
	Work.RightChopInline(2);
	FString Key;
	if (Work.Split(TEXT(":"), &Key, nullptr))
	{
		return Key.TrimStartAndEnd();
	}
	return FString();
}

FString NormalizeUnityShaderKeywordToken(FString Keyword)
{
	Keyword.TrimStartAndEndInline();
	if (Keyword.StartsWith(TEXT("- ")))
	{
		Keyword.RightChopInline(2);
		Keyword.TrimStartAndEndInline();
	}
	if (Keyword.EndsWith(TEXT(",")))
	{
		Keyword.LeftChopInline(1);
		Keyword.TrimStartAndEndInline();
	}
	if (Keyword.Len() >= 2 &&
		((Keyword.StartsWith(TEXT("\"")) && Keyword.EndsWith(TEXT("\""))) ||
		 (Keyword.StartsWith(TEXT("'")) && Keyword.EndsWith(TEXT("'")))))
	{
		Keyword = Keyword.Mid(1, Keyword.Len() - 2);
		Keyword.TrimStartAndEndInline();
	}
	return Keyword.ToUpper();
}

void AddUnityShaderKeyword(TSet<FString>& Keywords, const FString& Keyword)
{
	const FString Normalized = NormalizeUnityShaderKeywordToken(Keyword);
	if (!Normalized.IsEmpty() && Normalized != TEXT("[]") && Normalized != TEXT("{}"))
	{
		Keywords.Add(Normalized);
	}
}

void ParseUnityShaderKeywordText(TSet<FString>& Keywords, FString Text)
{
	Text.TrimStartAndEndInline();
	if (Text.StartsWith(TEXT("[")) && Text.EndsWith(TEXT("]")))
	{
		Text = Text.Mid(1, Text.Len() - 2);
	}
	Text.ReplaceInline(TEXT(","), TEXT(" "));

	TArray<FString> Tokens;
	Text.ParseIntoArrayWS(Tokens);
	for (const FString& Token : Tokens)
	{
		AddUnityShaderKeyword(Keywords, Token);
	}
}

FString NormalizeUnityMaterialToken(FString Token, bool bUppercase)
{
	Token.TrimStartAndEndInline();
	if (Token.StartsWith(TEXT("- ")))
	{
		Token.RightChopInline(2);
		Token.TrimStartAndEndInline();
	}
	if (Token.EndsWith(TEXT(",")))
	{
		Token.LeftChopInline(1);
		Token.TrimStartAndEndInline();
	}
	if ((Token.StartsWith(TEXT("[")) && Token.EndsWith(TEXT("]"))) ||
		(Token.StartsWith(TEXT("{")) && Token.EndsWith(TEXT("}"))))
	{
		Token = Token.Mid(1, Token.Len() - 2);
		Token.TrimStartAndEndInline();
	}
	if (Token.Len() >= 2 &&
		((Token.StartsWith(TEXT("\"")) && Token.EndsWith(TEXT("\""))) ||
		 (Token.StartsWith(TEXT("'")) && Token.EndsWith(TEXT("'")))))
	{
		Token = Token.Mid(1, Token.Len() - 2);
		Token.TrimStartAndEndInline();
	}
	FString DecodedToken;
	DecodedToken.Reserve(Token.Len());
	for (int32 Index = 0; Index < Token.Len(); ++Index)
	{
		const TCHAR CurrentChar = Token[Index];
		if (CurrentChar != TEXT('\\') || Index + 1 >= Token.Len())
		{
			DecodedToken.AppendChar(CurrentChar);
			continue;
		}

		const TCHAR EscapeChar = Token[Index + 1];
		if (EscapeChar == TEXT('u') && Index + 5 < Token.Len())
		{
			const FString HexValue = Token.Mid(Index + 2, 4);
			TCHAR* EndPtr = nullptr;
			const int32 CodeUnit = static_cast<int32>(FCString::Strtoi(*HexValue, &EndPtr, 16));
			if (EndPtr && *EndPtr == TEXT('\0'))
			{
				DecodedToken.AppendChar(static_cast<TCHAR>(CodeUnit));
				Index += 5;
				continue;
			}
		}

		switch (EscapeChar)
		{
		case TEXT('n'):
			DecodedToken.AppendChar(TEXT('\n'));
			++Index;
			continue;
		case TEXT('r'):
			DecodedToken.AppendChar(TEXT('\r'));
			++Index;
			continue;
		case TEXT('t'):
			DecodedToken.AppendChar(TEXT('\t'));
			++Index;
			continue;
		case TEXT('\\'):
		case TEXT('"'):
		case TEXT('\''):
			DecodedToken.AppendChar(EscapeChar);
			++Index;
			continue;
		default:
			DecodedToken.AppendChar(CurrentChar);
			continue;
		}
	}
	Token = MoveTemp(DecodedToken);
	return bUppercase ? Token.ToUpper() : Token;
}

FString StripUnityYamlScalar(FString Value)
{
	Value.TrimStartAndEndInline();
	if (Value.StartsWith(TEXT("- ")))
	{
		Value.RightChopInline(2);
	}
	return DecodeUnityYamlScalar(Value);
}

FString NormalizeUnityShaderPassToken(const FString& PassName)
{
	return NormalizeUnityMaterialToken(PassName, true);
}

void AddUnityDisabledShaderPass(FUnityMaterialData& Material, const FString& PassName)
{
	const FString Normalized = NormalizeUnityShaderPassToken(PassName);
	if (!Normalized.IsEmpty() && Normalized != TEXT("[]") && Normalized != TEXT("{}"))
	{
		Material.DisabledShaderPasses.Add(Normalized);
	}
}

void ParseUnityDisabledShaderPassText(FUnityMaterialData& Material, FString Text)
{
	Text.TrimStartAndEndInline();
	if (Text.StartsWith(TEXT("[")) && Text.EndsWith(TEXT("]")))
	{
		Text = Text.Mid(1, Text.Len() - 2);
	}
	Text.ReplaceInline(TEXT(","), TEXT(" "));

	TArray<FString> Tokens;
	Text.ParseIntoArrayWS(Tokens);
	for (const FString& Token : Tokens)
	{
		AddUnityDisabledShaderPass(Material, Token);
	}
}

void AddUnityStringTag(FUnityMaterialData& Material, const FString& Key, const FString& Value)
{
	const FString NormalizedKey = NormalizeUnityMaterialToken(Key, true);
	const FString NormalizedValue = NormalizeUnityMaterialToken(Value, true);
	if (!NormalizedKey.IsEmpty() && !NormalizedValue.IsEmpty() &&
		NormalizedKey != TEXT("[]") && NormalizedKey != TEXT("{}") &&
		NormalizedValue != TEXT("[]") && NormalizedValue != TEXT("{}"))
	{
		Material.StringTags.Add(NormalizedKey, NormalizedValue);
	}
}

bool ParseUnityStringTagLine(const FString& Line, FString& OutKey, FString& OutValue)
{
	FString Work = Line.TrimStartAndEnd();
	if (Work.StartsWith(TEXT("- ")))
	{
		Work.RightChopInline(2);
		Work.TrimStartAndEndInline();
	}
	if (Work.StartsWith(TEXT("first:"), ESearchCase::IgnoreCase) ||
		Work.StartsWith(TEXT("second:"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	if (!Work.Split(TEXT(":"), &OutKey, &OutValue))
	{
		return false;
	}

	OutKey = NormalizeUnityMaterialToken(OutKey, false);
	OutValue = NormalizeUnityMaterialToken(OutValue, false);
	return !OutKey.IsEmpty() && !OutValue.IsEmpty();
}

void ParseUnityStringTagText(FUnityMaterialData& Material, FString Text)
{
	Text.TrimStartAndEndInline();
	if (Text.StartsWith(TEXT("{")) && Text.EndsWith(TEXT("}")))
	{
		Text = Text.Mid(1, Text.Len() - 2);
		Text.TrimStartAndEndInline();
	}

	TArray<FString> Entries;
	Text.ParseIntoArray(Entries, TEXT(","), true);
	for (const FString& Entry : Entries)
	{
		FString Key;
		FString Value;
		if (ParseUnityStringTagLine(Entry, Key, Value))
		{
			AddUnityStringTag(Material, Key, Value);
		}
	}
}

int64 ParseUnityBlockFileId(FStringView Block)
{
	int32 AmpersandIndex = INDEX_NONE;
	if (!Block.FindChar(TEXT('&'), AmpersandIndex))
	{
		return 0;
	}

	const FStringView Remainder = Block.Mid(AmpersandIndex + 1).TrimStart();
	FString Token;
	for (int32 Index = 0; Index < Remainder.Len(); ++Index)
	{
		const TCHAR C = Remainder[Index];
		if ((C >= TEXT('0') && C <= TEXT('9')) || C == TEXT('-'))
		{
			Token.AppendChar(C);
		}
		else
		{
			break;
		}
	}
	return Token.IsEmpty() ? 0 : FCString::Atoi64(*Token);
}

int32 ParseUnityArrayDataIndex(const FString& PropertyPath)
{
	const FString Marker = TEXT("Array.data[");
	const int32 MarkerIndex = PropertyPath.Find(Marker);
	if (MarkerIndex == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	const int32 StartIndex = MarkerIndex + Marker.Len();
	const int32 EndIndex = PropertyPath.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, StartIndex);
	if (EndIndex == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	return FCString::Atoi(*PropertyPath.Mid(StartIndex, EndIndex - StartIndex));
}

bool ParseUnityBoolValue(FStringView Line, FStringView Key, bool DefaultValue)
{
	FStringView Value;
	if (!ExtractInlineValue(Line, Key, Value))
	{
		return DefaultValue;
	}
	return ParseFloatValue(Value, DefaultValue ? 1.0f : 0.0f) > 0.5f;
}

bool HasUnityYamlClass(FStringView Block, FStringView ClassName)
{
	// "ClassName:" (ignoring case) at the start or after a newline. A "\r\n" line start also follows a newline.
	const auto IsHeaderAt = [Block, ClassName](int32 Index)
	{
		const FStringView Header = Block.Mid(Index, ClassName.Len() + 1);
		return Header.Len() == ClassName.Len() + 1 && Header.EndsWith(TEXT(':')) && Header.StartsWith(ClassName, ESearchCase::IgnoreCase);
	};
	if (IsHeaderAt(0))
	{
		return true;
	}
	for (int32 Index = 0; Index < Block.Len(); ++Index)
	{
		if (Block[Index] == TEXT('\n') && IsHeaderAt(Index + 1))
		{
			return true;
		}
	}
	return false;
}


FString MakeUnityObjectKey(const FString& Guid, int64 FileId)
{
	return FString::Printf(TEXT("%s:%lld"), *Guid.ToLower(), FileId);
}
