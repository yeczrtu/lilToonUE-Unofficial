#include "UnitylilToonShaders.h"

#include "UnityYamlPrimitives.h"

namespace
{
#include "UnitylilToonShaders.generated.inl"

FString StripShaderLabComments(const FString& Text)
{
	FString Out;
	Out.Reserve(Text.Len());
	bool bString = false;
	bool bLine = false;
	bool bBlock = false;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const TCHAR C = Text[Index];
		const TCHAR N = Index + 1 < Text.Len() ? Text[Index + 1] : TEXT('\0');
		if (bLine)
		{
			if (C == TEXT('\n'))
			{
				bLine = false;
				Out.AppendChar(C);
			}
			continue;
		}
		if (bBlock)
		{
			if (C == TEXT('*') && N == TEXT('/'))
			{
				bBlock = false;
				++Index;
				Out.AppendChar(TEXT(' '));
			}
			else if (C == TEXT('\n'))
			{
				Out.AppendChar(C);
			}
			continue;
		}
		if (bString)
		{
			Out.AppendChar(C);
			if (C == TEXT('\\') && N != TEXT('\0'))
			{
				Out.AppendChar(N);
				++Index;
			}
			else if (C == TEXT('"') || C == TEXT('\n'))
			{
				bString = false;
			}
			continue;
		}
		if (C == TEXT('/') && N == TEXT('/'))
		{
			bLine = true;
			++Index;
			continue;
		}
		if (C == TEXT('/') && N == TEXT('*'))
		{
			bBlock = true;
			++Index;
			continue;
		}
		if (C == TEXT('"'))
		{
			bString = true;
		}
		Out.AppendChar(C);
	}
	return Out;
}

struct FShaderLabToken
{
	enum class EKind : uint8
	{
		Word,
		String,
		Punct,
		Program
	};
	EKind Kind = EKind::Word;
	FString Value;
};

bool IsShaderLabWordChar(const TCHAR C)
{
	return FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('.') || C == TEXT('+') || C == TEXT('-') || C == TEXT('#');
}

bool StartsWithWord(const FString& Code, const int32 Index, const TCHAR* Word)
{
	const int32 Length = FCString::Strlen(Word);
	if (FCString::Strncmp(*Code + Index, Word, Length) != 0)
	{
		return false;
	}
	return Index + Length >= Code.Len() || !IsShaderLabWordChar(Code[Index + Length]);
}

