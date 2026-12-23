#include "UnityShaderResolver.h"
#include "UnityShaderConversion.h"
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
	ParseUnityShaderDeclarations(ShaderSource, Material);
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
	}
}

}

/** Unity's built-in shaders all live in "unity_builtin_extra"; the fileID names the shader. */
static void ApplyBuiltinShader(FUnityMaterialData& Material)
{
	if (!Material.ShaderGuid.Equals(TEXT("0000000000000000f000000000000000"), ESearchCase::IgnoreCase)) { return; }
	struct FBuiltin
	{
		int64 FileId;
		const TCHAR* Name;
		int32 Queue;
		const TCHAR* RenderType;
	};
	static const FBuiltin Builtins[] = {
		{45, TEXT("Standard (Specular setup)"), 2000, TEXT("Opaque")},
		{46, TEXT("Standard"), 2000, TEXT("Opaque")},
		{10750, TEXT("Unlit/Transparent"), 3000, TEXT("Transparent")},
		{10751, TEXT("Unlit/Transparent Cutout"), 2450, TEXT("TransparentCutout")},
		{10752, TEXT("Unlit/Texture"), 2000, TEXT("Opaque")},
		{10755, TEXT("Unlit/Color"), 2000, TEXT("Opaque")},
	};
	for (const FBuiltin& Builtin : Builtins)
	{
		if (Builtin.FileId == Material.ShaderFileId)
		{
			Material.ShaderResolution = EUnityShaderResolution::Builtin;
			Material.ShaderDeclaredName = Builtin.Name;
			Material.ResolvedShaderDefaultRenderQueue = Builtin.Queue;
			Material.ResolvedShaderRenderType = Builtin.RenderType;
			return;
		}
	}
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
	ApplyBuiltinShader(Material);
}
