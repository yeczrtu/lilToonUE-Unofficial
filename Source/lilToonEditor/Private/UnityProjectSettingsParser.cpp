#include "UnityProjectSettingsParser.h"

#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityYamlPrimitives.h"
#include "lilToonUnityPackageImportData.h"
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

bool IsUnitySceneEntry(const FUnityPackageFileEntry& Entry)
{
	return Entry.bHasAsset && Entry.Extension == TEXT("unity");
}

void ParseUnitySceneRenderSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry)
{
	if (!Context.Report)
	{
		return;
	}

	const FString Text = BytesToString(Entry.AssetBytes);
	if (Text.IsEmpty())
	{
		return;
	}

	TArray<FString> Blocks;
	Text.ParseIntoArray(Blocks, TEXT("--- !u!"), true);
	for (const FString& Block : Blocks)
	{
		if (!HasUnityYamlClass(Block, TEXT("RenderSettings")))
		{
			continue;
		}

		FlilToonUnityPackageLightingSummary& Summary = Context.Report->LightingSummaries.AddDefaulted_GetRef();
		Summary.SourceUnityPath = Entry.UnityPath;
		Summary.SourceUnityGuid = Entry.UnityGuid;
		Summary.bHasRenderSettings = true;

		TArray<FString> Lines;
		Block.ParseIntoArrayLines(Lines, false);
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStartAndEnd();
			FString FogValue;
			if (ExtractInlineValue(Trimmed, TEXT("m_Fog"), FogValue)) Summary.bFog = FCString::Atoi(*FogValue) != 0;
			if (ExtractInlineValue(Trimmed, TEXT("m_FogMode"), FogValue)) Summary.FogMode = FCString::Atoi(*FogValue);
			if (Trimmed.StartsWith(TEXT("m_FogColor:"))) Summary.FogColor = ParseUnityColor(Trimmed);
			if (ExtractInlineValue(Trimmed, TEXT("m_FogDensity"), FogValue)) Summary.FogDensity = ParseFloatValue(FogValue, Summary.FogDensity);
			if (ExtractInlineValue(Trimmed, TEXT("m_LinearFogStart"), FogValue)) Summary.FogStart = ParseFloatValue(FogValue, Summary.FogStart);
			if (ExtractInlineValue(Trimmed, TEXT("m_LinearFogEnd"), FogValue)) Summary.FogEnd = ParseFloatValue(FogValue, Summary.FogEnd);
			if (Trimmed.StartsWith(TEXT("m_AmbientSkyColor:")))
			{
				Summary.AmbientSkyColor = ParseUnityColor(Trimmed);
			}
			else if (Trimmed.StartsWith(TEXT("m_AmbientEquatorColor:")))
			{
				Summary.AmbientEquatorColor = ParseUnityColor(Trimmed);
			}
			else if (Trimmed.StartsWith(TEXT("m_AmbientGroundColor:")))
			{
				Summary.AmbientGroundColor = ParseUnityColor(Trimmed);
			}
			else if (Trimmed.StartsWith(TEXT("m_AmbientIntensity:")))
			{
				FString ValueText;
				if (ExtractInlineValue(Trimmed, TEXT("m_AmbientIntensity"), ValueText))
				{
					Summary.AmbientIntensity = ParseFloatValue(ValueText, Summary.AmbientIntensity);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_AmbientMode:")))
			{
				FString ValueText;
				if (ExtractInlineValue(Trimmed, TEXT("m_AmbientMode"), ValueText))
				{
					Summary.AmbientMode = FCString::Atoi(*ValueText);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_ReflectionIntensity:")))
			{
				FString ValueText;
				if (ExtractInlineValue(Trimmed, TEXT("m_ReflectionIntensity"), ValueText))
				{
					Summary.ReflectionIntensity = ParseFloatValue(ValueText, Summary.ReflectionIntensity);
				}
			}
			else if (Trimmed.StartsWith(TEXT("m_SkyboxMaterial:")))
			{
				const FUnityObjectRefLite SkyboxRef = ParseUnityObjectRef(Trimmed);
				Summary.SkyboxMaterialGuid = SkyboxRef.Guid;
				if (!SkyboxRef.Guid.IsEmpty())
				{
					if (FUnityPackageFileEntry* const* SkyboxEntry = Context.EntriesByGuid.Find(SkyboxRef.Guid))
					{
						Summary.SkyboxMaterialPath = (*SkyboxEntry)->UnityPath;
					}
				}
			}
		}

		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityRenderSettingsCaptured"),
			FString::Printf(
				TEXT("Unity scene RenderSettings were captured for lighting parity reference. AmbientMode=%d, AmbientIntensity=%.3f."),
				Summary.AmbientMode,
				Summary.AmbientIntensity),
			Entry.UnityGuid,
			Entry.UnityPath);
		return;
	}
}

void ApplyUnityPackageColorSpaceFallbackPolicy(FlilToonUnityPackageImportContext& Context)
{
	if (Context.bSourceUnityColorSpaceDetectedFromProjectSettings)
	{
		return;
	}

	if (Context.bPreferGammaFallbackWhenProjectSettingsMissing &&
		Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma)
	{
		AddDiagnosticWithActions(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityProjectColorSpaceFallbackGamma"),
			TEXT("Unity ProjectSettings was not included in the package. The importer is using the configured Gamma fallback source color space."),
			{
				TEXT("If the original Unity project uses Linear color space, set UnityPackageFallbackSourceColorSpace to Linear and reimport into a fresh root."),
				TEXT("Use Debug View = MainTextureRaw/MainTexture/MaterialShaderBaseColor to separate texture import from shader color-space math.")
			});
	}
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


namespace
{
FString ReadPipelineEntry(const FUnityPackageFileEntry& Entry)
{
    FString Text = BytesToString(Entry.AssetBytes);
    if (Text.IsEmpty() && !Entry.AssetTempFilename.IsEmpty()) FFileHelper::LoadFileToString(Text, *Entry.AssetTempFilename);
    return Text;
}

bool ReadPipelineReference(const FString& Value, FString& Guid)
{
    FString FileId;
    if (!ExtractInlineMapValue(Value, TEXT("fileID"), FileId) || !IsUnityFloatLiteral(FileId)) return false;
    const double NumericFileId = FCString::Atod(*FileId);
    if (!FMath::IsFinite(NumericFileId) || FMath::FloorToDouble(NumericFileId) != NumericFileId) return false;
    const FUnityObjectRefLite Ref = ParseUnityObjectRef(Value);
    Guid = Ref.FileId == 0 ? FString() : Ref.Guid;
    return Ref.FileId == 0 || !Guid.IsEmpty();
}

ElilToonMaterialRenderPipeline IdentifyPipelineAsset(const FlilToonUnityPackageImportContext& Context, const FString& Guid)
{
    if (Guid.IsEmpty()) return ElilToonMaterialRenderPipeline::BuiltIn;
    FUnityPackageFileEntry* const* Entry = Context.EntriesByGuid.Find(Guid);
    if (!Entry || !*Entry) return ElilToonMaterialRenderPipeline::ProjectDefault;
    TArray<FString> Lines;
    ReadPipelineEntry(**Entry).ParseIntoArrayLines(Lines);
    for (const FString& Line : Lines)
    {
        FString Value;
        if (!ExtractInlineValue(Line.TrimStartAndEnd(), TEXT("m_Script"), Value)) continue;
        const FString ScriptGuid = ParseUnityObjectRef(Value).Guid;
        // The m_Script GUIDs that URP / HDRP 14.0.12 write for their pipeline assets in Unity 2022.3
        // (measured); never infer from an asset's user-defined name.
        if (ScriptGuid == TEXT("bf2edee5c58d82540a51f03df9d42094")) return ElilToonMaterialRenderPipeline::URP;
        if (ScriptGuid == TEXT("0cf1dab834d4ec34195b920ea7bbf9ec")) return ElilToonMaterialRenderPipeline::HDRP;
    }
    return ElilToonMaterialRenderPipeline::ProjectDefault;
}
}

void ResolveUnityPipelineSettings(FlilToonUnityPackageImportContext& Context)
{
    Context.SourceRenderPipeline = ElilToonMaterialRenderPipeline::ProjectDefault;
    Context.bSourceLightsUseLinearIntensityDetected = false;
    Context.bSourceLightsUseLinearIntensity = false;
    Context.SourceRenderPipelineAssetGuid.Reset();
    bool bGraphicsReferenceKnown = false;
    FString GraphicsGuid;
    TArray<FString> QualityGuids;
    TArray<bool> QualityKnown;
    int32 CurrentQuality = INDEX_NONE;
    int32 QualityIndex = INDEX_NONE;
    bool bQualitySettingsSeen = false;
    bool bInQualityList = false;
    for (const FUnityPackageFileEntry& Entry : Context.Entries)
    {
        FString Path = Entry.UnityPath.Replace(TEXT("\\"), TEXT("/")).ToLower();
        const bool bGraphics = Path.EndsWith(TEXT("projectsettings/graphicssettings.asset"));
        const bool bQuality = Path.EndsWith(TEXT("projectsettings/qualitysettings.asset"));
        if (!bGraphics && !bQuality) continue;
        bQualitySettingsSeen |= bQuality;
        TArray<FString> Lines;
        ReadPipelineEntry(Entry).ParseIntoArrayLines(Lines);
        for (const FString& Line : Lines)
        {
            const FString Trimmed = Line.TrimStartAndEnd();
            FString Value;
            if (bGraphics)
            {
                if (ExtractInlineValue(Trimmed, TEXT("m_CustomRenderPipeline"), Value))
                    bGraphicsReferenceKnown = ReadPipelineReference(Value, GraphicsGuid);
                if (ExtractInlineValue(Trimmed, TEXT("m_LightsUseLinearIntensity"), Value) && (Value == TEXT("0") || Value == TEXT("1")))
                {
                    Context.bSourceLightsUseLinearIntensityDetected = true;
                    Context.bSourceLightsUseLinearIntensity = Value == TEXT("1");
                }
            }
            if (bQuality)
            {
                if (ExtractInlineValue(Trimmed, TEXT("m_CurrentQuality"), Value) && IsUnityFloatLiteral(Value)) CurrentQuality = FCString::Atoi(*Value);
                if (Trimmed == TEXT("m_QualitySettings:")) { bInQualityList = true; continue; }
                if (bInQualityList && Trimmed.StartsWith(TEXT("- serializedVersion:")))
                {
                    QualityIndex = QualityGuids.AddDefaulted();
                    QualityKnown.Add(false);
                }
                if (bInQualityList && QualityIndex != INDEX_NONE && ExtractInlineValue(Trimmed, TEXT("customRenderPipeline"), Value))
                    QualityKnown[QualityIndex] = ReadPipelineReference(Value, QualityGuids[QualityIndex]);
                if (bInQualityList && Trimmed.StartsWith(TEXT("m_"))) bInQualityList = false;
            }
        }
    }
    bool bKnown = bGraphicsReferenceKnown;
    FString SelectedGuid = GraphicsGuid;
    FString Selection = TEXT("GraphicsSettings");
    if (bQualitySettingsSeen)
    {
        // Quality overrides Graphics. An absent active level cannot be safely guessed from the first entry.
        if (!QualityGuids.IsValidIndex(CurrentQuality) || !QualityKnown[CurrentQuality]) bKnown = false;
        else if (!QualityGuids[CurrentQuality].IsEmpty())
        {
            SelectedGuid = QualityGuids[CurrentQuality];
            bKnown = true;
            Selection = FString::Printf(TEXT("QualitySettings[%d]"), CurrentQuality);
        }
    }
    if (bKnown)
    {
        Context.SourceRenderPipelineAssetGuid = SelectedGuid;
        Context.SourceRenderPipeline = IdentifyPipelineAsset(Context, SelectedGuid);
    }
    const bool bDetected = Context.SourceRenderPipeline != ElilToonMaterialRenderPipeline::ProjectDefault;
    Context.SourceRenderPipelineDetection = bDetected ? Selection : TEXT("Unknown; project default retained");
    AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info,
        bDetected ? TEXT("UnityRenderPipelineDetected") : TEXT("UnityRenderPipelineUnknown"),
        FString::Printf(TEXT("Pipeline=%s; selection=%s; asset=%s; serialized lightsUseLinearIntensity=%s. URP/HDRP runtime light settings take precedence over the serialized flag."),
            *StaticEnum<ElilToonMaterialRenderPipeline>()->GetNameStringByValue(static_cast<int64>(Context.SourceRenderPipeline)),
            *Context.SourceRenderPipelineDetection, *Context.SourceRenderPipelineAssetGuid,
            Context.bSourceLightsUseLinearIntensityDetected ? (Context.bSourceLightsUseLinearIntensity ? TEXT("true") : TEXT("false")) : TEXT("unknown (Built-in default false)")));
}