/** Words, strings and punctuation; an HLSL/CG program block becomes one Program token. */
bool TokenizeShaderLab(const FString& Code, TArray<FShaderLabToken>& OutTokens, FString& OutError)
{
	static const TCHAR* const ProgramWords[] = {TEXT("HLSLPROGRAM"), TEXT("HLSLINCLUDE"), TEXT("CGPROGRAM"), TEXT("CGINCLUDE")};
	int32 Index = 0;
	while (Index < Code.Len())
	{
		const TCHAR C = Code[Index];
		if (FChar::IsWhitespace(C))
		{
			++Index;
			continue;
		}
		if (C == TEXT('"'))
		{
			FShaderLabToken Token;
			Token.Kind = FShaderLabToken::EKind::String;
			int32 End = Index + 1;
			while (End < Code.Len() && Code[End] != TEXT('"'))
			{
				if (Code[End] == TEXT('\\') && End + 1 < Code.Len())
				{
					Token.Value.AppendChar(Code[End + 1]);
					End += 2;
					continue;
				}
				Token.Value.AppendChar(Code[End++]);
			}
			OutTokens.Add(MoveTemp(Token));
			Index = End + 1;
			continue;
		}
		bool bProgram = false;
		for (const TCHAR* Word : ProgramWords)
		{
			if (!StartsWithWord(Code, Index, Word))
			{
				continue;
			}
			const TCHAR* EndWord = Word[0] == TEXT('H') ? TEXT("ENDHLSL") : TEXT("ENDCG");
			int32 Search = Index + FCString::Strlen(Word);
			int32 Found = INDEX_NONE;
			while (Search < Code.Len())
			{
				const int32 Candidate = Code.Find(EndWord, ESearchCase::CaseSensitive, ESearchDir::FromStart, Search);
				if (Candidate == INDEX_NONE)
				{
					break;
				}
				const bool bStartBoundary = Candidate == 0 || !IsShaderLabWordChar(Code[Candidate - 1]);
				if (bStartBoundary && StartsWithWord(Code, Candidate, EndWord))
				{
					Found = Candidate;
					break;
				}
				Search = Candidate + 1;
			}
			if (Found == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("%s has no %s"), Word, EndWord);
				return false;
			}
			FShaderLabToken Token;
			Token.Kind = FShaderLabToken::EKind::Program;
			Token.Value = Code.Mid(Index, Found - Index);
			OutTokens.Add(MoveTemp(Token));
			Index = Found + FCString::Strlen(EndWord);
			bProgram = true;
			break;
		}
		if (bProgram)
		{
			continue;
		}
		if (IsShaderLabWordChar(C))
		{
			int32 End = Index;
			while (End < Code.Len() && IsShaderLabWordChar(Code[End]))
			{
				++End;
			}
			FShaderLabToken Token;
			Token.Kind = FShaderLabToken::EKind::Word;
			Token.Value = Code.Mid(Index, End - Index);
			OutTokens.Add(MoveTemp(Token));
			Index = End;
			continue;
		}
		FShaderLabToken Token;
		Token.Kind = FShaderLabToken::EKind::Punct;
		Token.Value = FString(1, &C);
		OutTokens.Add(MoveTemp(Token));
		++Index;
	}
	return true;
}

bool IsPunct(const TArray<FShaderLabToken>& Tokens, const int32 Index, const TCHAR* Value)
{
	return Tokens.IsValidIndex(Index) && Tokens[Index].Kind == FShaderLabToken::EKind::Punct && Tokens[Index].Value == Value;
}

bool IsWord(const TArray<FShaderLabToken>& Tokens, const int32 Index, const TCHAR* Value)
{
	return Tokens.IsValidIndex(Index) && Tokens[Index].Kind == FShaderLabToken::EKind::Word && Tokens[Index].Value == Value;
}

/** Index after the brace block opening at Tokens[Open], or INDEX_NONE. */
int32 SkipBlock(const TArray<FShaderLabToken>& Tokens, const int32 Open)
{
	if (!IsPunct(Tokens, Open, TEXT("{")))
	{
		return INDEX_NONE;
	}
	int32 Depth = 0;
	for (int32 Index = Open; Index < Tokens.Num(); ++Index)
	{
		if (Tokens[Index].Kind != FShaderLabToken::EKind::Punct)
		{
			continue;
		}
		if (Tokens[Index].Value == TEXT("{"))
		{
			++Depth;
		}
		else if (Tokens[Index].Value == TEXT("}") && --Depth == 0)
		{
			return Index + 1;
		}
	}
	return INDEX_NONE;
}

int32 ReadTags(const TArray<FShaderLabToken>& Tokens, const int32 Open, TMap<FString, FString>& OutTags)
{
	const int32 End = SkipBlock(Tokens, Open);
	if (End == INDEX_NONE)
	{
		return INDEX_NONE;
	}
	for (int32 Index = Open + 1; Index + 2 < End; ++Index)
	{
		if (Tokens[Index].Kind == FShaderLabToken::EKind::String && IsPunct(Tokens, Index + 1, TEXT("=")) &&
			Tokens[Index + 2].Kind == FShaderLabToken::EKind::String)
		{
			OutTags.Add(Tokens[Index].Value, Tokens[Index + 2].Value);
			Index += 2;
		}
	}
	return End;
}

