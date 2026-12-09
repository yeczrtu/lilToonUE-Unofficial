#include "UnityShaderConversion.h"
#include "UnityShaderConversionInternal.h"
#include "UnityShaderResolver.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "UnityToLilToonMaterialTranslatorInternal.h"
#include "UnityPackageDiagnostics.h"
#include "UnityTextureAssetImporter.h"
#include "Internationalization/Regex.h"
#include "String/LexFromString.h"
#include "UObject/UnrealType.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMToonShading.h"
#include "lilToonUnityRenderState.h"
#include "Engine/Texture2D.h"
#include "Misc/Paths.h"

#include <initializer_list>

namespace UE::lilToon::ShaderConversion
{
namespace
{
FProperty* FieldAddress(FlilToonMaterialDefinition& Definition, const FString& Field, void*& Address)
{
	TArray<FString> Parts; Field.ParseIntoArray(Parts, TEXT("."));
	UStruct* Struct = FlilToonMaterialDefinition::StaticStruct(); Address = &Definition;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		FProperty* Property = Struct->FindPropertyByName(FName(*Parts[Index]));
		if (!Property) { return nullptr; }
		Address = Property->ContainerPtrToValuePtr<void>(Address);
		if (Index == Parts.Num() - 1) { return Property; }
		auto* Nested = CastField<FStructProperty>(Property);
		if (!Nested) { return nullptr; } Struct = Nested->Struct;
	}
	return nullptr;
}
}
bool SetScalar(FlilToonMaterialDefinition& Definition, const FString& Field, float Value)
{
	if (!FMath::IsFinite(Value)) { return false; }
	void* Address = nullptr; FProperty* Property = FieldAddress(Definition, Field, Address);
	if (auto* Boolean = CastField<FBoolProperty>(Property)) { Boolean->SetPropertyValue(Address, Value != 0); return true; }
	if (auto* Enum = CastField<FEnumProperty>(Property)) { Enum->GetUnderlyingProperty()->SetIntPropertyValue(Address, int64(FMath::RoundToInt(Value))); return true; }
	if (auto* Number = CastField<FNumericProperty>(Property))
	{
		if (Number->IsFloatingPoint()) { Number->SetFloatingPointPropertyValue(Address, Value); }
		else { Number->SetIntPropertyValue(Address, int64(FMath::RoundToInt(Value))); } return true;
	}
	return false;
}
bool SetColor(FlilToonMaterialDefinition& Definition, const FString& Field, FLinearColor Value)
{
	for(int32 I=0;I<4;++I) { if(!FMath::IsFinite(Value.Component(I))) { return false; } }
	void* Address = nullptr; auto* Property = CastField<FStructProperty>(FieldAddress(Definition, Field, Address));
	if (!Property || Property->Struct != TBaseStructure<FLinearColor>::Get()) { return false; }
	*static_cast<FLinearColor*>(Address) = Value; return true;
}
bool SetTexture(FlilToonMaterialDefinition& Definition, const FString& Field, UTexture2D* Value)
{
	void* Address = nullptr; auto* Property = CastField<FObjectPropertyBase>(FieldAddress(Definition, Field, Address));
	if (!Property || !Property->PropertyClass->IsChildOf(UTexture2D::StaticClass())) { return false; }
	Property->SetObjectPropertyValue(Address, Value); return true;
}
bool FWriter::Declares(const FString& Key) const
{
	// Unity keeps saved values across shader switches but ignores those the current shader does not declare
	// (measured in Unity 2022.3).
	return !Source.bShaderDeclaredPropertiesKnown || Source.ShaderDeclaredProperties.Contains(Key);
}
bool FWriter::DeclaresRenderState(const FString& Key) const
{
	if (Source.bShaderDeclaredPropertiesKnown) { return Source.ShaderDeclaredProperties.Contains(Key); }
	return !Source.bShaderRenderStatePropertiesKnown || Source.ShaderRenderStateProperties.Contains(Key);
}
bool FWriter::Has(const FString& Key) const
{
	return (Declares(Key) && (Source.Floats.Contains(Key) || Source.Colors.Contains(Key) || Source.Textures.Contains(Key))) ||
		Source.ShaderDefaultFloats.Contains(Key) || Source.ShaderDefaultColors.Contains(Key) || Source.ShaderDefaultTextures.Contains(Key);
}
bool FWriter::HasRenderState(const FString& Key) const { return DeclaresRenderState(Key) && Has(Key); }
float FWriter::ReadRenderState(const FString& Key, float Default) { return DeclaresRenderState(Key) ? Read(Key, Default) : Default; }
float FWriter::Read(const FString& Key, float Default)
{
	if (Key.IsEmpty() || !Declares(Key)) { return Default; }
	Plan.UsedProperties.Add(Key);
	const float* Value = Source.Floats.Find(Key);
	if (!Value) { Value = Source.ShaderDefaultFloats.Find(Key); }
	if (Value && !FMath::IsFinite(*Value)) { Warn(TEXT("Non-finite property replaced by default: ") + Key); return Default; }
	return Value ? *Value : Default;
}
FLinearColor FWriter::ReadColor(const FString& Key, FLinearColor Default)
{
	if (!Declares(Key)) { return Default; }
	Plan.UsedProperties.Add(Key); const FLinearColor* Value = Source.Colors.Find(Key);
	if (!Value) { Value = Source.ShaderDefaultColors.Find(Key); }
	if (!Value) { return Default; }
	for (int32 I = 0; I < 4; ++I) { if (!FMath::IsFinite((*Value).Component(I))) { Warn(TEXT("Non-finite color replaced: ") + Key); return Default; } }
	return *Value;
}
bool FWriter::Toggle(const FString& Key, bool Default) { return Read(Key, Default ? 1 : 0) > 0.5f; }
bool FWriter::HasTexture(const FString& Key) const
{
	const auto* Texture = Declares(Key) ? Source.Textures.Find(Key) : nullptr; return Texture && Texture->Texture.IsValid() && Texture->Texture.FileId != 0;
}
void FWriter::Warn(const FString& Message) { Plan.Warnings.AddUnique(Message); }
void FWriter::Value(const FString& Field, float V)
{
	if (!SetScalar(Plan.Definition, Field, V)) { Warn(TEXT("Invalid conversion destination/value: ") + Field); }
}
void FWriter::ColorValue(const FString& Field, FLinearColor V)
{
	if (!SetColor(Plan.Definition, Field, V)) { Warn(TEXT("Invalid conversion color destination: ") + Field); }
}
void FWriter::Scalar(const FString& Key, const FString& Field, float Default, float Scale, float Bias)
{
	Value(Field, Read(Key, Default) * Scale + Bias);
	if (!Key.IsEmpty() && Declares(Key)) { Plan.Mappings.Add({Key, Field, Scale, Bias}); }
}
void FWriter::Color(const FString& Key, const FString& Field, FLinearColor Default)
{
	ColorValue(Field, ReadColor(Key, Default));
	if (!Declares(Key)) { return; }
	for (int32 I = 0; I < 4; ++I) { Plan.Mappings.Add({Key + TEXT(".") + FString::Chr(TEXT("rgba")[I]), Field + TEXT(".") + FString::Chr(TEXT("RGBA")[I]), 1, 0}); }
}
void FWriter::Texture(const FString& Key, const FString& Field, EUnityShaderTextureRole Role, const FString& STField)
{
	if (Key.IsEmpty()) { return; }
	if (!Declares(Key)) { if (!STField.IsEmpty()) { ColorValue(STField, FLinearColor(1,1,0,0)); } return; }
	Plan.UsedProperties.Add(Key);
	Plan.Textures.Add({Key, Field, Role});
	if (!HasTexture(Key) && Role != EUnityShaderTextureRole::Normal)
	{
		const FString* Builtin = Source.ShaderDefaultTextures.Find(Key);
		const bool bGray = Builtin && (*Builtin == TEXT("gray") || *Builtin == TEXT("grey"));
		if (Builtin && (*Builtin == TEXT("white") || *Builtin == TEXT("black") || bGray || *Builtin == TEXT("red")))
		{
			// Unity's default textures as sampled in Unity 2022.3: black and
			// red have alpha 0; gray (or grey) is 127/255 in every channel. A Linear project decodes gray's RGB
			// as sRGB for every role; bSRGB follows that only for color textures.
			const float UnityGray = 127.0f / 255.0f;
			const FLinearColor C = *Builtin == TEXT("black") ? FLinearColor(0,0,0,0) : bGray ? FLinearColor(UnityGray,UnityGray,UnityGray,UnityGray) : *Builtin == TEXT("red") ? FLinearColor(1,0,0,0) : FLinearColor::White;
			FUnityTextureBakeRequest B; B.Destination=Field; B.bSRGB=Role==EUnityShaderTextureRole::Color;
			B.Parameters={Key,Key+TEXT("_ST")};
			for(int32 I=0;I<4;++I) { B.Channels[I].Bias=C.Component(I); }
			Plan.Bakes.Add(MoveTemp(B));
		}
	}
	for (const FString& Suffix : {FString(TEXT("UV")),FString(TEXT("_UVMode"))})
	{
		const float* Mode=Declares(Key+Suffix) ? Source.Floats.Find(Key+Suffix) : nullptr;
		if (Mode && *Mode!=0) { Warn(TEXT("Texture coordinate mode reduced to UV0: ")+Key+Suffix); }
	}
	if (const auto* Pan=Declares(Key+TEXT("Pan")) ? Source.Colors.Find(Key+TEXT("Pan")) : nullptr; Pan && (Pan->R!=0 || Pan->G!=0)) { Warn(TEXT("Texture panning is not converted: ")+Key); }
	if (Plan.AnimatedProperties.Contains(Key) || Plan.AnimatedProperties.Contains(Key+TEXT("_ST"))) { Warn(TEXT("Texture/UV animation is not converted: ")+Key); }
	if (!STField.IsEmpty())
	{
		const auto* T = Source.Textures.Find(Key);
		ColorValue(STField, T ? FLinearColor(T->Scale.X, T->Scale.Y, T->Offset.X, T->Offset.Y) : FLinearColor(1,1,0,0));
	}
}
void FWriter::Extract(const FString& Key, const FString& Field, int32 Channel, float Scale, float Bias, const TArray<FString>& Parameters)
{
	if (!HasTexture(Key)) { return; }
	const auto& T = Source.Textures.FindChecked(Key);
	// lilToon samples some masks with the main UV only; their destination has no _ST.
	SetColor(Plan.Definition, Field + TEXT("_ST"), FLinearColor(T.Scale.X,T.Scale.Y,T.Offset.X,T.Offset.Y));
	FUnityTextureBakeRequest B; B.Destination = Field; B.UVSource = Key; B.Parameters = Parameters;
	for (int32 I = 0; I < 3; ++I) { B.Channels[I] = {Key, Channel, Scale, Bias, FString(), 0}; }
	B.Channels[3].Bias = 1;
	Plan.Bakes.Add(B); Plan.UsedProperties.Add(Key);
}
void FWriter::NoAnimation(const FString& Field)
{
	Plan.Mappings.RemoveAll([&](const auto& M) { return M.Destination == Field || M.Destination.StartsWith(Field + TEXT(".")); });
}
void FWriter::Border(float Min, float Max, const FString& BorderField, const FString& BlurField)
{
	const ::lilToon::MToonShading::FWindow Window{Min, Max};
	Value(BorderField, ::lilToon::MToonShading::ToShadowBorder(Window));
	Value(BlurField, ::lilToon::MToonShading::ToShadowBlur(Window));
}
void FWriter::Normal(const FString& Key, const FString& Strength, bool Enabled)
{
	Value(TEXT("Normal.bUseBumpMap"), Enabled && HasTexture(Key));
	if (!Enabled) { return; }
	Texture(Key, TEXT("Normal.NormalMap"), EUnityShaderTextureRole::Normal, TEXT("Normal.NormalMap_ST"));
	Scalar(Strength, TEXT("Normal.NormalMapScale"), 1);
}
void FWriter::Outline(const FString& Enabled, const FString& Width, const FString& ColorKey, const FString& Mask, float Scale, bool Default)
{
	const bool On = Toggle(Enabled, Default); Value(TEXT("Outline.bUseOutline"), On);
	if (!On && !Plan.AnimatedProperties.Contains(Width)) { return; }
	Scalar(Width, TEXT("Outline.OutlineWidth"), 0, Scale);
	Color(ColorKey, TEXT("Outline.OutlineColor"), FLinearColor::Black);
	Texture(Mask, TEXT("Outline.OutlineWidthMask"), EUnityShaderTextureRole::Mask, TEXT("Outline.OutlineWidthMask_ST"));
	Value(TEXT("Outline.OutlineFixWidth"), 0);
}
void FWriter::Emission(const FString& Enabled, const FString& ColorKey, const FString& TextureKey, const FString& Strength, bool Second, bool Default)
{
	const FString Prefix = Second ? TEXT("Emission.Emission2nd") : TEXT("Emission.Emission");
	const bool On = Toggle(Enabled, Default); Value(Second ? TEXT("Emission.bUseEmission2nd") : TEXT("Emission.bUseEmission"), On);
	if (!On) { return; }
	Color(ColorKey, Prefix + TEXT("Color"), FLinearColor::Black);
	Texture(TextureKey, Prefix + TEXT("Tex"), EUnityShaderTextureRole::Color, Prefix + TEXT("Tex_ST"));
	Scalar(Strength, Prefix + TEXT("Strength"), 1);
}
void FWriter::Rim(const FString& Enabled, const FString& ColorKey, const FString& TextureKey, const FString& Power, bool Default)
{
	const bool On = Toggle(Enabled, Default); Value(TEXT("Rim.bUseRim"), On); if (!On) { return; }
	Color(ColorKey, TEXT("Rim.RimColor")); Texture(TextureKey, TEXT("Rim.RimColorTex"), EUnityShaderTextureRole::Color, TEXT("Rim.RimColorTex_ST"));
	Scalar(Power, TEXT("Rim.RimPower"), 1); Value(TEXT("Rim.RimBorder"), 0.5f); Value(TEXT("Rim.RimBlur"), 1);
}
void FWriter::MatCap(const FString& Enabled, const FString& TextureKey, const FString& ColorKey, const FString& Mask, bool Second, bool Default)
{
	const FString Builtin=Source.ShaderDefaultTextures.FindRef(TextureKey);
	const bool On = Toggle(Enabled, Default) && (HasTexture(TextureKey) || Builtin==TEXT("gray") || Builtin==TEXT("white") || Builtin==TEXT("red"));
	Value(Second ? TEXT("MatCap.bUseMatCap2nd") : TEXT("MatCap.bUseMatCap"), On); if (!On) { return; }
	const FString Prefix = Second ? TEXT("MatCap.MatCap2nd") : TEXT("MatCap.MatCap");
	Color(ColorKey, Prefix + TEXT("Color")); Texture(TextureKey, Prefix + TEXT("Tex"), EUnityShaderTextureRole::Color, Prefix + TEXT("Tex_ST"));
	Texture(Mask, Prefix + TEXT("BlendMask"), EUnityShaderTextureRole::Mask, Prefix + TEXT("BlendMask_ST"));
}
}

