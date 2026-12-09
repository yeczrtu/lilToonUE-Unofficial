#include "UnityShaderResolver.h"
#include "UnitylilToonShaders.h"

#include "UnityMaterialParser.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
const FUnityKnownShader KnownShaders[] = {
#include "UnityKnownShaders.generated.inl"
};

// Unity regenerates these folders; a project's package sources are indexed from Library/PackageCache explicitly.
bool IsSkippedSearchFolder(const FString& Name)
{
	for (const TCHAR* Skipped : {TEXT("Library"), TEXT("Temp"), TEXT("Logs"), TEXT("obj"), TEXT("UserSettings")})
	{
		if (Name.Equals(Skipped, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return Name.StartsWith(TEXT("."));
}

FString ReadUnityMetaGuid(const FString& MetaText)
{
	TArray<FString> Lines;
	MetaText.ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		FString Trimmed = Line.TrimStartAndEnd();
		if (!Trimmed.StartsWith(TEXT("guid:")))
		{
			continue;
		}
		Trimmed = Trimmed.Mid(5).TrimStartAndEnd().ToLower();
		if (Trimmed.Len() != 32)
		{
			return FString();
		}
		for (const TCHAR Character : Trimmed)
		{
			if (!FChar::IsHexDigit(Character))
			{
				return FString();
			}
		}
		return Trimmed;
	}
	return FString();
}

/** Adds every .shader/.lilcontainer below Folder, keyed by the GUID of its .meta; the first copy of a GUID wins. */
int32 IndexShaderMetas(const FString& Folder, const FString& DisplayRoot, TMap<FString, TPair<FString, FString>>& ShadersByGuid)
{
	int32 Added = 0;
	TArray<FString> Pending{Folder};
	while (!Pending.IsEmpty())
	{
		const FString Current = Pending.Pop(EAllowShrinking::No);
		IFileManager::Get().IterateDirectory(*Current, [&](const TCHAR* Path, const bool bIsDirectory)
		{
			const FString Item(Path);
			if (bIsDirectory)
			{
				if (!IsSkippedSearchFolder(FPaths::GetCleanFilename(Item)))
				{
					Pending.Add(Item);
				}
				return true;
			}
			if (!Item.EndsWith(TEXT(".shader.meta"), ESearchCase::IgnoreCase) &&
				!Item.EndsWith(TEXT(".lilcontainer.meta"), ESearchCase::IgnoreCase))
			{
				return true;
			}
			const FString Asset = Item.LeftChop(5);
			FString MetaText;
			if (!FPaths::FileExists(Asset) || !FFileHelper::LoadFileToString(MetaText, *Item))
			{
				return true;
			}
			const FString Guid = ReadUnityMetaGuid(MetaText);
			if (Guid.IsEmpty() || ShadersByGuid.Contains(Guid))
			{
				return true;
			}
			FString DisplayPath = Asset;
			FPaths::MakePathRelativeTo(DisplayPath, *(DisplayRoot / TEXT("")));
			ShadersByGuid.Add(Guid, TPair<FString, FString>(Asset, DisplayPath));
			++Added;
			return true;
		});
	}
	return Added;
}

void EnsureSearchDirectoryShaders(FlilToonUnityPackageImportContext& Context)
{
	if (Context.bSearchDirectoryShadersIndexed)
	{
		return;
	}
	Context.bSearchDirectoryShadersIndexed = true;
	for (const FString& Directory : Context.Options.UnityShaderSearchDirectories)
	{
		FString Root = FPaths::ConvertRelativePathToFull(Directory);
		FPaths::NormalizeDirectoryName(Root);
		if (!IFileManager::Get().DirectoryExists(*Root))
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityShaderSearchDirectoryMissing"),
				FString::Printf(TEXT("Unity shader search directory does not exist: %s"), *Root));
			continue;
		}
		// A Unity project keeps its own shaders in Assets, embedded and VPM packages in Packages,
		// and registry packages in Library/PackageCache.
		TArray<FString> Folders;
		for (const TCHAR* Child : {TEXT("Assets"), TEXT("Packages"), TEXT("Library/PackageCache")})
		{
			if (IFileManager::Get().DirectoryExists(*(Root / Child)))
			{
				Folders.Add(Root / Child);
			}
		}
		if (Folders.IsEmpty())
		{
			Folders.Add(Root);
		}
		int32 Added = 0;
		for (const FString& Folder : Folders)
		{
			Added += IndexShaderMetas(Folder, Root, Context.SearchDirectoryShadersByGuid);
		}
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityShaderSearchDirectoryIndexed"),
			FString::Printf(TEXT("Indexed %d shaders under %s."), Added, *Root));
	}
}