uint32 DefineBit(const FString& Name)
{
	static const TMap<FString, uint32> Bits = {
		{TEXT("LIL_OUTLINE"), UnitylilToonDefine::OUTLINE},
		{TEXT("LIL_FUR"), UnitylilToonDefine::FUR},
		{TEXT("LIL_FUR_PRE"), UnitylilToonDefine::FUR_PRE},
		{TEXT("LIL_TRANSPARENT_PRE"), UnitylilToonDefine::TRANSPARENT_PRE},
		{TEXT("LIL_GEM"), UnitylilToonDefine::GEM},
		{TEXT("LIL_GEM_PRE"), UnitylilToonDefine::GEM_PRE},
		{TEXT("LIL_REFRACTION"), UnitylilToonDefine::REFRACTION},
		{TEXT("LIL_REFRACTION_BLUR2"), UnitylilToonDefine::REFRACTION_BLUR2},
		{TEXT("LIL_FAKESHADOW"), UnitylilToonDefine::FAKESHADOW},
		{TEXT("LIL_LITE"), UnitylilToonDefine::LITE},
		{TEXT("LIL_TESSELLATION"), UnitylilToonDefine::TESSELLATION},
		{TEXT("LIL_MULTI"), UnitylilToonDefine::MULTI},
		{TEXT("LIL_PASS_FORWARD"), UnitylilToonDefine::PASS_FORWARD},
		{TEXT("LIL_PASS_FORWARDADD"), UnitylilToonDefine::PASS_FORWARDADD},
		{TEXT("LIL_PASS_SHADOWCASTER"), UnitylilToonDefine::PASS_SHADOWCASTER},
		{TEXT("LIL_PASS_META"), UnitylilToonDefine::PASS_META},
		{TEXT("LIL_BAKER"), UnitylilToonDefine::BAKER}};
	const uint32* Bit = Bits.Find(Name);
	return Bit ? *Bit : 0u;
}

/** "#define LIL_X [value]" lines of a program block; lilToon 2.3.4 defines its modes unconditionally. */
void ReadProgramDefines(const FString& Program, uint32& InOutDefines, int32& InOutRender)
{
	TArray<FString> Lines;
	Program.ParseIntoArrayLines(Lines, false);
	for (FString Line : Lines)
	{
		Line.TrimStartAndEndInline();
		if (!Line.StartsWith(TEXT("#")))
		{
			continue;
		}
		Line.RightChopInline(1);
		Line.TrimStartInline();
		if (!Line.StartsWith(TEXT("define")) || Line.Len() < 7 || !FChar::IsWhitespace(Line[6]))
		{
			continue;
		}
		Line.RightChopInline(6);
		TArray<FString> Parts;
		Line.ParseIntoArrayWS(Parts);
		if (Parts.IsEmpty() || !Parts[0].StartsWith(TEXT("LIL_")))
		{
			continue;
		}
		if (Parts[0] == TEXT("LIL_RENDER"))
		{
			int32 Value = INDEX_NONE;
			if (Parts.Num() > 1 && LexTryParseString(Value, *Parts[1]))
			{
				InOutRender = Value;
			}
			continue;
		}
		InOutDefines |= DefineBit(Parts[0]);
	}
}

int32 ParseUnityQueueTag(const FString& Text)
{
	FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		return 2000;
	}
	int32 Number = 0;
	if (Trimmed.IsNumeric() && LexTryParseString(Number, *Trimmed))
	{
		return Number;
	}
	int32 Sign = 0;
	int32 SignIndex = INDEX_NONE;
	if (Trimmed.FindChar(TEXT('+'), SignIndex))
	{
		Sign = 1;
	}
	else if (Trimmed.FindChar(TEXT('-'), SignIndex))
	{
		Sign = -1;
	}
	const FString Base = (SignIndex == INDEX_NONE ? Trimmed : Trimmed.Left(SignIndex)).TrimStartAndEnd();
	int32 Offset = 0;
	if (SignIndex != INDEX_NONE)
	{
		LexTryParseString(Offset, *Trimmed.Mid(SignIndex + 1).TrimStartAndEnd());
	}
	static const TMap<FString, int32> Bases = {
		{TEXT("background"), 1000}, {TEXT("geometry"), 2000}, {TEXT("alphatest"), 2450},
		{TEXT("geometrylast"), 2500}, {TEXT("transparent"), 3000}, {TEXT("overlay"), 4000}};
	const int32* Found = Bases.Find(Base.ToLower());
	return (Found ? *Found : 2000) + Sign * Offset;
}