using namespace UE::lilToon::ShaderConversion;

namespace
{
FString StripComments(const FString& Text)
{
	FString Code; Code.Reserve(Text.Len()); bool String = false, Escape = false, Line = false, Block = false;
	for (int32 I = 0; I < Text.Len(); ++I)
	{
		const TCHAR C = Text[I], N = I + 1 < Text.Len() ? Text[I+1] : 0;
		if (Line) { if (C == '\n') { Line = false; Code += C; } continue; }
		if (Block) { if (C == '*' && N == '/') { Block = false; ++I; Code += TEXT(' '); } continue; }
		if (String) { Code += C; if (Escape) { Escape = false; } else if (C == '\\') { Escape = true; } else if (C == '"') { String = false; } continue; }
		if (C == '/' && N == '/') { Line = true; ++I; continue; }
		if (C == '/' && N == '*') { Block = true; ++I; continue; }
		String = C == '"'; Code += C;
	}
	return Code;
}
/** Every declaration in a Properties body, including types and defaults the literal reader rejects. */
TSet<FString> ScanDeclaredPropertyNames(const FString& Body)
{
	// Attributes such as [Enum(Off,0,On,1)] may sit directly before a name; drop them first.
	FString Text; Text.Reserve(Body.Len()); int32 Bracket = 0; bool Quoted = false, Escape = false;
	for (const TCHAR C : Body)
	{
		if (Quoted)
		{
			if (Bracket == 0) { Text.AppendChar(C); }
			if (Escape) { Escape = false; } else if (C == '\\') { Escape = true; } else if (C == '"') { Quoted = false; }
			continue;
		}
		if (C == '"') { Quoted = true; if (Bracket == 0) { Text.AppendChar(C); } continue; }
		if (C == '[') { ++Bracket; continue; }
		if (C == ']' && Bracket > 0) { if (--Bracket == 0) { Text.AppendChar(' '); } continue; }
		if (Bracket == 0) { Text.AppendChar(C); }
	}
	TSet<FString> Names;
	FRegexMatcher Declaration(FRegexPattern(TEXT("(?:^|[^A-Za-z0-9_])([A-Za-z_][A-Za-z0-9_]*)\\s*\\(\\s*\"")), Text);
	while (Declaration.FindNext()) { Names.Add(Declaration.GetCaptureGroup(1)); }
	return Names;
}
EUnityToonShader FamilyByName(const FString& Name)
{
	const FString N = Name.ToLower();
	if (N.StartsWith(TEXT("liltoon")) || N.StartsWith(TEXT("hidden/liltoon")) || N.StartsWith(TEXT("lil/")) ||
		N.StartsWith(TEXT("_lil/")) || N.StartsWith(TEXT("hidden/ltspass_"))) { return EUnityToonShader::LilToon; }
	if (N.StartsWith(TEXT("unitychantoonshader/")) || N.StartsWith(TEXT("unity toon shader/"))) { return EUnityToonShader::UTS2; }
	if (N.StartsWith(TEXT(".poiyomi/")) || N.StartsWith(TEXT("poiyomi/")) || N.StartsWith(TEXT("hidden/locked/.poiyomi/"))) { return EUnityToonShader::Poiyomi; }
	if (N == TEXT("vrm/mtoon")) { return EUnityToonShader::MToon; }
	if (N.StartsWith(TEXT("vrm10/mtoon10"))) { return EUnityToonShader::MToon10; }
	if (N.StartsWith(TEXT("sunao shader/"))) { return EUnityToonShader::Sunao; }
	if (N.StartsWith(TEXT("arktoon/"))) { return EUnityToonShader::Arktoon; }
	if (N.StartsWith(TEXT("unlitwf/"))) { return EUnityToonShader::UnlitWF; }
	return EUnityToonShader::Unknown;
}
const TCHAR* ProfileName(EUnityToonShader F)
{
	switch(F) {
	case EUnityToonShader::LilToon: return TEXT("lilToon/native");
	case EUnityToonShader::UTS2: return TEXT("UTS2/2.0");
	case EUnityToonShader::Poiyomi: return TEXT("Poiyomi/shared");
	case EUnityToonShader::MToon: return TEXT("MToon/0.x");
	case EUnityToonShader::MToon10: return TEXT("MToon/1.0");
	case EUnityToonShader::Sunao: return TEXT("Sunao/1.6.2");
	case EUnityToonShader::Arktoon: return TEXT("arktoon/1.0");
	case EUnityToonShader::UnlitWF: return TEXT("UnlitWF/UnToon");
	default: return TEXT("Unknown/basic"); }
}
}

