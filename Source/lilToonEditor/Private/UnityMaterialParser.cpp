#include "UnityMaterialParser.h"
#include "UnityShaderConversion.h"

#include "UnityPackageArchiveReader.h"
#include "UnityYamlPrimitives.h"
#include "Misc/Paths.h"
#include "Internationalization/Regex.h"
#include "UnityShaderResolver.h"
#include "UnityPackageDiagnostics.h"

namespace
{
FString StripUnityShaderComments(const FString& Source)
{
	enum class EState : uint8
	{
		Code,
		LineComment,
		BlockComment,
		StringLiteral,
		CharacterLiteral
	};

	FString Result;
	Result.Reserve(Source.Len());
	EState State = EState::Code;
	bool bEscaped = false;
	for (int32 Index = 0; Index < Source.Len(); ++Index)
	{
		const TCHAR Character = Source[Index];
		const TCHAR Next = Index + 1 < Source.Len()
			? Source[Index + 1]
			: TEXT('\0');
		switch (State)
		{
		case EState::Code:
			if (Character == TEXT('/') && Next == TEXT('/'))
			{
				State = EState::LineComment;
				++Index;
			}
			else if (Character == TEXT('/') && Next == TEXT('*'))
			{
				State = EState::BlockComment;
				++Index;
			}
			else
			{
				Result.AppendChar(Character);
				if (Character == TEXT('"'))
				{
					State = EState::StringLiteral;
					bEscaped = false;
				}
				else if (Character == TEXT('\''))
				{
					State = EState::CharacterLiteral;
					bEscaped = false;
				}
			}
			break;
		case EState::LineComment:
			if (Character == TEXT('\n') || Character == TEXT('\r'))
			{
				Result.AppendChar(Character);
				State = EState::Code;
			}
			break;
		case EState::BlockComment:
			if (Character == TEXT('*') && Next == TEXT('/'))
			{
				State = EState::Code;
				++Index;
			}
			else if (Character == TEXT('\n') || Character == TEXT('\r'))
			{
				Result.AppendChar(Character);
			}
			break;
		case EState::StringLiteral:
		case EState::CharacterLiteral:
			Result.AppendChar(Character);
			if (bEscaped)
			{
				bEscaped = false;
			}
			else if (Character == TEXT('\\'))
			{
				bEscaped = true;
			}
			else if ((State == EState::StringLiteral && Character == TEXT('"')) ||
				(State == EState::CharacterLiteral && Character == TEXT('\'')))
			{
				State = EState::Code;
			}
			break;
		}
	}
	return Result;
}

bool IsShaderIdentifierCharacter(const TCHAR Character)
{
	return FChar::IsAlnum(Character) || Character == TEXT('_');
}

bool IsFakeShadowShaderDeclaration(FString Line)
{
	Line.TrimStartAndEndInline();
	constexpr int32 ShaderKeywordLength = 6;
	if (!Line.StartsWith(TEXT("Shader"), ESearchCase::CaseSensitive) ||
		(Line.Len() > ShaderKeywordLength &&
		 IsShaderIdentifierCharacter(Line[ShaderKeywordLength])))
	{
		return false;
	}

	Line.RightChopInline(ShaderKeywordLength, EAllowShrinking::No);
	Line.TrimStartInline();
	if (Line.Len() < 2 || Line[0] != TEXT('"'))
	{
		return false;
	}
	const int32 ClosingQuote = Line.Find(
		TEXT("\""),
		ESearchCase::CaseSensitive,
		ESearchDir::FromStart,
		1);
	if (ClosingQuote == INDEX_NONE)
	{
		return false;
	}

	FString DeclaredName = Line.Mid(1, ClosingQuote - 1);
	DeclaredName.ReplaceInline(TEXT("\\"), TEXT("/"));
	int32 LastSlash = INDEX_NONE;
	if (DeclaredName.FindLastChar(TEXT('/'), LastSlash))
	{
		DeclaredName.RightChopInline(LastSlash + 1, EAllowShrinking::No);
	}
	DeclaredName.TrimStartAndEndInline();
	static const FString OptionalPrefix = TEXT("[Optional]");
	if (DeclaredName.StartsWith(OptionalPrefix, ESearchCase::IgnoreCase))
	{
		DeclaredName.RightChopInline(
			OptionalPrefix.Len(),
			EAllowShrinking::No);
		DeclaredName.TrimStartInline();
	}
	return DeclaredName.Equals(
		TEXT("lilToonFakeShadow"),
		ESearchCase::IgnoreCase);
}
}