struct FParsedPassState
{
	uint32 Defines = 0;
	int32 Render = INDEX_NONE;
};

int32 ReadPassBlock(const TArray<FShaderLabToken>& Tokens, const int32 Open, const FParsedPassState& Inherited, FUnitylilToonPassInfo& OutPass)
{
	const int32 End = SkipBlock(Tokens, Open);
	if (End == INDEX_NONE)
	{
		return INDEX_NONE;
	}
	OutPass.Defines = Inherited.Defines;
	OutPass.Render = Inherited.Render;
	for (int32 Index = Open + 1; Index < End - 1;)
	{
		const FShaderLabToken& Token = Tokens[Index];
		if (IsWord(Tokens, Index, TEXT("Name")) && Tokens.IsValidIndex(Index + 1) && Tokens[Index + 1].Kind == FShaderLabToken::EKind::String)
		{
			OutPass.Name = Tokens[Index + 1].Value.ToUpper();
			Index += 2;
			continue;
		}
		if (IsWord(Tokens, Index, TEXT("Tags")))
		{
			TMap<FString, FString> Tags;
			const int32 Next = ReadTags(Tokens, Index + 1, Tags);
			if (Next == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			if (const FString* LightMode = Tags.Find(TEXT("LightMode")))
			{
				OutPass.LightMode = *LightMode;
			}
			Index = Next;
			continue;
		}
		if (Token.Kind == FShaderLabToken::EKind::Program)
		{
			ReadProgramDefines(Token.Value, OutPass.Defines, OutPass.Render);
			++Index;
			continue;
		}
		if (IsPunct(Tokens, Index, TEXT("{")))
		{
			const int32 Next = SkipBlock(Tokens, Index);
			if (Next == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			Index = Next;
			continue;
		}
		++Index;
	}
	return End;
}

TArray<FUnitylilToonPassInfo> ToPassInfos(const FUnitylilToonShader& Shader)
{
	TArray<FUnitylilToonPassInfo> Result;
	for (const FUnitylilToonShaderPass& Pass : GetUnitylilToonShaderPasses(Shader))
	{
		FUnitylilToonPassInfo& Info = Result.AddDefaulted_GetRef();
		Info.Name = Pass.Name;
		Info.LightMode = Pass.LightMode;
		Info.Defines = Pass.Defines;
		Info.Render = Pass.Render;
	}
	return Result;
}

bool ContainsAfterLastSeparator(const FString& ShaderName, const TCHAR* SubName)
{
	int32 Separator = INDEX_NONE;
	if (!ShaderName.FindLastChar(TEXT('/'), Separator) || Separator + 1 == ShaderName.Len())
	{
		return false;
	}
	return ShaderName.Find(SubName, ESearchCase::CaseSensitive, ESearchDir::FromStart, Separator + 1) != INDEX_NONE;
}

bool HasOptionalPart(const FString& ShaderName, const TCHAR* Part)
{
	// lilShaderUtils: "<name>/[Optional] OutlineOnly/<variant>" and similar custom shader names.
	int32 Separator = INDEX_NONE;
	if (!ShaderName.FindLastChar(TEXT('/'), Separator))
	{
		return false;
	}
	const int32 PartIndex = ShaderName.Find(Part, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	return PartIndex != INDEX_NONE && PartIndex + FCString::Strlen(Part) - 1 == Separator;
}
}

int32 GetUnitylilToonShaderTableVersionValue()
{
	return UNITY_LILTOON_SHADER_TABLE_VERSION_VALUE;
}

TConstArrayView<FUnitylilToonShader> GetUnitylilToonShaders()
{
	return MakeArrayView(GUnitylilToonShaders);
}

const FUnitylilToonShader* FindUnitylilToonShaderByGuid(const FString& Guid)
{
	static const TMap<FString, const FUnitylilToonShader*> ByGuid = []
	{
		TMap<FString, const FUnitylilToonShader*> Result;
		for (const FUnitylilToonShader& Shader : GUnitylilToonShaders)
		{
			Result.Add(Shader.Guid, &Shader);
		}
		return Result;
	}();
	return ByGuid.FindRef(Guid.TrimStartAndEnd().ToLower());
}

const FUnitylilToonShader* FindUnitylilToonShaderByName(const FString& DeclaredName)
{
	for (const FUnitylilToonShader& Shader : GUnitylilToonShaders)
	{
		if (DeclaredName.Equals(Shader.DeclaredName, ESearchCase::CaseSensitive))
		{
			return &Shader;
		}
	}
	return nullptr;
}

TArray<const FUnitylilToonShaderProperty*> GetUnitylilToonShaderProperties(const FUnitylilToonShader& Shader)
{
	TArray<const FUnitylilToonShaderProperty*> Result;
	Result.Reserve(Shader.PropertyCount);
	for (int32 Index = 0; Index < Shader.PropertyCount; ++Index)
	{
		Result.Add(&GUnitylilToonShaderProperties[GUnitylilToonShaderPropertySets[Shader.PropertyOffset + Index]]);
	}
	return Result;
}

TConstArrayView<FUnitylilToonShaderPass> GetUnitylilToonShaderPasses(const FUnitylilToonShader& Shader)
{
	return TConstArrayView<FUnitylilToonShaderPass>(GUnitylilToonShaderPasses + Shader.PassOffset, Shader.PassCount);
}

TArray<FUnitylilToonPassInfo> GetUnitylilToonShaderPassInfos(const FUnitylilToonShader& Shader)
{
	return ToPassInfos(Shader);
}

bool ParseUnitylilToonShaderSource(const FString& Source, FUnitylilToonParsedShader& OutShader, FString& OutError)
{
	OutShader = FUnitylilToonParsedShader();
	FString Code = StripShaderLabComments(Source.Replace(TEXT("\r\n"), TEXT("\n")));
	TArray<FShaderLabToken> Tokens;
	if (!TokenizeShaderLab(Code, Tokens, OutError))
	{
		return false;
	}
	if (!IsWord(Tokens, 0, TEXT("Shader")) || !Tokens.IsValidIndex(1) || Tokens[1].Kind != FShaderLabToken::EKind::String)
	{
		OutError = TEXT("no Shader declaration");
		return false;
	}
	OutShader.DeclaredName = Tokens[1].Value;
	const int32 BodyEnd = SkipBlock(Tokens, 2);
	if (BodyEnd == INDEX_NONE)
	{
		OutError = TEXT("unbalanced Shader block");
		return false;
	}

	FParsedPassState ShaderState;
	for (int32 Index = 3; Index < BodyEnd - 1;)
	{
		const FShaderLabToken& Token = Tokens[Index];
		if (Token.Kind == FShaderLabToken::EKind::Program)
		{
			ReadProgramDefines(Token.Value, ShaderState.Defines, ShaderState.Render);
			++Index;
			continue;
		}
		if (IsWord(Tokens, Index, TEXT("SubShader")))
		{
			const int32 Open = Index + 1;
			const int32 End = SkipBlock(Tokens, Open);
			if (End == INDEX_NONE)
			{
				OutError = TEXT("unbalanced SubShader block");
				return false;
			}
			// Unity draws with the first SubShader the hardware supports; lilToon's Built-in shaders have one.
			FParsedPassState SubState = ShaderState;
			TMap<FString, FString> Tags;
			for (int32 Item = Open + 1; Item < End - 1;)
			{
				if (IsWord(Tokens, Item, TEXT("Tags")))
				{
					const int32 Next = ReadTags(Tokens, Item + 1, Tags);
					if (Next == INDEX_NONE)
					{
						OutError = TEXT("unbalanced Tags block");
						return false;
					}
					Item = Next;
					continue;
				}
				if (Tokens[Item].Kind == FShaderLabToken::EKind::Program)
				{
					ReadProgramDefines(Tokens[Item].Value, SubState.Defines, SubState.Render);
					++Item;
					continue;
				}
				if (IsWord(Tokens, Item, TEXT("UsePass")) && Tokens.IsValidIndex(Item + 1) && Tokens[Item + 1].Kind == FShaderLabToken::EKind::String)
				{
					const FString& Reference = Tokens[Item + 1].Value;
					int32 Slash = INDEX_NONE;
					if (!Reference.FindLastChar(TEXT('/'), Slash))
					{
						OutError = FString::Printf(TEXT("UsePass \"%s\" names no pass"), *Reference);
						return false;
					}
					const FUnitylilToonShader* Owner = FindUnitylilToonShaderByName(Reference.Left(Slash));
					if (!Owner)
					{
						OutError = FString::Printf(TEXT("UsePass \"%s\" names a shader lilToon 2.3.4 does not have"), *Reference);
						return false;
					}
					const FString PassName = Reference.Mid(Slash + 1).ToUpper();
					const FUnitylilToonShaderPass* Found = nullptr;
					for (const FUnitylilToonShaderPass& Pass : GetUnitylilToonShaderPasses(*Owner))
					{
						if (PassName == Pass.Name)
						{
							Found = &Pass;
							break;
						}
					}
					if (!Found)
					{
						OutError = FString::Printf(TEXT("UsePass \"%s\" names a pass lilToon 2.3.4 does not have"), *Reference);
						return false;
					}
					FUnitylilToonPassInfo& Info = OutShader.Passes.AddDefaulted_GetRef();
					Info.Name = Found->Name;
					Info.LightMode = Found->LightMode;
					Info.Defines = Found->Defines;
					Info.Render = Found->Render;
					Item += 2;
					continue;
				}
				if (IsWord(Tokens, Item, TEXT("Pass")))
				{
					FUnitylilToonPassInfo Info;
					const int32 Next = ReadPassBlock(Tokens, Item + 1, SubState, Info);
					if (Next == INDEX_NONE)
					{
						OutError = TEXT("unbalanced Pass block");
						return false;
					}
					OutShader.Passes.Add(MoveTemp(Info));
					Item = Next;
					continue;
				}
				if (IsPunct(Tokens, Item, TEXT("{")))
				{
					const int32 Next = SkipBlock(Tokens, Item);
					if (Next == INDEX_NONE)
					{
						OutError = TEXT("unbalanced block");
						return false;
					}
					Item = Next;
					continue;
				}
				++Item;
			}
			OutShader.Queue = ParseUnityQueueTag(Tags.FindRef(TEXT("Queue")));
			OutShader.RenderType = Tags.FindRef(TEXT("RenderType"));
			return true;
		}
		if (IsPunct(Tokens, Index, TEXT("{")))
		{
			const int32 Next = SkipBlock(Tokens, Index);
			if (Next == INDEX_NONE)
			{
				OutError = TEXT("unbalanced block");
				return false;
			}
			Index = Next;
			continue;
		}
		++Index;
	}
	OutError = TEXT("no SubShader");
	return false;
}

FUnitylilToonVariant DescribeUnitylilToonVariant(TConstArrayView<FUnitylilToonPassInfo> Passes, const TSet<FString>& DisabledLightModes)
{
	FUnitylilToonVariant Variant;
	bool bRenderKnown = false;
	for (const FUnitylilToonPassInfo& Pass : Passes)
	{
		// Unity never draws LightMode "Never"; lilToon adds one such pass to keep UV channels.
		if (Pass.LightMode.Equals(TEXT("Never"), ESearchCase::IgnoreCase) ||
			(!Pass.LightMode.IsEmpty() && DisabledLightModes.Contains(NormalizeUnityShaderPassToken(Pass.LightMode))))
		{
			continue;
		}
		const uint32 D = Pass.Defines;
		Variant.bMulti |= (D & UnitylilToonDefine::MULTI) != 0;
		Variant.bLite |= (D & UnitylilToonDefine::LITE) != 0;
		Variant.bTessellation |= (D & UnitylilToonDefine::TESSELLATION) != 0;
		Variant.bFur |= (D & UnitylilToonDefine::FUR) != 0;
		Variant.bGem |= (D & UnitylilToonDefine::GEM) != 0;
		Variant.bRefraction |= (D & UnitylilToonDefine::REFRACTION) != 0;
		Variant.bRefractionBlur |= (D & UnitylilToonDefine::REFRACTION_BLUR2) != 0;
		Variant.bFakeShadow |= (D & UnitylilToonDefine::FAKESHADOW) != 0;
		if (!bRenderKnown && Pass.Render != INDEX_NONE)
		{
			Variant.Render = Pass.Render;
			bRenderKnown = true;
		}

		// Pass names are the identifiers lilToon's UsePass references and its pass files define.
		const FString& Name = Pass.Name;
		if (Name == TEXT("FORWARD"))
		{
			if ((D & UnitylilToonDefine::FAKESHADOW) == 0)
			{
				Variant.bSurface = true;
			}
		}
		else if (Name == TEXT("FORWARD_ADD"))
		{
			Variant.bForwardAdd = true;
		}
		else if (Name == TEXT("FORWARD_OUTLINE"))
		{
			Variant.bOutline = true;
		}
		else if (Name == TEXT("FORWARD_ADD_OUTLINE"))
		{
			Variant.bForwardAddOutline = true;
		}
		else if (Name == TEXT("FORWARD_BACK"))
		{
			Variant.bTransparentPre = true;
		}
		else if (Name == TEXT("FORWARD_FUR") || Name == TEXT("FORWARD_FUR_PRE"))
		{
			Variant.bFurPasses = true;
			Variant.bFurPre |= Name == TEXT("FORWARD_FUR_PRE");
		}
		else if (Name == TEXT("FORWARD_ADD_FUR") || Name == TEXT("FORWARD_ADD_FUR_PRE"))
		{
			Variant.bForwardAddFur = true;
		}
		else if (Name == TEXT("SHADOW_CASTER") || Name == TEXT("SHADOW_CASTER_OUTLINE"))
		{
			Variant.bShadowCaster = true;
		}
	}
	if (Variant.bMulti)
	{
		Variant.Render = INDEX_NONE;
	}
	return Variant;
}

namespace UnitylilToonShaderNames
{
bool IsMulti(const FString& ShaderName)
{
	return ContainsAfterLastSeparator(ShaderName, TEXT("Multi"));
}

bool IsOutline(const FString& ShaderName)
{
	return ContainsAfterLastSeparator(ShaderName, TEXT("Outline")) || HasOptionalPart(ShaderName, TEXT("/[Optional] OutlineOnly/"));
}

bool IsRefraction(const FString& ShaderName)
{
	return ContainsAfterLastSeparator(ShaderName, TEXT("Refraction"));
}

bool IsFur(const FString& ShaderName)
{
	return ContainsAfterLastSeparator(ShaderName, TEXT("Fur")) || HasOptionalPart(ShaderName, TEXT("/[Optional] FurOnly/"));
}

bool IsGem(const FString& ShaderName)
{
	return ContainsAfterLastSeparator(ShaderName, TEXT("Gem"));
}
}