void ParseUnityShaderConversionMetadata(const FString& Source, FUnityMaterialData& Material)
{
	// This is a literal Properties reader, not a ShaderLab/HLSL evaluator.
	const FString Code = StripComments(Source);
	FRegexMatcher Name(FRegexPattern(TEXT("\\bShader\\s*\"([^\"]+)\"")), Code);
	if (Name.FindNext()) { Material.ShaderDeclaredName = Name.GetCaptureGroup(1); }
	Material.ShaderDeclaredProperties.Reset(); Material.bShaderDeclaredPropertiesKnown = false;
	FRegexMatcher Block(FRegexPattern(TEXT("\\bProperties\\s*\\{")), Code);
	// A shader without a Properties block declares nothing; an unbalanced one leaves its declarations unknown.
	if (!Block.FindNext()) { Material.bShaderDeclaredPropertiesKnown = true; return; }
	const int32 Start = Block.GetMatchEnding(); int32 End = Start, Depth = 1; bool Quoted = false, Escape = false;
	for (; End < Code.Len() && Depth; ++End)
	{
		TCHAR C = Code[End]; if (Quoted) { if (Escape) { Escape = false; } else if (C == '\\') { Escape = true; } else if (C == '"') { Quoted = false; } }
		else if (C == '"') { Quoted = true; } else if (C == '{') { ++Depth; } else if (C == '}') { --Depth; }
	}
	if (Depth) { return; }
	const FString Body = Code.Mid(Start, End-Start-1);
	Material.ShaderDeclaredProperties = ScanDeclaredPropertyNames(Body); Material.bShaderDeclaredPropertiesKnown = true;
	FRegexMatcher Properties(FRegexPattern(TEXT("(_[A-Za-z0-9_]+)\\s*\\(\\s*\"(?:\\\\.|[^\"\\\\])*\"\\s*,\\s*(Range\\s*\\([^)]*\\)|[Ff]loat|[Ii]nt|[Ii]nteger|Color|Vector|2D|Cube)\\s*\\)\\s*=\\s*(\\([^)]*\\)|\"[^\"]*\"|[-+0-9.eE]+)")), Body);
	while (Properties.FindNext())
	{
		const FString Key = Properties.GetCaptureGroup(1), Type = Properties.GetCaptureGroup(2), Value = Properties.GetCaptureGroup(3);
		if (Type == TEXT("Color") || Type == TEXT("Vector"))
		{
			TArray<FString> Values; Value.Mid(1, Value.Len()-2).ParseIntoArray(Values, TEXT(","));
			if (Values.Num() < 3 || Values.Num() > 4) { continue; } FLinearColor C(0,0,0,1); bool Valid = true;
			for (int32 I = 0; I < Values.Num(); ++I) { Valid &= LexTryParseString(C.Component(I), *Values[I].TrimStartAndEnd()) && FMath::IsFinite(C.Component(I)); }
			if (Valid) { Material.ShaderDefaultColors.Add(Key, C); }
		}
		else if (Type == TEXT("2D") || Type == TEXT("Cube")) { Material.ShaderDefaultTextures.Add(Key, Value.Mid(1, Value.Len()-2)); }
		else { float V; if (LexTryParseString(V, *Value) && FMath::IsFinite(V)) { Material.ShaderDefaultFloats.Add(Key, V); } }
	}
}

