#include "UnityProjectSettingsParser.h"

#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityYamlPrimitives.h"
#include "lilToonImportReport.h"
#include "Misc/FileHelper.h"

bool IsUnityProjectSettingsEntry(const FUnityPackageFileEntry& Entry)
{
	FString UnityPath = Entry.UnityPath;
	UnityPath.ReplaceInline(TEXT("\\"), TEXT("/"));
	UnityPath = UnityPath.ToLower();
	return Entry.bHasAsset &&
		(UnityPath.EndsWith(TEXT("projectsettings/projectsettings.asset")) ||
		 UnityPath.EndsWith(TEXT("projectsettings/graphicssettings.asset")) ||
		 UnityPath.EndsWith(TEXT("projectsettings/qualitysettings.asset")));
}

bool ParseUnityProjectSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry)
{
	FString Text;
	if (Entry.AssetBytes.Num() > 0)
	{
		Text = BytesToString(Entry.AssetBytes);
	}
	else if (!Entry.AssetTempFilename.IsEmpty())
	{
		FFileHelper::LoadFileToString(Text, *Entry.AssetTempFilename);
	}

	int32 ActiveColorSpace = INDEX_NONE;
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, false);
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (!Trimmed.StartsWith(TEXT("m_ActiveColorSpace:")))
		{
			continue;
		}

		FString ValueText;
		if (Trimmed.Split(TEXT(":"), nullptr, &ValueText))
		{
			ActiveColorSpace = FCString::Atoi(*ValueText.TrimStartAndEnd());
		}
		break;
	}

	if (ActiveColorSpace == INDEX_NONE)
	{
		return false;
	}

	Context.SourceUnityColorSpace = ActiveColorSpace == 0
		? ElilToonSourceUnityColorSpace::Gamma
		: ElilToonSourceUnityColorSpace::Linear;
	Context.bSourceUnityColorSpaceDetectedFromProjectSettings = true;
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnityProjectColorSpace"),
		FString::Printf(
			TEXT("Unity ProjectSettings color space detected: %s"),
			Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? TEXT("Gamma") : TEXT("Linear")),
		Entry.UnityGuid,
		Entry.UnityPath);
	return true;
}