void ApplyShaderSource(
	FUnityMaterialData& Material,
	const FString& UnityPath,
	const FString& ShaderSource,
	const bool bHasAsset,
	const EUnityShaderResolution Resolution)
{
	Material.ShaderPath = UnityPath;
	Material.ShaderResolution = Resolution;
	ParseUnityShaderConversionMetadata(ShaderSource, Material);
	// Only ShaderLab declares a Properties block; a .lilcontainer or ShaderGraph keeps its declarations unknown.
	if (!UnityPath.EndsWith(TEXT(".shader"), ESearchCase::IgnoreCase))
	{
		Material.bShaderDeclaredPropertiesKnown = false;
		Material.ShaderDeclaredProperties.Reset();
	}
	Material.bResolvedShaderSourceAvailable =
		bHasAsset &&
		!ShaderSource.TrimStartAndEnd().IsEmpty();
	// A lilToon-based .shader the lilToon table does not list is read for the passes it draws.
	Material.ResolvedShaderlilToonSource.Reset();
	Material.ResolvedShaderlilToonSourceError.Reset();
	if (Material.bResolvedShaderSourceAvailable && UnityPath.EndsWith(TEXT(".shader"), ESearchCase::IgnoreCase) &&
		(ShaderSource.Contains(TEXT("LIL_")) || ShaderSource.Contains(TEXT("ltspass"))))
	{
		FUnitylilToonParsedShader Parsed;
		if (ParseUnitylilToonShaderSource(ShaderSource, Parsed, Material.ResolvedShaderlilToonSourceError))
		{
			const bool blilToonPasses = Parsed.Passes.ContainsByPredicate([](const FUnitylilToonPassInfo& Pass)
			{
				return Pass.Defines != 0 || Pass.Render != INDEX_NONE;
			});
			if (blilToonPasses)
			{
				Material.ResolvedShaderlilToonSource = MakeShared<FUnitylilToonParsedShader>(MoveTemp(Parsed));
			}
		}
	}
	Material.bResolvedShaderDefinesFakeShadow =
		Material.bResolvedShaderSourceAvailable &&
		UnityShaderSourceDefinesFakeShadow(ShaderSource);
	if (Material.bResolvedShaderSourceAvailable)
	{
		const TOptional<int32> ParsedQueue =
			ParseUnityShaderDefaultRenderQueue(ShaderSource);
		// Unity uses Geometry (2000) when a SubShader omits the Queue tag (Shader.renderQueue, measured).
		// A resolved shader therefore always supplies an authoritative default,
		// while INDEX_NONE remains reserved for unavailable shader source.
		Material.ResolvedShaderDefaultRenderQueue = ParsedQueue.Get(2000);
		const FUnityShaderRenderStateSource State = ParseUnityShaderRenderState(ShaderSource);
		Material.ResolvedShaderRenderType = State.RenderType;
		Material.ResolvedShaderCull = State.Cull;
		Material.ResolvedShaderZWrite = State.ZWrite;
		Material.ResolvedShaderZTest = State.ZTest;
		Material.ResolvedShaderBlend = State.Blend;
	}
}

void ApplyKnownShader(FUnityMaterialData& Material, const FUnityKnownShader& Known)
{
	Material.ShaderResolution = EUnityShaderResolution::KnownCatalog;
	Material.ShaderDeclaredName = Known.DeclaredName;
	FString SourcePath = Known.Source;
	int32 PathStart = INDEX_NONE;
	if (SourcePath.FindChar(TEXT(':'), PathStart))
	{
		SourcePath.RightChopInline(PathStart + 1);
	}
	Material.ShaderPath = SourcePath;
	Material.ResolvedShaderDefaultRenderQueue = Known.Queue;
	Material.ResolvedShaderRenderType = Known.RenderType;
	Material.ResolvedShaderCull = Known.Cull;
	Material.ResolvedShaderZWrite = Known.ZWrite;
	Material.ResolvedShaderZTest = Known.ZTest;
	Material.ResolvedShaderBlend = Known.Blend;
	TArray<FString> Names;
	FString(Known.RenderStateProperties).ParseIntoArrayWS(Names);
	Material.ShaderRenderStateProperties.Append(Names);
	Material.bShaderRenderStatePropertiesKnown = true;
}
}