namespace
{
/** Families whose property names appear together. Saved values alone may belong to an earlier shader. */
TArray<EUnityToonShader> MatchPropertySignatures(TFunctionRef<bool(const TCHAR*)> Has)
{
	TArray<EUnityToonShader> Matches;
	if (Has(TEXT("_BaseColor_Step")) && Has(TEXT("_1st_ShadeColor")) && Has(TEXT("_utsVersion"))) { Matches.Add(EUnityToonShader::UTS2); }
	if (Has(TEXT("_LightingMode")) && Has(TEXT("_EnableEmission")) && Has(TEXT("_MatcapEnable"))) { Matches.Add(EUnityToonShader::Poiyomi); }
	if (Has(TEXT("_ShadeToony")) && Has(TEXT("_ShadeShift")) && Has(TEXT("_OutlineWidthMode"))) { Matches.Add(EUnityToonShader::MToon); }
	if (Has(TEXT("_ShadingToonyFactor")) && Has(TEXT("_ShadingShiftFactor")) && Has(TEXT("_M_CullMode"))) { Matches.Add(EUnityToonShader::MToon10); }
	if (Has(TEXT("_SunaoShaderType")) && Has(TEXT("_VersionH"))) { Matches.Add(EUnityToonShader::Sunao); }
	// Plan B is arktoon's own; arktoon 1.0 no longer declares _UseMatcap.
	if (Has(TEXT("_ShadowPlanBUsePlanB")) && Has(TEXT("_Shadowborder"))) { Matches.Add(EUnityToonShader::Arktoon); }
	if (Has(TEXT("_TS_Enable")) && Has(TEXT("_TS_1stColor")) && Has(TEXT("_NM_Enable"))) { Matches.Add(EUnityToonShader::UnlitWF); }
	return Matches;
}

/** A ShaderLab state keyword and the Unity enum value it stands for. */
struct FShaderLabLiteral
{
	const TCHAR* Name;
	float Value;
};

/** A pass-state token: a ShaderLab literal, or a "[_Property]" whose declared value applies. */
float ResolvePassState(FWriter& W, const FString& Token, std::initializer_list<FShaderLabLiteral> Literals, const FString& FallbackKey, float Default)
{
	if (Token.StartsWith(TEXT("[")) && Token.EndsWith(TEXT("]"))) { return W.ReadRenderState(Token.Mid(1, Token.Len() - 2), Default); }
	for (const FShaderLabLiteral& Literal : Literals) { if (Token.Equals(Literal.Name, ESearchCase::IgnoreCase)) { return Literal.Value; } }
	return FallbackKey.IsEmpty() ? Default : W.ReadRenderState(FallbackKey, Default);
}

const std::initializer_list<FShaderLabLiteral> BlendFactorLiterals = {
	{TEXT("Zero"), 0}, {TEXT("One"), 1}, {TEXT("DstColor"), 2}, {TEXT("SrcColor"), 3}, {TEXT("OneMinusDstColor"), 4},
	{TEXT("SrcAlpha"), 5}, {TEXT("OneMinusSrcColor"), 6}, {TEXT("DstAlpha"), 7}, {TEXT("OneMinusDstAlpha"), 8},
	{TEXT("SrcAlphaSaturate"), 9}, {TEXT("OneMinusSrcAlpha"), 10}};
}