bool UnityShaderSourceDefinesFakeShadow(const FString& ShaderSource)
{
	const FString Code = StripUnityShaderComments(ShaderSource);
	TArray<FString> Lines;
	Code.ParseIntoArrayLines(Lines, false);
	for (FString Line : Lines)
	{
		if (IsFakeShadowShaderDeclaration(Line))
		{
			return true;
		}
		Line.TrimStartAndEndInline();
		if (!Line.StartsWith(TEXT("#")))
		{
			continue;
		}
		Line.RightChopInline(1, EAllowShrinking::No);
		Line.TrimStartInline();
		int32 DirectiveEnd = 0;
		while (DirectiveEnd < Line.Len() &&
			IsShaderIdentifierCharacter(Line[DirectiveEnd]))
		{
			++DirectiveEnd;
		}
		if (!Line.Left(DirectiveEnd).Equals(
			TEXT("define"), ESearchCase::CaseSensitive))
		{
			continue;
		}
		Line.RightChopInline(DirectiveEnd, EAllowShrinking::No);
		Line.TrimStartInline();
		int32 SymbolEnd = 0;
		while (SymbolEnd < Line.Len() &&
			IsShaderIdentifierCharacter(Line[SymbolEnd]))
		{
			++SymbolEnd;
		}
		if (Line.Left(SymbolEnd).Equals(
			TEXT("LIL_FAKESHADOW"), ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

namespace
{
int32 FindShaderLabIdentifierOutsideLiterals(
	const FString& Code,
	const FString& Identifier,
	const int32 SearchStart = 0)
{
	bool bInString = false;
	bool bInCharacter = false;
	bool bEscaped = false;
	for (int32 Index = FMath::Max(SearchStart, 0); Index < Code.Len(); ++Index)
	{
		const TCHAR Character = Code[Index];
		if (bInString || bInCharacter)
		{
			if (bEscaped)
			{
				bEscaped = false;
			}
			else if (Character == TEXT('\\'))
			{
				bEscaped = true;
			}
			else if ((bInString && Character == TEXT('"')) ||
				(bInCharacter && Character == TEXT('\'')))
			{
				bInString = false;
				bInCharacter = false;
			}
			continue;
		}
		if (Character == TEXT('"'))
		{
			bInString = true;
			continue;
		}
		if (Character == TEXT('\''))
		{
			bInCharacter = true;
			continue;
		}
		if (Index + Identifier.Len() <= Code.Len() &&
			Code.Mid(Index, Identifier.Len()).Equals(Identifier, ESearchCase::IgnoreCase) &&
			(Index == 0 || !IsShaderIdentifierCharacter(Code[Index - 1])) &&
			(Index + Identifier.Len() == Code.Len() ||
				!IsShaderIdentifierCharacter(Code[Index + Identifier.Len()])))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

int32 FindMatchingShaderLabBrace(const FString& Code, const int32 OpeningBrace)
{
	if (!Code.IsValidIndex(OpeningBrace) || Code[OpeningBrace] != TEXT('{'))
	{
		return INDEX_NONE;
	}
	int32 Depth = 0;
	bool bInString = false;
	bool bInCharacter = false;
	bool bEscaped = false;
	for (int32 Index = OpeningBrace; Index < Code.Len(); ++Index)
	{
		const TCHAR Character = Code[Index];
		if (bInString || bInCharacter)
		{
			if (bEscaped)
			{
				bEscaped = false;
			}
			else if (Character == TEXT('\\'))
			{
				bEscaped = true;
			}
			else if ((bInString && Character == TEXT('"')) ||
				(bInCharacter && Character == TEXT('\'')))
			{
				bInString = false;
				bInCharacter = false;
			}
			continue;
		}
		if (Character == TEXT('"'))
		{
			bInString = true;
		}
		else if (Character == TEXT('\''))
		{
			bInCharacter = true;
		}
		else if (Character == TEXT('{'))
		{
			++Depth;
		}
		else if (Character == TEXT('}') && --Depth == 0)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

TOptional<FString> FindFirstSubShaderQueueTag(const FString& Code)
{
	const FString SubShaderIdentifier = TEXT("SubShader");
	const int32 SubShaderIndex = FindShaderLabIdentifierOutsideLiterals(
		Code,
		SubShaderIdentifier);
	if (SubShaderIndex == INDEX_NONE)
	{
		return {};
	}
	int32 SubShaderOpeningBrace = SubShaderIndex + SubShaderIdentifier.Len();
	while (SubShaderOpeningBrace < Code.Len() &&
		FChar::IsWhitespace(Code[SubShaderOpeningBrace]))
	{
		++SubShaderOpeningBrace;
	}
	if (!Code.IsValidIndex(SubShaderOpeningBrace) ||
		Code[SubShaderOpeningBrace] != TEXT('{'))
	{
		return {};
	}
	const int32 SubShaderClosingBrace = FindMatchingShaderLabBrace(
		Code,
		SubShaderOpeningBrace);
	if (SubShaderClosingBrace == INDEX_NONE)
	{
		return {};
	}

	const FString TagsIdentifier = TEXT("Tags");
	int32 Depth = 1;
	bool bInString = false;
	bool bInCharacter = false;
	bool bEscaped = false;
	for (int32 Index = SubShaderOpeningBrace + 1;
		Index < SubShaderClosingBrace;
		++Index)
	{
		const TCHAR Character = Code[Index];
		if (bInString || bInCharacter)
		{
			if (bEscaped)
			{
				bEscaped = false;
			}
			else if (Character == TEXT('\\'))
			{
				bEscaped = true;
			}
			else if ((bInString && Character == TEXT('"')) ||
				(bInCharacter && Character == TEXT('\'')))
			{
				bInString = false;
				bInCharacter = false;
			}
			continue;
		}
		if (Character == TEXT('"'))
		{
			bInString = true;
			continue;
		}
		if (Character == TEXT('\''))
		{
			bInCharacter = true;
			continue;
		}
		if (Character == TEXT('{'))
		{
			++Depth;
			continue;
		}
		if (Character == TEXT('}'))
		{
			--Depth;
			continue;
		}
		if (Depth != 1 ||
			Index + TagsIdentifier.Len() > SubShaderClosingBrace ||
			!Code.Mid(Index, TagsIdentifier.Len()).Equals(
				TagsIdentifier,
				ESearchCase::IgnoreCase) ||
			(Index > 0 && IsShaderIdentifierCharacter(Code[Index - 1])) ||
			(Index + TagsIdentifier.Len() < Code.Len() &&
				IsShaderIdentifierCharacter(Code[Index + TagsIdentifier.Len()])))
		{
			continue;
		}

		int32 TagsOpeningBrace = Index + TagsIdentifier.Len();
		while (TagsOpeningBrace < SubShaderClosingBrace &&
			FChar::IsWhitespace(Code[TagsOpeningBrace]))
		{
			++TagsOpeningBrace;
		}
		if (TagsOpeningBrace >= SubShaderClosingBrace ||
			Code[TagsOpeningBrace] != TEXT('{'))
		{
			continue;
		}
		const int32 TagsClosingBrace = FindMatchingShaderLabBrace(Code, TagsOpeningBrace);
		if (TagsClosingBrace == INDEX_NONE || TagsClosingBrace > SubShaderClosingBrace)
		{
			return {};
		}

		const FString TagsBody = Code.Mid(
			TagsOpeningBrace + 1,
			TagsClosingBrace - TagsOpeningBrace - 1);
		int32 SearchStart = 0;
		while (SearchStart < TagsBody.Len())
		{
			const int32 QueueKey = TagsBody.Find(
				TEXT("\"Queue\""),
				ESearchCase::IgnoreCase,
				ESearchDir::FromStart,
				SearchStart);
			if (QueueKey == INDEX_NONE)
			{
				break;
			}
			int32 Cursor = QueueKey + 7;
			while (Cursor < TagsBody.Len() && FChar::IsWhitespace(TagsBody[Cursor]))
			{
				++Cursor;
			}
			if (Cursor < TagsBody.Len() && TagsBody[Cursor] == TEXT('='))
			{
				++Cursor;
				while (Cursor < TagsBody.Len() && FChar::IsWhitespace(TagsBody[Cursor]))
				{
					++Cursor;
				}
				if (Cursor < TagsBody.Len() && TagsBody[Cursor] == TEXT('"'))
				{
					const int32 ClosingQuote = TagsBody.Find(
						TEXT("\""),
						ESearchCase::CaseSensitive,
						ESearchDir::FromStart,
						Cursor + 1);
					if (ClosingQuote != INDEX_NONE)
					{
						return TagsBody.Mid(Cursor + 1, ClosingQuote - Cursor - 1);
					}
				}
			}
			SearchStart = QueueKey + 7;
		}
		Index = TagsClosingBrace;
	}
	return {};
}

bool ParseUnsignedDecimalSaturated(const FString& Token, int64& OutValue)
{
	if (Token.IsEmpty())
	{
		return false;
	}
	OutValue = 0;
	for (const TCHAR Character : Token)
	{
		if (!FChar::IsDigit(Character))
		{
			return false;
		}
		const int64 Digit = Character - TEXT('0');
		if (OutValue > (MAX_int64 - Digit) / 10)
		{
			OutValue = MAX_int64;
		}
		else if (OutValue != MAX_int64)
		{
			OutValue = OutValue * 10 + Digit;
		}
	}
	return true;
}
}

TOptional<int32> ParseUnityShaderDefaultRenderQueue(const FString& ShaderSource)
{
	const FString Code = StripUnityShaderComments(ShaderSource);
	const TOptional<FString> ParsedQueueTag = FindFirstSubShaderQueueTag(Code);
	if (!ParsedQueueTag.IsSet())
	{
		return {};
	}
	FString QueueTag;
	QueueTag.Reserve(ParsedQueueTag->Len());
	for (const TCHAR Character : ParsedQueueTag.GetValue())
	{
		if (!FChar::IsWhitespace(Character))
		{
			QueueTag.AppendChar(Character);
		}
	}
	int32 OffsetStart = INDEX_NONE;
	for (int32 Index = 1; Index < QueueTag.Len(); ++Index)
	{
		if (QueueTag[Index] == TEXT('+') || QueueTag[Index] == TEXT('-'))
		{
			OffsetStart = Index;
			break;
		}
	}

	const FString BaseToken = OffsetStart == INDEX_NONE
		? QueueTag
		: QueueTag.Left(OffsetStart);
	int64 BaseQueue = INDEX_NONE;
	if (ParseUnsignedDecimalSaturated(BaseToken, BaseQueue))
	{
	}
	else if (BaseToken.Equals(TEXT("Background"), ESearchCase::IgnoreCase))
	{
		BaseQueue = 1000;
	}
	else if (BaseToken.Equals(TEXT("Geometry"), ESearchCase::IgnoreCase))
	{
		BaseQueue = 2000;
	}
	else if (BaseToken.Equals(TEXT("AlphaTest"), ESearchCase::IgnoreCase))
	{
		BaseQueue = 2450;
	}
	else if (BaseToken.Equals(TEXT("GeometryLast"), ESearchCase::IgnoreCase))
	{
		BaseQueue = 2500;
	}
	else if (BaseToken.Equals(TEXT("Transparent"), ESearchCase::IgnoreCase))
	{
		BaseQueue = 3000;
	}
	else if (BaseToken.Equals(TEXT("Overlay"), ESearchCase::IgnoreCase))
	{
		BaseQueue = 4000;
	}
	if (BaseQueue == INDEX_NONE)
	{
		return {};
	}

	int64 Offset = 0;
	if (OffsetStart != INDEX_NONE)
	{
		const FString OffsetToken = QueueTag.Mid(OffsetStart);
		int64 OffsetMagnitude = 0;
		if (OffsetToken.Len() < 2 ||
			!ParseUnsignedDecimalSaturated(OffsetToken.Mid(1), OffsetMagnitude))
		{
			return {};
		}
		if (OffsetToken[0] == TEXT('+'))
		{
			Offset = OffsetMagnitude > MAX_int64 - BaseQueue
				? MAX_int64
				: BaseQueue + OffsetMagnitude;
		}
		else
		{
			Offset = OffsetMagnitude >= BaseQueue
				? 0
				: BaseQueue - OffsetMagnitude;
		}
		return static_cast<int32>(FMath::Clamp<int64>(Offset, 0, 5000));
	}
	return static_cast<int32>(FMath::Clamp<int64>(BaseQueue, 0, 5000));
}

namespace
{
struct FShaderLabBlock
{
	FString Keyword;
	FString Body;
};

/** Splits a ShaderLab block body into its own commands and its nested keyword blocks; program blocks are dropped. */
void SplitShaderLabBody(const FString& Body, FString& OutCommands, TArray<FShaderLabBlock>& OutBlocks)
{
	int32 Index = 0;
	while (Index < Body.Len())
	{
		const TCHAR Character = Body[Index];
		if (Character == TEXT('"') || Character == TEXT('\''))
		{
			const int32 Start = Index++;
			bool bEscaped = false;
			while (Index < Body.Len())
			{
				const TCHAR Next = Body[Index++];
				if (bEscaped)
				{
					bEscaped = false;
				}
				else if (Next == TEXT('\\'))
				{
					bEscaped = true;
				}
				else if (Next == Character)
				{
					break;
				}
			}
			OutCommands += Body.Mid(Start, Index - Start);
			continue;
		}
		if (IsShaderIdentifierCharacter(Character) && (Index == 0 || !IsShaderIdentifierCharacter(Body[Index - 1])))
		{
			int32 End = Index;
			while (End < Body.Len() && IsShaderIdentifierCharacter(Body[End]))
			{
				++End;
			}
			const FString Word = Body.Mid(Index, End - Index);
			const TCHAR* Terminator =
				Word.Equals(TEXT("CGPROGRAM"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("CGINCLUDE"), ESearchCase::IgnoreCase)
					? TEXT("ENDCG")
					: Word.Equals(TEXT("HLSLPROGRAM"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("HLSLINCLUDE"), ESearchCase::IgnoreCase)
						? TEXT("ENDHLSL")
						: nullptr;
			if (Terminator)
			{
				const int32 Close = FindShaderLabIdentifierOutsideLiterals(Body, Terminator, End);
				Index = Close == INDEX_NONE ? Body.Len() : Close + FCString::Strlen(Terminator);
				OutCommands.AppendChar(TEXT(' '));
				continue;
			}
			int32 Next = End;
			while (Next < Body.Len() && FChar::IsWhitespace(Body[Next]))
			{
				++Next;
			}
			if (Next < Body.Len() && Body[Next] == TEXT('{'))
			{
				const int32 Close = FindMatchingShaderLabBrace(Body, Next);
				if (Close == INDEX_NONE)
				{
					return;
				}
				OutBlocks.Add({Word, Body.Mid(Next + 1, Close - Next - 1)});
				Index = Close + 1;
				OutCommands.AppendChar(TEXT(' '));
				continue;
			}
			OutCommands += Word;
			Index = End;
			continue;
		}
		if (Character == TEXT('{'))
		{
			const int32 Close = FindMatchingShaderLabBrace(Body, Index);
			Index = Close == INDEX_NONE ? Body.Len() : Close + 1;
			continue;
		}
		OutCommands.AppendChar(Character);
		++Index;
	}
}

FString FindShaderLabTag(const FString& TagsBody, const TCHAR* Key)
{
	FRegexMatcher Matcher(
		FRegexPattern(FString::Printf(TEXT("\"%s\"\\s*=\\s*\"([^\"]*)\""), Key), ERegexPatternFlags::CaseInsensitive),
		TagsBody);
	return Matcher.FindNext() ? Matcher.GetCaptureGroup(1).TrimStartAndEnd() : FString();
}

/** Reads one render-state command; a later block's command overrides an earlier one. */
void ApplyShaderLabCommands(const FString& Commands, FUnityShaderRenderStateSource& State)
{
	const FString Value = TEXT("(\\[[^\\]]+\\]|[A-Za-z]+)");
	for (const TPair<const TCHAR*, FString*>& Command : {
			TPair<const TCHAR*, FString*>(TEXT("Cull"), &State.Cull),
			TPair<const TCHAR*, FString*>(TEXT("ZWrite"), &State.ZWrite),
			TPair<const TCHAR*, FString*>(TEXT("ZTest"), &State.ZTest)})
	{
		FRegexMatcher Matcher(
			FRegexPattern(FString::Printf(TEXT("\\b%s\\s+"), Command.Key) + Value, ERegexPatternFlags::CaseInsensitive),
			Commands);
		if (Matcher.FindNext())
		{
			*Command.Value = Matcher.GetCaptureGroup(1);
		}
	}
	// Per-target "Blend N src dst" applies its first target like a plain Blend.
	FRegexMatcher Blend(
		FRegexPattern(TEXT("\\bBlend\\s+(?:\\d+\\s+)?") + Value + TEXT("(?:[ \\t]+") + Value + TEXT(")?"), ERegexPatternFlags::CaseInsensitive),
		Commands);
	if (Blend.FindNext())
	{
		const FString Source = Blend.GetCaptureGroup(1);
		const FString Destination = Blend.GetCaptureGroup(2);
		State.Blend = Destination.IsEmpty() ? Source : Source + TEXT(" ") + Destination;
	}
}

bool IsForwardLightMode(const FString& LightMode)
{
	return LightMode.Equals(TEXT("ForwardBase"), ESearchCase::IgnoreCase) ||
		LightMode.Equals(TEXT("UniversalForward"), ESearchCase::IgnoreCase);
}

/** Outline, depth-only and back-face pre-passes draw with their own state, not the surface's. */
bool IsAuxiliaryPass(const FString& Commands)
{
	for (const TCHAR* Pattern : {
			TEXT("\\bName\\s+\"[^\"]*outline[^\"]*\""),
			TEXT("\\bColorMask\\s+0\\b"),
			TEXT("\\bCull\\s+Front\\b")})
	{
		FRegexMatcher Matcher(FRegexPattern(Pattern, ERegexPatternFlags::CaseInsensitive), Commands);
		if (Matcher.FindNext())
		{
			return true;
		}
	}
	return false;
}

bool IsAuxiliaryLightMode(const FString& LightMode)
{
	for (const TCHAR* Auxiliary : {TEXT("ShadowCaster"), TEXT("Meta"), TEXT("DepthOnly"), TEXT("DepthNormals"), TEXT("MotionVectors"), TEXT("ForwardAdd")})
	{
		if (LightMode.Equals(Auxiliary, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}
}

FUnityShaderRenderStateSource ParseUnityShaderRenderState(const FString& ShaderSource)
{
	FUnityShaderRenderStateSource State;
	const FString Code = StripUnityShaderComments(ShaderSource);
	const FString SubShaderIdentifier = TEXT("SubShader");
	const int32 SubShaderIndex = FindShaderLabIdentifierOutsideLiterals(Code, SubShaderIdentifier);
	if (SubShaderIndex == INDEX_NONE)
	{
		return State;
	}
	int32 OpeningBrace = SubShaderIndex + SubShaderIdentifier.Len();
	while (OpeningBrace < Code.Len() && FChar::IsWhitespace(Code[OpeningBrace]))
	{
		++OpeningBrace;
	}
	const int32 ClosingBrace = FindMatchingShaderLabBrace(Code, OpeningBrace);
	if (ClosingBrace == INDEX_NONE)
	{
		return State;
	}

	FString SubShaderCommands;
	TArray<FShaderLabBlock> Blocks;
	SplitShaderLabBody(Code.Mid(OpeningBrace + 1, ClosingBrace - OpeningBrace - 1), SubShaderCommands, Blocks);
	// The surface's state comes from its forward pass, then any other main pass, then an auxiliary pass.
	FString PassCommands;
	int32 BestRank = MAX_int32;
	for (const FShaderLabBlock& Block : Blocks)
	{
		if (Block.Keyword.Equals(TEXT("Tags"), ESearchCase::IgnoreCase))
		{
			State.RenderType = FindShaderLabTag(Block.Body, TEXT("RenderType"));
			continue;
		}
		if (!Block.Keyword.Equals(TEXT("Pass"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		FString Commands;
		TArray<FShaderLabBlock> PassBlocks;
		SplitShaderLabBody(Block.Body, Commands, PassBlocks);
		FString LightMode;
		for (const FShaderLabBlock& PassBlock : PassBlocks)
		{
			if (PassBlock.Keyword.Equals(TEXT("Tags"), ESearchCase::IgnoreCase))
			{
				LightMode = FindShaderLabTag(PassBlock.Body, TEXT("LightMode"));
			}
		}
		if (IsAuxiliaryLightMode(LightMode))
		{
			continue;
		}
		const int32 Rank = IsAuxiliaryPass(Commands) ? 2 : IsForwardLightMode(LightMode) ? 0 : 1;
		if (Rank < BestRank)
		{
			BestRank = Rank;
			PassCommands = MoveTemp(Commands);
		}
	}
	ApplyShaderLabCommands(SubShaderCommands, State);
	ApplyShaderLabCommands(PassCommands, State);
	return State;
}

namespace
{
enum class EUnityMaterialSection
{
	None,
	ValidKeywords,
	InvalidKeywords,
	DisabledShaderPasses,
	StringTags,
	TexEnvs,
	Floats,
	Colors
};

int32 GetUnityMaterialLineIndent(const FString& Line)
{
	int32 Indent = 0;
	while (Indent < Line.Len() && (Line[Indent] == TEXT(' ') || Line[Indent] == TEXT('\t')))
	{
		++Indent;
	}
	return Indent;
}

/** The decoded key of a "- key: value" or "- key:" sequence entry. */
FString GetUnityMaterialEntryKey(const FString& Trimmed)
{
	if (!Trimmed.StartsWith(TEXT("- ")))
	{
		return FString();
	}
	const FString Entry = Trimmed.RightChop(2).TrimStart();
	int32 ColonIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Entry.Len(); ++Index)
	{
		if (Entry[Index] == TEXT(':') &&
			(Index + 1 == Entry.Len() || FChar::IsWhitespace(Entry[Index + 1])))
		{
			ColonIndex = Index;
			break;
		}
	}
	return ColonIndex == INDEX_NONE
		? FString()
		: DecodeUnityYamlScalar(Entry.Left(ColonIndex));
}

/** The text after "key:" on a "- key: value" or "key: value" line. */
FString GetUnityMaterialEntryValue(const FString& Trimmed)
{
	FString Entry = Trimmed.StartsWith(TEXT("- ")) ? Trimmed.RightChop(2) : Trimmed;
	for (int32 Index = 0; Index < Entry.Len(); ++Index)
	{
		if (Entry[Index] == TEXT(':') &&
			(Index + 1 == Entry.Len() || FChar::IsWhitespace(Entry[Index + 1])))
		{
			return Entry.Mid(Index + 1).TrimStartAndEnd();
		}
	}
	return FString();
}

void ParseUnityMaterialDocumentLines(
	const TArray<FString>& Lines,
	FUnityMaterialData& Material)
{
	EUnityMaterialSection Section = EUnityMaterialSection::None;
	int32 SectionIndent = 0;
	FString CurrentTexKey;
	FString CurrentStringTagKey;
	// serializedVersion 2 entries: "- first: {name: _Key}" or "- first:" followed
	// by "name: _Key", then "second: value" (or a "second:" block for TexEnvs).
	bool bPendingV2Name = false;
	FString V2Key;

	auto BeginSection = [&](EUnityMaterialSection NewSection, int32 Indent)
	{
		Section = NewSection;
		SectionIndent = Indent;
		CurrentTexKey.Reset();
		CurrentStringTagKey.Reset();
		bPendingV2Name = false;
		V2Key.Reset();
	};
	auto SetV2Key = [&](const FString& Key)
	{
		V2Key = Key;
		bPendingV2Name = false;
		if (Section == EUnityMaterialSection::TexEnvs && !V2Key.IsEmpty())
		{
			CurrentTexKey = V2Key;
			Material.Textures.FindOrAdd(CurrentTexKey);
		}
	};

	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}
		const int32 Indent = GetUnityMaterialLineIndent(Line);
		const bool bSequenceEntry = Trimmed.StartsWith(TEXT("- ")) || Trimmed == TEXT("-");
		// Unity writes block sequences at their key's indentation; any other line
		// at or left of the section key ends the section.
		if (Section != EUnityMaterialSection::None &&
			Indent <= SectionIndent &&
			!bSequenceEntry)
		{
			BeginSection(EUnityMaterialSection::None, 0);
		}

		if (Section == EUnityMaterialSection::None ||
			(!bSequenceEntry && Indent <= SectionIndent))
		{
			FString ValueText;
			if (ExtractInlineValue(Trimmed, TEXT("m_Name"), ValueText) && Trimmed.StartsWith(TEXT("m_Name:")))
			{
				const FString Name = DecodeUnityYamlScalar(ValueText);
				if (!Name.IsEmpty())
				{
					Material.Name = Name;
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_Shader:")))
			{
				const FUnityObjectRefLite ShaderRef = ParseUnityObjectRef(Trimmed);
				Material.ShaderGuid = ShaderRef.Guid;
				Material.ShaderFileId = ShaderRef.FileId;
			}
			else if (Trimmed.StartsWith(TEXT("m_Parent:")))
			{
				Material.ParentRef = ParseUnityObjectRef(Trimmed);
			}
			else if (Trimmed.StartsWith(TEXT("m_ShaderKeywords:")))
			{
				// Unity 2022.3 reads m_ShaderKeywords up to Material serializedVersion 7 and
				// m_ValidKeywords / m_InvalidKeywords from 8. The lists win here when present, which agrees
				// for the files Unity 2022.3 writes and for every scanned package: none carries both.
				ExtractInlineValue(Trimmed, TEXT("m_ShaderKeywords"), Material.ShaderKeywords);
				Material.ShaderKeywords = DecodeUnityYamlScalar(Material.ShaderKeywords);
				if (!Material.bHasValidShaderKeywordsList)
				{
					ParseUnityShaderKeywordText(Material.ValidShaderKeywords, Material.ShaderKeywords);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_ValidKeywords:")))
			{
				BeginSection(EUnityMaterialSection::ValidKeywords, Indent);
				Material.bHasValidShaderKeywordsList = true;
				Material.ValidShaderKeywords.Reset();
				if (ExtractInlineValue(Trimmed, TEXT("m_ValidKeywords"), ValueText))
				{
					ParseUnityShaderKeywordText(Material.ValidShaderKeywords, ValueText);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_InvalidKeywords:")))
			{
				BeginSection(EUnityMaterialSection::InvalidKeywords, Indent);
				if (ExtractInlineValue(Trimmed, TEXT("m_InvalidKeywords"), ValueText))
				{
					ParseUnityShaderKeywordText(Material.InvalidShaderKeywords, ValueText);
				}
			}
			else if (Trimmed.StartsWith(TEXT("disabledShaderPasses:")) || Trimmed.StartsWith(TEXT("m_DisabledShaderPasses:")))
			{
				BeginSection(EUnityMaterialSection::DisabledShaderPasses, Indent);
				if (ExtractInlineValue(Trimmed, TEXT("disabledShaderPasses"), ValueText) ||
					ExtractInlineValue(Trimmed, TEXT("m_DisabledShaderPasses"), ValueText))
				{
					ParseUnityDisabledShaderPassText(Material, ValueText);
				}
			}
			else if (Trimmed.StartsWith(TEXT("stringTagMap:")) || Trimmed.StartsWith(TEXT("m_StringTagMap:")))
			{
				BeginSection(EUnityMaterialSection::StringTags, Indent);
				if (ExtractInlineValue(Trimmed, TEXT("stringTagMap"), ValueText) ||
					ExtractInlineValue(Trimmed, TEXT("m_StringTagMap"), ValueText))
				{
					ParseUnityStringTagText(Material, ValueText);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_CustomRenderQueue:")))
			{
				if (ExtractInlineValue(Trimmed, TEXT("m_CustomRenderQueue"), ValueText))
				{
					Material.CustomRenderQueue = FCString::Atoi(*ValueText);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_TexEnvs:")))
			{
				BeginSection(EUnityMaterialSection::TexEnvs, Indent);
			}
			else if (Trimmed.StartsWith(TEXT("m_Floats:")) || Trimmed.StartsWith(TEXT("m_Ints:")))
			{
				BeginSection(EUnityMaterialSection::Floats, Indent);
			}
			else if (Trimmed.StartsWith(TEXT("m_Colors:")))
			{
				BeginSection(EUnityMaterialSection::Colors, Indent);
			}
			continue;
		}

		switch (Section)
		{
		case EUnityMaterialSection::ValidKeywords:
			if (bSequenceEntry) { AddUnityShaderKeyword(Material.ValidShaderKeywords, Trimmed); }
			break;
		case EUnityMaterialSection::InvalidKeywords:
			if (bSequenceEntry) { AddUnityShaderKeyword(Material.InvalidShaderKeywords, Trimmed); }
			break;
		case EUnityMaterialSection::DisabledShaderPasses:
			if (bSequenceEntry) { AddUnityDisabledShaderPass(Material, Trimmed); }
			break;
		case EUnityMaterialSection::StringTags:
		{
			FString ValueText;
			const FString Entry = bSequenceEntry ? Trimmed.RightChop(2).TrimStart() : Trimmed;
			if (ExtractInlineValue(Entry, TEXT("first"), ValueText) && Entry.StartsWith(TEXT("first:")))
			{
				CurrentStringTagKey = NormalizeUnityMaterialToken(ValueText, false);
			}
			else if (ExtractInlineValue(Entry, TEXT("second"), ValueText) &&
				Entry.StartsWith(TEXT("second:")) &&
				!CurrentStringTagKey.IsEmpty())
			{
				AddUnityStringTag(Material, CurrentStringTagKey, ValueText);
				CurrentStringTagKey.Reset();
			}
			else
			{
				FString Key;
				FString Value;
				if (ParseUnityStringTagLine(Entry, Key, Value))
				{
					AddUnityStringTag(Material, Key, Value);
				}
			}
			break;
		}
		case EUnityMaterialSection::TexEnvs:
		case EUnityMaterialSection::Floats:
		case EUnityMaterialSection::Colors:
		{
			if (bSequenceEntry)
			{
				const FString Key = GetUnityMaterialEntryKey(Trimmed);
				CurrentTexKey.Reset();
				V2Key.Reset();
				bPendingV2Name = false;
				if (Key == TEXT("first"))
				{
					// serializedVersion 2.
					const FString Inline = GetUnityMaterialEntryValue(Trimmed);
					FString Name;
					if (!Inline.IsEmpty() && ExtractInlineMapValue(Inline, TEXT("name"), Name))
					{
						SetV2Key(DecodeUnityYamlScalar(Name));
					}
					else
					{
						bPendingV2Name = true;
					}
					break;
				}
				if (Key.IsEmpty())
				{
					break;
				}
				const FString Value = GetUnityMaterialEntryValue(Trimmed);
				if (Section == EUnityMaterialSection::TexEnvs)
				{
					CurrentTexKey = Key;
					Material.Textures.FindOrAdd(CurrentTexKey);
				}
				else if (Section == EUnityMaterialSection::Floats)
				{
					Material.Floats.Add(Key, ParseFloatValue(Value, 0.0f));
				}
				else
				{
					Material.Colors.Add(Key, ParseUnityColor(Value));
				}
				break;
			}

			FString ValueText;
			if (bPendingV2Name && Trimmed.StartsWith(TEXT("name:")) &&
				ExtractInlineValue(Trimmed, TEXT("name"), ValueText))
			{
				SetV2Key(DecodeUnityYamlScalar(ValueText));
				break;
			}
			if (!V2Key.IsEmpty() && Trimmed.StartsWith(TEXT("second:")))
			{
				const FString Value = GetUnityMaterialEntryValue(Trimmed);
				if (Section == EUnityMaterialSection::Floats)
				{
					Material.Floats.Add(V2Key, ParseFloatValue(Value, 0.0f));
				}
				else if (Section == EUnityMaterialSection::Colors)
				{
					Material.Colors.Add(V2Key, ParseUnityColor(Value));
				}
				break;
			}
			if (Section == EUnityMaterialSection::TexEnvs && !CurrentTexKey.IsEmpty())
			{
				FUnityTexEnvLite& TexEnv = Material.Textures.FindOrAdd(CurrentTexKey);
				if (Trimmed.StartsWith(TEXT("m_Texture:")))
				{
					TexEnv.Texture = ParseUnityObjectRef(Trimmed);
				}
				else if (Trimmed.StartsWith(TEXT("m_Scale:")))
				{
					TexEnv.Scale = ParseUnityVector2(Trimmed, FVector2f(1.0f, 1.0f));
				}
				else if (Trimmed.StartsWith(TEXT("m_Offset:")))
				{
					TexEnv.Offset = ParseUnityVector2(Trimmed, FVector2f::ZeroVector);
				}
			}
			break;
		}
		default:
			break;
		}
	}
}

bool IsUnityBinarySerializedFile(const TArray<uint8>& Bytes)
{
	// Text-serialized assets start with "%YAML"; binary ones with a header.
	static const char YamlTag[] = "%YAML";
	int32 Start = 0;
	if (Bytes.Num() >= 3 && Bytes[0] == 0xEF && Bytes[1] == 0xBB && Bytes[2] == 0xBF)
	{
		Start = 3;
	}
	if (Bytes.Num() - Start < 5)
	{
		return false;
	}
	return FMemory::Memcmp(Bytes.GetData() + Start, YamlTag, 5) != 0 &&
		Bytes.Find(0) != INDEX_NONE;
}
}

bool UnityAssetContainsMaterialDocument(const FUnityPackageFileEntry& Entry)
{
	if (!Entry.bHasAsset)
	{
		return false;
	}
	if (Entry.Extension == TEXT("mat"))
	{
		return true;
	}
	if (Entry.Extension != TEXT("asset"))
	{
		return false;
	}
	static const char Header[] = "--- !u!21 ";
	const int32 HeaderLen = UE_ARRAY_COUNT(Header) - 1;
	const uint8* Data = Entry.AssetBytes.GetData();
	for (int32 Index = 0; Index + HeaderLen <= Entry.AssetBytes.Num(); ++Index)
	{
		if (Data[Index] == '-' && FMemory::Memcmp(Data + Index, Header, HeaderLen) == 0)
		{
			return true;
		}
	}
	return false;
}

void ParseUnityMaterial(FlilToonUnityPackageImportContext& Context, FUnityPackageFileEntry& Entry)
{
	if (IsUnityBinarySerializedFile(Entry.AssetBytes))
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityMaterialBinarySerialized"),
			FString::Printf(
				TEXT("%s is a binary-serialized Unity asset; only text (YAML) serialization can be read. Its Materials were not imported."),
				*Entry.UnityPath),
			Entry.UnityGuid,
			Entry.UnityPath);
		return;
	}

	const FString Text = BytesToString(Entry.AssetBytes);
	if (Text.IsEmpty())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityMaterialEmpty"),
			FString::Printf(TEXT("%s has no text; no Material was imported."), *Entry.UnityPath),
			Entry.UnityGuid,
			Entry.UnityPath);
		return;
	}

	TArray<FUnityYamlDocument> Documents;
	SplitUnityYamlDocuments(Text, Documents);
	int32 MaterialCount = 0;
	for (const FUnityYamlDocument& Document : Documents)
	{
		if (Document.ClassId != 21 || Document.bStripped)
		{
			continue;
		}

		FUnityMaterialData Material;
		Material.Source = &Entry;
		Material.UnityFileId = Document.FileId;
		Material.Name = FPaths::GetBaseFilename(Entry.UnityPath);

		TArray<FString> Lines;
		TArray<int32> UnterminatedLines;
		SplitUnityYamlLogicalLines(FString(Document.Body), Lines, &UnterminatedLines);
		if (!UnterminatedLines.IsEmpty())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityYamlUnsupportedSyntax"),
				FString::Printf(
					TEXT("%s (Material fileID %lld): %d quoted value(s) or flow collection(s) are not closed; they were read line by line."),
					*Entry.UnityPath,
					Document.FileId,
					UnterminatedLines.Num()),
				Entry.UnityGuid,
				Entry.UnityPath);
		}
		ParseUnityMaterialDocumentLines(Lines, Material);
		ResolveUnityMaterialShader(Context, Material);
		Context.UnityMaterials.Add(MoveTemp(Material));
		++MaterialCount;
	}

	if (MaterialCount == 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityMaterialDocumentMissing"),
			FString::Printf(TEXT("%s has no Material document (class 21); no Material was imported."), *Entry.UnityPath),
			Entry.UnityGuid,
			Entry.UnityPath);
	}
}


void ResolveUnityMaterialVariants(FlilToonUnityPackageImportContext& Context)
{
	TArray<FUnityMaterialData>& Materials = Context.UnityMaterials;
	TMap<FString, int32> IndexByObject;
	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		const FUnityMaterialData& Material = Materials[Index];
		if (Material.Source && !Material.bGeneratedByModelImporter)
		{
			IndexByObject.Add(
				FString::Printf(TEXT("%s:%lld"), *Material.Source->UnityGuid.ToLower(), Material.UnityFileId),
				Index);
		}
	}

	enum class EState : uint8 { Pending, Resolving, Done };
	TArray<EState> States;
	States.Init(EState::Pending, Materials.Num());
	auto Diagnose = [&Context, &Materials](int32 Index, const TCHAR* Code, const FString& Message)
	{
		const FUnityMaterialData& Material = Materials[Index];
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			Code,
			Message,
			Material.Source ? Material.Source->UnityGuid : FString(),
			Material.Source ? Material.Source->UnityPath : FString());
	};

	TFunction<void(int32)> Resolve = [&](int32 Index)
	{
		if (States[Index] != EState::Pending)
		{
			return;
		}
		FUnityMaterialData& Child = Materials[Index];
		if (!Child.ParentRef.IsValid())
		{
			States[Index] = EState::Done;
			return;
		}
		States[Index] = EState::Resolving;
		const int32* ParentIndex = IndexByObject.Find(FString::Printf(
			TEXT("%s:%lld"),
			*Child.ParentRef.Guid.ToLower(),
			Child.ParentRef.FileId));
		if (!ParentIndex)
		{
			Diagnose(
				Index,
				TEXT("UnityMaterialVariantParentMissing"),
				FString::Printf(
					TEXT("Material Variant %s: its parent (guid %s, fileID %lld) is not in the package. Only the values the Variant saves itself were used."),
					*Child.Name,
					*Child.ParentRef.Guid,
					Child.ParentRef.FileId));
			States[Index] = EState::Done;
			return;
		}
		Resolve(*ParentIndex);
		if (States[*ParentIndex] != EState::Done)
		{
			Diagnose(
				Index,
				TEXT("UnityMaterialVariantCycle"),
				FString::Printf(
					TEXT("Material Variant %s is part of a parent cycle. Only the values it saves itself were used."),
					*Child.Name));
			States[Index] = EState::Done;
			return;
		}

		const FUnityMaterialData& Parent = Materials[*ParentIndex];
		int32 Inherited = 0;
		// A Variant renders with its parent's shader (measured in Unity 2022.3, which also re-saves the
		// parent's shader into the Variant). Only an empty one is
		// filled here: a Variant naming another shader keeps it.
		if (Child.ShaderGuid.IsEmpty() && !Parent.ShaderGuid.IsEmpty())
		{
			Child.ShaderGuid = Parent.ShaderGuid;
			Child.ShaderFileId = Parent.ShaderFileId;
			ResolveUnityMaterialShader(Context, Child);
		}
		// A saved property the Variant does not save comes from the parent, and so does the render
		// queue while the Variant's is -1. Keywords, override tags and disabled passes are the
		// Variant's own lists, even when they are empty.
		for (const TPair<FString, FUnityTexEnvLite>& Pair : Parent.Textures)
		{
			if (!Child.Textures.Contains(Pair.Key)) { Child.Textures.Add(Pair.Key, Pair.Value); ++Inherited; }
		}
		for (const TPair<FString, float>& Pair : Parent.Floats)
		{
			if (!Child.Floats.Contains(Pair.Key)) { Child.Floats.Add(Pair.Key, Pair.Value); ++Inherited; }
		}
		for (const TPair<FString, FLinearColor>& Pair : Parent.Colors)
		{
			if (!Child.Colors.Contains(Pair.Key)) { Child.Colors.Add(Pair.Key, Pair.Value); ++Inherited; }
		}
		if (Child.CustomRenderQueue < 0)
		{
			Child.CustomRenderQueue = Parent.CustomRenderQueue;
		}
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityMaterialVariantResolved"),
			FString::Printf(
				TEXT("Material Variant %s inherits %d saved value(s) from %s."),
				*Child.Name,
				Inherited,
				*Parent.Name),
			Child.Source ? Child.Source->UnityGuid : FString(),
			Child.Source ? Child.Source->UnityPath : FString());
		States[Index] = EState::Done;
	};

	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		Resolve(Index);
	}
}