// Unity's built-in shaders all live in "unity_builtin_extra"; the fileID names
// the shader. Only shaders whose state is fixed and widely used are listed. The fileIDs, queues and
// RenderType tags were read through the public editor API, the render states from the MIT-licensed
// built-in shader source.
static const FUnityKnownShader* FindBuiltinUnityShader(const FString& Guid, int64 FileId)
{
	if (!Guid.Equals(TEXT("0000000000000000f000000000000000"), ESearchCase::IgnoreCase))
	{
		return nullptr;
	}
	struct FBuiltin
	{
		int64 FileId;
		FUnityKnownShader Shader;
	};
	static const FBuiltin Builtins[] = {
		{46, {TEXT("0000000000000000f000000000000000"), EUnityToonShader::Unknown, TEXT("Standard"), 2000, TEXT("Opaque"), TEXT("Back"), TEXT("[_ZWrite]"), TEXT(""), TEXT("[_SrcBlend] [_DstBlend]"), TEXT("_SrcBlend _DstBlend _ZWrite"), TEXT("builtin:Standard")}},
		{45, {TEXT("0000000000000000f000000000000000"), EUnityToonShader::Unknown, TEXT("Standard (Specular setup)"), 2000, TEXT("Opaque"), TEXT("Back"), TEXT("[_ZWrite]"), TEXT(""), TEXT("[_SrcBlend] [_DstBlend]"), TEXT("_SrcBlend _DstBlend _ZWrite"), TEXT("builtin:StandardSpecular")}},
		{10750, {TEXT("0000000000000000f000000000000000"), EUnityToonShader::Unknown, TEXT("Unlit/Transparent"), 3000, TEXT("Transparent"), TEXT("Back"), TEXT("Off"), TEXT(""), TEXT("SrcAlpha OneMinusSrcAlpha"), TEXT(""), TEXT("builtin:Unlit-Alpha")}},
		{10751, {TEXT("0000000000000000f000000000000000"), EUnityToonShader::Unknown, TEXT("Unlit/Transparent Cutout"), 2450, TEXT("TransparentCutout"), TEXT("Back"), TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT("builtin:Unlit-AlphaTest")}},
		{10752, {TEXT("0000000000000000f000000000000000"), EUnityToonShader::Unknown, TEXT("Unlit/Texture"), 2000, TEXT("Opaque"), TEXT("Back"), TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT("builtin:Unlit-Normal")}},
		{10755, {TEXT("0000000000000000f000000000000000"), EUnityToonShader::Unknown, TEXT("Unlit/Color"), 2000, TEXT("Opaque"), TEXT("Back"), TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT("builtin:Unlit-Color")}},
	};
	for (const FBuiltin& Builtin : Builtins)
	{
		if (Builtin.FileId == FileId)
		{
			return &Builtin.Shader;
		}
	}
	return nullptr;
}

const FUnityKnownShader* FindKnownUnityShader(const FString& Guid)
{
	static const TMap<FString, const FUnityKnownShader*> ShadersByGuid = []
	{
		TMap<FString, const FUnityKnownShader*> Result;
		for (const FUnityKnownShader& Shader : KnownShaders)
		{
			Result.Add(Shader.Guid, &Shader);
		}
		return Result;
	}();
	return ShadersByGuid.FindRef(Guid.ToLower());
}

void ResolveUnityMaterialShader(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material)
{
	if (Material.ShaderGuid.IsEmpty())
	{
		return;
	}
	if (FUnityPackageFileEntry* const* ShaderEntry = Context.EntriesByGuid.Find(Material.ShaderGuid))
	{
		ApplyShaderSource(
			Material,
			(*ShaderEntry)->UnityPath,
			BytesToString((*ShaderEntry)->AssetBytes),
			(*ShaderEntry)->bHasAsset,
			EUnityShaderResolution::Package);
		return;
	}
	EnsureSearchDirectoryShaders(Context);
	if (const TPair<FString, FString>* Found = Context.SearchDirectoryShadersByGuid.Find(Material.ShaderGuid.ToLower()))
	{
		FString ShaderSource;
		if (FFileHelper::LoadFileToString(ShaderSource, *Found->Key))
		{
			ApplyShaderSource(Material, Found->Value, ShaderSource, true, EUnityShaderResolution::SearchDirectory);
			return;
		}
	}
	if (const FUnityKnownShader* Known = FindKnownUnityShader(Material.ShaderGuid))
	{
		ApplyKnownShader(Material, *Known);
	}
	else if (const FUnityKnownShader* Builtin = FindBuiltinUnityShader(Material.ShaderGuid, Material.ShaderFileId))
	{
		ApplyKnownShader(Material, *Builtin);
	}
}