bool IsUnityMaterialShaderMissing(const FUnityMaterialData& M)
{
	// The order IdentifyUnityToonShader decides in: a known lilToon shader needs no source.
	return UE::lilToon::UnityMaterial::Private::FindKnownUnitylilToonShader(M) == nullptr &&
		!(M.bResolvedShaderSourceAvailable && M.bResolvedShaderDefinesFakeShadow) &&
		M.ShaderResolution == EUnityShaderResolution::Unresolved;
}

FUnitySourceShaderIdentity IdentifyUnityToonShader(const FUnityMaterialData& M)
{
	using namespace UE::lilToon::UnityMaterial::Private;
	FUnitySourceShaderIdentity I;
	// Saved values outlive the shader that wrote them, so a resolved shader's own declarations decide.
	const auto Has = [&M](const TCHAR* K)
	{
		return M.bShaderDeclaredPropertiesKnown
			? M.ShaderDeclaredProperties.Contains(K)
			: M.Floats.Contains(K) || M.Colors.Contains(K) || M.Textures.Contains(K);
	};
	const FUnityKnownShader* Known = M.ShaderResolution == EUnityShaderResolution::KnownCatalog ? FindKnownUnityShader(M.ShaderGuid) : nullptr;
	// Keep the established native identity authoritative, including optional and
	// pass shaders whose declarations do not begin with "lilToon".
	if (FindKnownUnitylilToonShader(M) != nullptr)
	{
		I.Family = EUnityToonShader::LilToon;
		I.Evidence = TEXT("Known lilToon GUID/path");
	}
	else if (M.bResolvedShaderSourceAvailable && M.bResolvedShaderDefinesFakeShadow)
	{
		I.Family = EUnityToonShader::LilToon;
		I.Evidence = TEXT("Resolved lilToon FakeShadow contract");
	}
	else if (IsUnityMaterialShaderMissing(M))
	{
		// Unity ignores what an earlier shader saved, so the saved names only feed the report.
		I.Evidence = FString::Printf(TEXT("Shader %s is not in the package, a search directory or the known shader catalog"), M.ShaderGuid.IsEmpty() ? TEXT("(none)") : *M.ShaderGuid);
		TArray<FString> Resembles;
		for (const EUnityToonShader Family : MatchPropertySignatures(Has)) { Resembles.Add(ProfileName(Family)); }
		if (Has(TEXT("_lilToonVersion")) || HasUnitylilToonPropertySet(M)) { Resembles.Add(ProfileName(EUnityToonShader::LilToon)); }
		if (!Resembles.IsEmpty()) { I.Evidence += TEXT("; saved properties resemble ") + FString::Join(Resembles, TEXT(", ")) + TEXT(" but may belong to an earlier shader"); }
	}
	else if (Known)
	{
		I.Family = Known->Family;
		I.Evidence = FString(TEXT("Known shader GUID: ")) + Known->Source;
	}
	else if ((I.Family = FamilyByName(M.ShaderDeclaredName)) != EUnityToonShader::Unknown)
	{
		I.Evidence = TEXT("Shader declaration: ") + M.ShaderDeclaredName;
	}
	else if (HasUnitylilToonShaderIdentity(M) || Has(TEXT("_lilToonVersion")))
	{
		// Every lilToon variant, Lite and FakeShadow included, declares _lilToonVersion.
		I.Family = EUnityToonShader::LilToon;
		I.Evidence = Has(TEXT("_lilToonVersion")) ? TEXT("lilToon property signature") : TEXT("lilToon shader path");
	}
	else
	{
		const TArray<EUnityToonShader> Matches = MatchPropertySignatures(Has);
		const bool bLilToonPropertySet = M.bShaderDeclaredPropertiesKnown
			? HasUnitylilToonPropertySet(Has, Has, Has)
			: HasUnitylilToonPropertySet(M);
		if (Matches.Num() == 1) { I.Family = Matches[0]; I.Evidence = TEXT("Unique property signature of the resolved shader"); }
		else if (bLilToonPropertySet) { I.Family = EUnityToonShader::LilToon; I.Evidence = TEXT("Legacy lilToon property signature"); }
		else if (!M.ShaderDeclaredName.IsEmpty()) { I.Evidence = TEXT("Shader declaration: ") + M.ShaderDeclaredName; }
		else { I.Evidence = Matches.IsEmpty() ? TEXT("Shader identity unavailable") : TEXT("Conflicting property signatures"); }
	}
	I.Profile = ProfileName(I.Family);
	if (I.Family == EUnityToonShader::Poiyomi)
	{
		const FString P = M.ShaderPath + M.ShaderDeclaredName;
		for (const TCHAR* Version : {TEXT("7.3"), TEXT("8."), TEXT("9."), TEXT("10.")}) { if (P.Contains(Version)) { I.Profile = FString(TEXT("Poiyomi/")) + Version; break; } }
	}
	return I;
}

