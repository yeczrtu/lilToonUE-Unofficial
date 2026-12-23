#include "UnityShaderConversion.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "UnityToLilToonMaterialTranslatorInternal.h"
#include "Internationalization/Regex.h"
#include "Misc/Paths.h"
#include "String/LexFromString.h"
#include "lilToonCompiledMaterial.h"

using namespace UE::lilToon::UnityMaterial::Private;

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

bool IslilToonShaderName(const FString& Name)
{
	for (const TCHAR* Prefix : {TEXT("liltoon"), TEXT("hidden/liltoon"), TEXT("lil/"), TEXT("_lil/"), TEXT("hidden/ltspass_")})
	{
		if (Name.StartsWith(Prefix, ESearchCase::IgnoreCase)) { return true; }
	}
	return false;
}

bool IslilToonMaterial(const FUnityMaterialData& Material)
{
	// The established identity is authoritative, including optional and pass shaders whose
	// declarations do not begin with "lilToon".
	if (FindKnownUnitylilToonShader(Material) || (Material.bResolvedShaderSourceAvailable && Material.bResolvedShaderDefinesFakeShadow)) { return true; }
	// Unity ignores what an earlier shader saved, so saved names alone never identify a missing shader.
	if (Material.ShaderResolution == EUnityShaderResolution::Unresolved) { return false; }
	if (Material.ShaderResolution == EUnityShaderResolution::Builtin) { return false; }
	if (IslilToonShaderName(Material.ShaderDeclaredName) || HasUnitylilToonShaderIdentity(Material)) { return true; }
	const auto Has = [&Material](const TCHAR* Key)
	{
		return Material.bShaderDeclaredPropertiesKnown
			? Material.ShaderDeclaredProperties.Contains(Key)
			: Material.Floats.Contains(Key) || Material.Colors.Contains(Key) || Material.Textures.Contains(Key);
	};
	return Has(TEXT("_lilToonVersion")) || (Material.bShaderDeclaredPropertiesKnown
		? HasUnitylilToonPropertySet(Has, Has, Has)
		: HasUnitylilToonPropertySet(Material));
}

/** Base texture, color, blending and culling only: the features of other shaders are not converted. */
FlilToonMaterialDefinition BuildBasicMaterialDefinition(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material)
{
	FlilToonMaterialDefinition Definition;
	ApplyUnityMaterialColorPolicy(Context, Definition);
	Definition.Lighting.bUseShadow = Definition.Rim.bUseRim = Definition.Outline.bUseOutline = Definition.Reflection.bUseReflection = false;

	const FString TextureKey = Material.Textures.Contains(TEXT("_MainTex")) ? TEXT("_MainTex") : TEXT("_BaseMap");
	const FString ColorKey = Material.Colors.Contains(TEXT("_Color")) ? TEXT("_Color") : TEXT("_BaseColor");
	Definition.Main.MainTex = ResolveTextureAndMark(Context, Material, TextureKey);
	Definition.Main.MainTex_ST = ResolveST(Material, TextureKey);
	Definition.Main.BaseColor = ResolveMaterialColor(Material, ColorKey, FLinearColor::White);
	Definition.Main.AlphaCutoff = ResolveFloat(Material, TEXT("_Cutoff"), 0.5f);

	// Folder names are user data; only the declaration and the file name name a variant.
	const FString Name = (Material.ShaderDeclaredName + TEXT(" ") + FPaths::GetBaseFilename(Material.ShaderPath)).ToLower();
	const FString RenderType = (Material.StringTags.FindRef(TEXT("RenderType")) + TEXT(" ") + Material.ResolvedShaderRenderType).ToLower();
	const int32 Queue = Material.CustomRenderQueue >= 0 ? Material.CustomRenderQueue : Material.ResolvedShaderDefaultRenderQueue;
	const bool bCutout = RenderType.Contains(TEXT("cutout")) || Name.Contains(TEXT("cutout")) || (Queue >= 2450 && Queue <= 2500);
	const bool bTransparent = !bCutout && (Queue > 2500 || RenderType.Contains(TEXT("transparent")) || Name.Contains(TEXT("transparent")));
	auto& State = Definition.RenderState;
	State.BlendMode = bTransparent ? ElilToonBlendMode::Transparent : bCutout ? ElilToonBlendMode::Cutout : ElilToonBlendMode::Opaque;
	State.bZWrite = !bTransparent;
	State.SrcBlend = bTransparent ? ElilToonRenderBlendFactor::SrcAlpha : ElilToonRenderBlendFactor::One;
	State.DstBlend = bTransparent ? ElilToonRenderBlendFactor::OneMinusSrcAlpha : ElilToonRenderBlendFactor::Zero;
	State.CullMode = ConvertUnityCullMode(ResolveFloat(Material, TEXT("_Cull"), 2.0f));
	if (!bTransparent && !bCutout) { Definition.Main.BaseColor.A = 1.0f; }
	Definition.Import.UnityRenderQueue = FMath::Clamp(Queue >= 0 ? Queue : bTransparent ? 3000 : bCutout ? 2450 : 2000, 0, 5000);
	::lilToon::CompiledMaterial::NormalizeDefinition(Definition);

	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ShaderNotConverted"),
		FString::Printf(TEXT("%s does not use a lilToon shader (%s). Only its base texture and color were imported."),
			*Material.Name, !Material.ShaderDeclaredName.IsEmpty() ? *Material.ShaderDeclaredName : TEXT("shader not found")),
		Material.Source ? Material.Source->UnityGuid : FString(), Material.Source ? Material.Source->UnityPath : FString());
	return Definition;
}
}

void ParseUnityShaderDeclarations(const FString& Source, FUnityMaterialData& Material)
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

FlilToonMaterialDefinition BuildUnityMaterialDefinition(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material)
{
	return IslilToonMaterial(Material)
		? BuildlilToonMaterialDefinitionFromUnityMaterial(Context, Material)
		: BuildBasicMaterialDefinition(Context, Material);
}