TSharedPtr<FUnityMaterialConversionPlan> PlanUnityShaderConversion(const FUnityMaterialData& M, const TSet<FString>& Animated)
{
	auto P = MakeShared<FUnityMaterialConversionPlan>(); P->Identity = IdentifyUnityToonShader(M); P->AnimatedProperties = Animated;
	if (P->Identity.Family == EUnityToonShader::LilToon) { return P; }
	FWriter W(M, *P); auto& D = P->Definition;
	using namespace UE::lilToon::UnityMaterial::Private;
	const bool bShaderKnown = M.ShaderResolution != EUnityShaderResolution::Unresolved;
	D.Lighting.bUseShadow = false; D.Lighting.ShadowBorderColor = FLinearColor::Black; D.Lighting.ShadowBorderRange = 0;
	D.Lighting.ShadowColor2 = D.Lighting.ShadowColor3 = FLinearColor(0,0,0,0);
	D.Rim.bUseRim = D.Outline.bUseOutline = D.Reflection.bUseReflection = false;
	D.RenderState.CullMode = ElilToonCullMode::Back;
	const bool UTS = P->Identity.Family == EUnityToonShader::UTS2;
	const FString ColorKey = UTS ? TEXT("_BaseColor") : (W.Has(TEXT("_Color")) ? TEXT("_Color") : TEXT("_BaseColor"));
	W.Color(ColorKey, TEXT("Main.BaseColor"));
	const FString MainKey = W.Has(TEXT("_MainTex")) ? TEXT("_MainTex") : TEXT("_BaseMap");
	W.Texture(MainKey, TEXT("Main.MainTex"), EUnityShaderTextureRole::Color, TEXT("Main.MainTex_ST"));
	W.Scalar(TEXT("_Cutoff"), TEXT("Main.AlphaCutoff"), 0.5f);
	// Folder names are user data; only the declaration and the file name name a variant.
	const FString N = (M.ShaderDeclaredName + TEXT(" ") + FPaths::GetBaseFilename(M.ShaderPath)).ToLower();
	// Assigning a shader resets the material's queue and drops its RenderType override tag (other override
	// tags stay; measured in Unity 2022.3), so both describe the current shader.
	const FString RenderType = M.StringTags.FindRef(TEXT("RenderType")).ToLower();
	bool Transparent = RenderType == TEXT("transparent");
	bool Cutout = RenderType == TEXT("transparentcutout");
	if (bShaderKnown)
	{
		const FString ShaderRenderType = M.ResolvedShaderRenderType.ToLower();
		const int32 ShaderQueue = M.ResolvedShaderDefaultRenderQueue;
		Transparent = Transparent || ShaderRenderType == TEXT("transparent") || ShaderQueue > 2500 || N.Contains(TEXT("transparent")) || N.Contains(TEXT("/fade"));
		Cutout = Cutout || ShaderRenderType == TEXT("transparentcutout") || (ShaderQueue >= 2450 && ShaderQueue <= 2500) || N.Contains(TEXT("cutout")) || N.Contains(TEXT("clipping"));
	}
	else
	{
		// The material's own queue is the only live hint of an unresolved shader's blending.
		Transparent = Transparent || M.CustomRenderQueue > 2500;
		Cutout = Cutout || (M.CustomRenderQueue >= 2450 && M.CustomRenderQueue <= 2500);
	}
	if (P->Identity.Family == EUnityToonShader::Poiyomi)
	{
		const int32 Mode = FMath::RoundToInt(W.Read(TEXT("_Mode"))); Cutout = Mode == 1; Transparent = Mode >= 2;
	}
	if (P->Identity.Family == EUnityToonShader::MToon) { const int32 Mode = FMath::RoundToInt(W.Read(TEXT("_BlendMode"))); Cutout = Mode == 1; Transparent = Mode >= 2; }
	if (P->Identity.Family == EUnityToonShader::MToon10) { const int32 Mode = FMath::RoundToInt(W.Read(TEXT("_AlphaMode"))); Cutout = Mode == 1; Transparent = Mode == 2; }
	if (N.Contains(TEXT("transcutout"))) { Transparent = false; Cutout = true; }
	if (P->Identity.Family == EUnityToonShader::Unknown)
	{
		if (bShaderKnown)
		{
			Transparent = Transparent || (W.ReadRenderState(TEXT("_SrcBlend"), 1) == 5 && W.ReadRenderState(TEXT("_DstBlend"), 0) == 10);
			W.Warn(TEXT("Unrecognized shader: only base texture/color and declared render state converted."));
		}
		else
		{
			W.Warn(TEXT("Unresolved shader: only base texture/color converted, because its saved properties may belong to an earlier shader. Bundle the shader or set Unity Shader Search Directories."));
		}
	}
	D.RenderState.BlendMode = Transparent ? ElilToonBlendMode::Transparent : (Cutout ? ElilToonBlendMode::Cutout : ElilToonBlendMode::Opaque);
	D.RenderState.bZWrite = !Transparent;
	D.RenderState.SrcBlend = Transparent ? ElilToonRenderBlendFactor::SrcAlpha : ElilToonRenderBlendFactor::One;
	D.RenderState.DstBlend = Transparent ? ElilToonRenderBlendFactor::OneMinusSrcAlpha : ElilToonRenderBlendFactor::Zero;
	D.Outline.OutlineSrcBlend = Transparent ? ElilToonRenderBlendFactor::SrcAlpha : ElilToonRenderBlendFactor::One;
	D.Outline.OutlineDstBlend = Transparent ? ElilToonRenderBlendFactor::OneMinusSrcAlpha : ElilToonRenderBlendFactor::Zero;
	// A render-state property counts only when the shader declares it; ShaderLab literals in its pass win.
	const auto StateScalar = [&W](const FString& Key, const FString& Field, float Default)
	{
		if (W.DeclaresRenderState(Key)) { W.Scalar(Key, Field, Default); } else { W.Value(Field, Default); }
	};
	if (bShaderKnown)
	{
		const FString CullKey = W.HasRenderState(TEXT("_M_CullMode")) ? TEXT("_M_CullMode") : W.HasRenderState(TEXT("_CullMode")) ? TEXT("_CullMode") : W.HasRenderState(TEXT("_Culling")) ? TEXT("_Culling") : TEXT("_Cull");
		D.RenderState.CullMode = ConvertUnityCullMode(ResolvePassState(W, M.ResolvedShaderCull, {{TEXT("Off"), 0}, {TEXT("Front"), 1}, {TEXT("Back"), 2}}, CullKey, 2));
		D.RenderState.bZWrite = ResolvePassState(W, M.ResolvedShaderZWrite, {{TEXT("Off"), 0}, {TEXT("On"), 1}}, W.HasRenderState(TEXT("_M_ZWrite")) ? TEXT("_M_ZWrite") : TEXT("_ZWrite"), D.RenderState.bZWrite ? 1 : 0) > 0.5f;
		// "Blend Src Dst[, SrcAlpha DstAlpha]": the color factors come first.
		TArray<FString> BlendTokens;
		M.ResolvedShaderBlend.Replace(TEXT(","), TEXT(" ")).ParseIntoArrayWS(BlendTokens);
		const FString SrcToken = BlendTokens.IsValidIndex(0) ? BlendTokens[0] : FString();
		const FString DstToken = BlendTokens.IsValidIndex(1) ? BlendTokens[1] : FString();
		if (SrcToken.Equals(TEXT("Off"), ESearchCase::IgnoreCase))
		{
			D.RenderState.SrcBlend = ElilToonRenderBlendFactor::One;
			D.RenderState.DstBlend = ElilToonRenderBlendFactor::Zero;
		}
		else
		{
			D.RenderState.SrcBlend = ConvertRenderBlendFactor(ResolvePassState(W, SrcToken, BlendFactorLiterals, W.HasRenderState(TEXT("_M_SrcBlend")) ? TEXT("_M_SrcBlend") : TEXT("_SrcBlend"), static_cast<float>(D.RenderState.SrcBlend)));
			D.RenderState.DstBlend = ConvertRenderBlendFactor(ResolvePassState(W, DstToken, BlendFactorLiterals, W.HasRenderState(TEXT("_M_DstBlend")) ? TEXT("_M_DstBlend") : TEXT("_DstBlend"), static_cast<float>(D.RenderState.DstBlend)));
		}
		D.RenderState.BlendOp = ConvertRenderBlendOperation(W.ReadRenderState(TEXT("_BlendOp")));
		const float ZTest = ResolvePassState(W, M.ResolvedShaderZTest, {{TEXT("Never"), 1}, {TEXT("Less"), 2}, {TEXT("Equal"), 3}, {TEXT("LEqual"), 4}, {TEXT("Greater"), 5}, {TEXT("NotEqual"), 6}, {TEXT("GEqual"), 7}, {TEXT("Always"), 8}}, TEXT("_ZTest"), 4);
		if (!::lilToon::UnityRenderState::TryConvertZTest(ZTest,D.RenderState.ZTest)) { W.Warn(TEXT("Invalid Unity ZTest; using LessEqual.")); }
		D.RenderState.ColorMask = ::lilToon::UnityRenderState::ConvertColorMask(W.ReadRenderState(TEXT("_ColorMask"),15));
		StateScalar(W.HasRenderState(TEXT("_M_AlphaToMask"))?TEXT("_M_AlphaToMask"):TEXT("_AlphaToMask"),TEXT("RenderState.bAlphaToMask"),0);
		StateScalar(TEXT("_OffsetFactor"),TEXT("RenderState.OffsetFactor"),0); StateScalar(TEXT("_OffsetUnits"),TEXT("RenderState.OffsetUnits"),0);
	}
	else if (Transparent)
	{
		// The material's queue confirms blending, so its saved blend state is the best remaining evidence.
		D.RenderState.bZWrite = W.Read(W.Has(TEXT("_M_ZWrite")) ? TEXT("_M_ZWrite") : TEXT("_ZWrite"), D.RenderState.bZWrite ? 1 : 0) > 0.5f;
		D.RenderState.SrcBlend = ConvertRenderBlendFactor(W.Read(W.Has(TEXT("_M_SrcBlend")) ? TEXT("_M_SrcBlend") : TEXT("_SrcBlend"), static_cast<float>(D.RenderState.SrcBlend)));
		D.RenderState.DstBlend = ConvertRenderBlendFactor(W.Read(W.Has(TEXT("_M_DstBlend")) ? TEXT("_M_DstBlend") : TEXT("_DstBlend"), static_cast<float>(D.RenderState.DstBlend)));
	}
	if (!bShaderKnown && !Transparent && !Cutout)
	{
		// An earlier shader's alpha cannot matter to an opaque surface.
		D.Main.BaseColor.A = 1.0f;
	}
	D.Import.UnityRenderQueue = M.CustomRenderQueue >= 0 ? M.CustomRenderQueue : M.ResolvedShaderDefaultRenderQueue >= 0 ? M.ResolvedShaderDefaultRenderQueue : Transparent ? 3000 : Cutout ? 2450 : 2000;
	D.Import.UnityRenderQueue = FMath::Clamp(D.Import.UnityRenderQueue,0,5000);
	StateScalar(TEXT("_TransparentSortPriority"),TEXT("RenderState.TransparentSortPriority"),D.Import.UnityRenderQueue-GetUnityDefaultRenderQueueForBlendMode(D.RenderState.BlendMode));
	if (N.Contains(TEXT("fur")) || N.Contains(TEXT("gem")) || N.Contains(TEXT("tessellation"))) { W.Warn(TEXT("Special shader variant: surface features only; geometry effects are not converted.")); }
	switch (P->Identity.Family)
	{
	case EUnityToonShader::UTS2: ConvertUTS(W); break;
	case EUnityToonShader::MToon: ConvertMToon(W, false); break;
	case EUnityToonShader::MToon10: ConvertMToon(W, true); break;
	case EUnityToonShader::Poiyomi: ConvertPoiyomi(W); break;
	case EUnityToonShader::Sunao: ConvertSunao(W); break;
	case EUnityToonShader::Arktoon: ConvertArktoon(W); break;
	case EUnityToonShader::UnlitWF: ConvertUnlitWF(W); break;
	default: break;
	}
	// A semantic write to a derived field must not acquire an identity curve by accident.
	for (auto It = P->Mappings.CreateIterator(); It; ++It)
	{
		const FString& F = It->Destination;
		if (!(F.StartsWith(TEXT("Main.BaseColor.")) || F == TEXT("Main.AlphaCutoff") ||
			F.StartsWith(TEXT("Emission.EmissionColor.")) || F.StartsWith(TEXT("Emission.Emission2ndColor.")) ||
			F == TEXT("Emission.EmissionStrength") || F == TEXT("Emission.Emission2ndStrength") ||
			F.StartsWith(TEXT("Outline.OutlineColor.")) || F == TEXT("Outline.OutlineWidth"))) { It.RemoveCurrent(); }
	}
	if (M.bShaderDeclaredPropertiesKnown)
	{
		for (const TPair<FString, float>& Pair : M.Floats) { if (!W.Declares(Pair.Key)) { P->IgnoredProperties.Add(Pair.Key); } }
		for (const TPair<FString, FLinearColor>& Pair : M.Colors) { if (!W.Declares(Pair.Key)) { P->IgnoredProperties.Add(Pair.Key); } }
		for (const TPair<FString, FUnityTexEnvLite>& Pair : M.Textures) { if (!W.Declares(Pair.Key)) { P->IgnoredProperties.Add(Pair.Key); } }
	}
	if (!P->IgnoredProperties.IsEmpty())
	{
		TArray<FString> Names = P->IgnoredProperties.Array(); Names.Sort();
		const int32 Count = Names.Num();
		if (Count > 16) { Names.SetNum(16); Names.Add(TEXT("...")); }
		W.Warn(FString::Printf(TEXT("Ignored %d saved properties the shader does not declare (left by an earlier shader): %s"), Count, *FString::Join(Names, TEXT(", "))));
	}
	return P;
}

void PrepareUnityShaderConversions(FlilToonUnityPackageImportContext& Context)
{
	TSet<FString> Animated;
	for (const auto& Clip : Context.UnityAnimationClips)
	{
		for (const auto& Curve : Clip.PropertyCurves)
		{
			if (!Curve.Attribute.StartsWith(TEXT("material."))) { continue; }
			FString Key = Curve.Attribute.Mid(9); int32 Dot; if (Key.FindChar('.', Dot)) { Key.LeftInline(Dot); } Animated.Add(Key);
		}
		for (const auto& Curve : Clip.ObjectCurves) { if (Curve.Attribute.StartsWith(TEXT("material."))) { Animated.Add(Curve.Attribute.Mid(9)); } }
	}
	for (auto& Material : Context.UnityMaterials) { Material.ConversionPlan = PlanUnityShaderConversion(Material, Animated); }
}

FlilToonMaterialDefinition ExecuteUnityShaderConversion(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& M)
{
	if (!M.ConversionPlan) { M.ConversionPlan = PlanUnityShaderConversion(M); }
	auto& P = *M.ConversionPlan;
	if (P.Identity.Family == EUnityToonShader::LilToon) { return BuildlilToonMaterialDefinitionFromUnityMaterial(Context, M); }
	FlilToonMaterialDefinition D = P.Definition;
	// Keep the additive fold these shaders had before lilToon's Max became the
	// default; their own ForwardAdd blend settings are not translated.
	D.Lighting.AdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	D.Outline.OutlineAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	D.Fur.FurAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	UE::lilToon::UnityMaterial::Private::ApplyUnityMaterialColorPolicy(Context, D);
	for (const auto& B : P.Textures)
	{
		const auto* T = M.Textures.Find(B.Source);
		UTexture2D* Texture = ResolveUnityShaderTexture(Context,M,B,P.Warnings);
		if (!SetTexture(D, B.Destination, Texture)) { P.Warnings.AddUnique(TEXT("Invalid texture destination: ") + B.Destination); }
		if (T && T->Texture.IsValid() && T->Texture.FileId != 0 && !Texture) { P.Warnings.AddUnique(TEXT("Missing texture: ") + B.Source); }
	}
	for (const auto& B : P.Bakes)
	{
		if (auto* Texture = BakeUnityShaderTexture(Context, M, B, P.Warnings))
		{
			SetTexture(D, B.Destination, Texture);
		}
	}
	FitUnityShaderRamp(Context, M, P, D);
	M.UsedProperties.Append(P.UsedProperties);
	::lilToon::CompiledMaterial::NormalizeDefinition(D);
	if (Context.Report)
	{
		const FString Guid = M.Source ? M.Source->UnityGuid : FString(), Path = M.Source ? M.Source->UnityPath : FString();
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("ShaderConversionProfile"), P.Identity.Profile + TEXT("; ") + P.Identity.Evidence, Guid, Path);
		for (const FString& Warning : P.Warnings) { AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ShaderConversionApproximation"), Warning, Guid, Path); }
	}
	return D;
}
