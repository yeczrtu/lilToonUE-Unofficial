#include "lilToonUnityPackageImporterInternal.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "UnityYamlPrimitives.h"
#include "Misc/PackageName.h"
#include "UnityShaderConversion.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "HAL/FileManager.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "lilToonColor.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonUnityPackageImportData.h"

namespace UE::lilToon::UnityPackage::Private
{
TArray<FPriorUnityMaterialCandidate> FindPriorMaterialSettingsCandidates(const FlilToonUnityPackageImportContext& Context)
{
	const FString Root = Context.RequestedDestinationRoot.IsEmpty() ? Context.DestinationRoot : Context.RequestedDestinationRoot;
	TArray<FPriorUnityMaterialCandidate> Result;
	if (!FPackageName::IsValidLongPackageName(Root)) return Result;
	TSet<UlilToonUnityPackageImportReport*> Reports;
	FAssetRegistryModule& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	Registry.Get().ScanPathsSynchronous({Root}, false);
	FARFilter Filter;
	Filter.ClassPaths.Add(UlilToonUnityPackageImportReport::StaticClass()->GetClassPathName());
	Filter.PackagePaths.Add(FName(*Root));
	Filter.bRecursivePaths = true;
	TArray<FAssetData> Assets;
	Registry.Get().GetAssets(Filter, Assets);
	for (const FAssetData& Asset : Assets)
		if (auto* Report = Cast<UlilToonUnityPackageImportReport>(Asset.GetAsset())) Reports.Add(Report);
	// Include imports made in this editor session that have not been saved yet.
	for (TObjectIterator<UlilToonUnityPackageImportReport> It; It; ++It)
		if (!It->HasAnyFlags(RF_ClassDefaultObject)) Reports.Add(*It);
	for (const auto* Report : Reports)
	{
		if (Report == Context.Report) continue;
		const FString PriorRoot = Report->RequestedDestinationRoot.IsEmpty() ? Report->DestinationRoot : Report->RequestedDestinationRoot;
		if (!PriorRoot.Equals(Root, ESearchCase::IgnoreCase)) continue;
		FDateTime ImportedAt = Report->ImportedAtUtc;
		if (ImportedAt.GetTicks() == 0 && FPackageName::IsValidLongPackageName(Report->GetOutermost()->GetName()))
		{
			const FString Filename = FPackageName::LongPackageNameToFilename(Report->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
			ImportedAt = IFileManager::Get().GetTimeStamp(*Filename);
		}
		for (const auto& Mapping : Report->GeneratedAssets)
		{
			if (Mapping.Role != TEXT("lilToonMaterialInstance") || Mapping.UEAssetPath.IsNull()) continue;
			// Do not follow a stale/edited report into an unrelated destination.
			if (!Mapping.UEAssetPath.GetLongPackageName().StartsWith(Report->DestinationRoot + TEXT("/"), ESearchCase::IgnoreCase)) continue;
			FPriorUnityMaterialCandidate Candidate{Mapping.UnityGuid, Mapping.UnityPath, Mapping.UEAssetPath, Report->GetPathName(), ImportedAt, {}};
			for (const auto& StandardMapping : Report->GeneratedAssets)
			{
				const bool bSameSource = !Mapping.UnityGuid.IsEmpty() && !StandardMapping.UnityGuid.IsEmpty()
					? Mapping.UnityGuid.Equals(StandardMapping.UnityGuid, ESearchCase::IgnoreCase)
					: Mapping.UnityPath == StandardMapping.UnityPath;
				if (StandardMapping.Role == TEXT("UEStandardMaterialInstance") && bSameSource &&
					StandardMapping.UEAssetPath.GetLongPackageName().StartsWith(Report->DestinationRoot + TEXT("/"), ESearchCase::IgnoreCase))
				{
					Candidate.UEStandardMaterialPath = StandardMapping.UEAssetPath;
					break;
				}
			}
			Result.Add(MoveTemp(Candidate));
		}
	}
	Result.Sort([](const FPriorUnityMaterialCandidate& A, const FPriorUnityMaterialCandidate& B)
	{
		if (A.ImportedAtUtc != B.ImportedAtUtc) return A.ImportedAtUtc > B.ImportedAtUtc;
		// Existing reports lack an import timestamp. Numeric suffix length keeps
		// unsaved *_10 later than *_9 when these otherwise have the same date.
		if (A.ReportPath.Len() != B.ReportPath.Len()) return A.ReportPath.Len() > B.ReportPath.Len();
		return A.ReportPath > B.ReportPath;
	});
	return Result;
}

FPriorUnityMaterialSettings FindPriorMaterialSettings(
	FlilToonUnityPackageImportContext& Context, const FString& UnityGuid, const FString& UnityPath,
	const TArray<FPriorUnityMaterialCandidate>& Candidates)
{
	FPriorUnityMaterialSettings Result;
	for (const auto& Candidate : Candidates)
	{
		const bool bSameSource = !UnityGuid.IsEmpty() && !Candidate.UnityGuid.IsEmpty()
			? UnityGuid.Equals(Candidate.UnityGuid, ESearchCase::IgnoreCase)
			: !UnityPath.IsEmpty() && UnityPath.Equals(Candidate.UnityPath, ESearchCase::CaseSensitive);
		if (!bSameSource) continue;
		const auto* Material = Cast<UlilToonMaterialInstance>(Candidate.MaterialPath.TryLoad());
		if (!Material) continue;
		Result.bFoundSource = true;
		Result.Parent.Reset(Material->Parent.Get());
		Result.RenderPipeline = Material->GetMaterialDefinitionRef().Import.RenderPipeline;
		if (const auto* Standard = Cast<UMaterialInstanceConstant>(Candidate.UEStandardMaterialPath.TryLoad()))
		{
			Result.bFoundUEStandard = true;
			Result.UEStandardParent.Reset(Standard->Parent.Get());
		}
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("MaterialParentsPreserved"),
			FString::Printf(TEXT("Preserved the independently selected parents from prior material '%s' and its UE Standard copy."), *Candidate.MaterialPath.ToString()),
			UnityGuid, UnityPath);
		// Only the latest matching source is authoritative, including an explicitly
		// cleared Parent or a RenderPipeline reset to ProjectDefault.
		return Result;
	}
	return Result;
}

namespace
{

template <typename MaterialType>
void AddMaterialNameLookup(TMap<FString, MaterialType*>& MaterialsByName, const FString& Name, MaterialType* Material)
{
	if (!Material)
	{
		return;
	}

	const FString Key = NormalizeMaterialLookupKey(Name);
	if (Key.IsEmpty())
	{
		return;
	}

	MaterialsByName.Add(Key, Material);
	if (Key.StartsWith(TEXT("mat_")))
	{
		MaterialsByName.Add(Key.RightChop(4), Material);
	}
}

FLinearColor ConvertUnitySerializedMaterialColor(
	const FlilToonUnityPackageImportContext& Context,
	const FLinearColor& Color)
{
	if (Context.SourceUnityColorSpace != ElilToonSourceUnityColorSpace::Linear)
	{
		return Color;
	}

	return ::lilToon::Color::UnitySerializedToLinear(Color);
}

} // namespace

FLinearColor ConvertUnitySerializedColorToLinear(
	const FlilToonUnityPackageImportContext& Context,
	const FLinearColor& Color)
{
	return ConvertUnitySerializedMaterialColor(Context, Color);
}

FLinearColor FindUnitySerializedColor(
	const FUnityMaterialData& Material,
	std::initializer_list<const TCHAR*> Keys,
	const FLinearColor& DefaultValue)
{
	for (const TCHAR* Key : Keys)
	{
		if (const FLinearColor* Value = Material.Colors.Find(FString(Key)))
		{
			return *Value;
		}
	}
	return DefaultValue;
}

namespace
{
FString DescribeUnityPackageColorImportPolicy(const FlilToonUnityPackageImportContext& Context)
{
	const FString SourceSpace = Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma
		? TEXT("Gamma")
		: TEXT("Linear");
	const FString Detection = Context.bSourceUnityColorSpaceDetectedFromProjectSettings
		? TEXT("detected from Unity ProjectSettings")
		: (Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma
			? TEXT("ProjectSettings missing; using configured Gamma fallback")
			: TEXT("ProjectSettings missing; using configured Linear fallback"));
	const FString SerializedColorPolicy = Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear
		? TEXT("Color properties reach the shader as the linear values Unity uploads ([HDR] emission unchanged)")
		: TEXT("Color properties reach the shader unchanged, as in a Gamma Unity project");
	return FString::Printf(TEXT("SourceUnityColorSpace=%s; %s; %s."), *SourceSpace, *Detection, *SerializedColorPolicy);
}

bool HasUnityTextureRefNoMark(const FUnityMaterialData& Material, const FString& Key)
{
	if (const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key))
	{
		return TexEnv->Texture.IsValid();
	}
	return false;
}

bool HasUnityTextureRefNoMarkAny(const FUnityMaterialData& Material, std::initializer_list<const TCHAR*> Keys)
{
	for (const TCHAR* Key : Keys)
	{
		if (HasUnityTextureRefNoMark(Material, FString(Key)))
		{
			return true;
		}
	}
	return false;
}

void AddUnityFeatureFlagSummary(
	FlilToonUnityPackageMaterialSummary& Summary,
	const FUnityMaterialData& Material,
	const TCHAR* FeatureName,
	const TCHAR* UseKey,
	bool bResolvedValue,
	bool bDefaultValue,
	std::initializer_list<const TCHAR*> TextureKeys)
{
	const FString UseKeyString(UseKey);
	const float* SerializedValue = Material.Floats.Find(UseKeyString);
	const bool bHasSerializedUseFlag = SerializedValue != nullptr;
	const bool bTextureRefPresent = HasUnityTextureRefNoMarkAny(Material, TextureKeys);
	const FString Source = bHasSerializedUseFlag ? TEXT("serialized") : TEXT("default");
	Summary.FeatureFlags.Add(FString::Printf(
		TEXT("%s=%s (%s %s%s)"),
		FeatureName,
		bResolvedValue ? TEXT("true") : TEXT("false"),
		*Source,
		bHasSerializedUseFlag ? *FString::SanitizeFloat(*SerializedValue) : (bDefaultValue ? TEXT("true") : TEXT("false")),
		bTextureRefPresent ? TEXT(", texture ref present") : TEXT("")));

	if (!bResolvedValue && bTextureRefPresent)
	{
		Summary.DisabledTextureBackedFeatures.Add(FString::Printf(TEXT("%s disabled by %s=0 while texture ref remains"), FeatureName, UseKey));
	}
}

void AddMaterialSummary(
	FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial,
	const FlilToonMaterialDefinition& Params,
	const UlilToonMaterialInstance* MaterialInstance)
{
	if (!Context.Report || !MaterialInstance)
	{
		return;
	}

	FlilToonUnityPackageMaterialSummary& Summary = Context.Report->MaterialSummaries.AddDefaulted_GetRef();
	const bool External = UnityMaterial.ConversionPlan && UnityMaterial.ConversionPlan->Identity.Family != EUnityToonShader::LilToon;
	if (External)
	{
		Summary.FeatureFlags.Add(TEXT("ConversionProfile=") + UnityMaterial.ConversionPlan->Identity.Profile);
		Summary.FeatureFlags.Add(TEXT("Identity=") + UnityMaterial.ConversionPlan->Identity.Evidence);
		for (const auto& Warning : UnityMaterial.ConversionPlan->Warnings) { Summary.FeatureFlags.Add(TEXT("Approximation=") + Warning); }
	}
	Summary.UnityMaterialName = UnityMaterial.Name;
	Summary.UnityShaderPath = UnityMaterial.ShaderPath;
	Summary.UnityGuid = UnityMaterial.Source ? UnityMaterial.Source->UnityGuid : FString();
	Summary.UEAssetPath = FSoftObjectPath(MaterialInstance);
	Summary.BlendMode = GetEnumValueName(StaticEnum<ElilToonBlendMode>(), static_cast<int64>(Params.RenderState.BlendMode));
	Summary.SourceRenderPipeline = GetEnumValueName(StaticEnum<ElilToonMaterialRenderPipeline>(), static_cast<int64>(Context.SourceRenderPipeline));
	Summary.EffectiveRenderPipeline = Params.Import.RenderPipeline == ElilToonMaterialRenderPipeline::ProjectDefault
		? GetEnumValueName(StaticEnum<ElilToonRenderPipeline>(), static_cast<int64>(Context.ProjectRenderPipeline))
		: GetEnumValueName(StaticEnum<ElilToonMaterialRenderPipeline>(), static_cast<int64>(Params.Import.RenderPipeline));
	Summary.SourceRenderPipelineAssetGuid = Context.SourceRenderPipelineAssetGuid;
	Summary.SourceRenderPipelineDetection = Context.SourceRenderPipelineDetection;
	Summary.bSourceLightsUseLinearIntensity = Context.bSourceLightsUseLinearIntensity;
	Summary.bSourceLightsUseLinearIntensityDetected = Context.bSourceLightsUseLinearIntensityDetected;
	Summary.SourceUnityColorSpace = GetEnumValueName(StaticEnum<ElilToonSourceUnityColorSpace>(), static_cast<int64>(Params.Import.SourceUnityColorSpace));
	Summary.bSourceUnityColorSpaceDetectedFromProjectSettings = Context.bSourceUnityColorSpaceDetectedFromProjectSettings;
	Summary.bProjectSettingsMissingGammaFallback =
		!Context.bSourceUnityColorSpaceDetectedFromProjectSettings &&
		Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma;
	Summary.ColorImportPolicy = DescribeUnityPackageColorImportPolicy(Context);
	Summary.UnityCustomRenderQueue = UnityMaterial.CustomRenderQueue;
	Summary.MainTex = Params.Main.MainTex ? FSoftObjectPath(Params.Main.MainTex) : FSoftObjectPath();
	Summary.NormalMap = Params.Normal.NormalMap ? FSoftObjectPath(Params.Normal.NormalMap) : FSoftObjectPath();
	Summary.MatCapTex = Params.MatCap.MatCapTex ? FSoftObjectPath(Params.MatCap.MatCapTex) : FSoftObjectPath();
	Summary.AlphaMask = Params.Main.AlphaMask ? FSoftObjectPath(Params.Main.AlphaMask) : FSoftObjectPath();
	Summary.AlphaMaskMode = GetEnumValueName(StaticEnum<ElilToonLayerAlphaMode>(), static_cast<int64>(Params.Main.AlphaMaskMode));
	Summary.AlphaMaskScale = Params.Main.AlphaMaskScale;
	Summary.AlphaMaskValue = Params.Main.AlphaMaskValue;
	Summary.bAlphaMaskMissing =
		Params.Main.AlphaMaskMode != ElilToonLayerAlphaMode::None &&
		HasUnityTextureRefNoMark(UnityMaterial, TEXT("_AlphaMask")) &&
		!Params.Main.AlphaMask;
	const float SerializedAlphaMaskMode = UnityMaterial.Floats.FindRef(TEXT("_AlphaMaskMode"));
	if (!External)
	{
	Summary.FeatureFlags.Add(FString::Printf(
		TEXT("AlphaMask=%s (serialized mode %.0f%s)"),
		Params.Main.AlphaMaskMode != ElilToonLayerAlphaMode::None ? TEXT("true") : TEXT("false"),
		SerializedAlphaMaskMode,
		HasUnityTextureRefNoMark(UnityMaterial, TEXT("_AlphaMask")) ? TEXT(", texture ref present") : TEXT("")));
	}
	Summary.bUseMain2ndTex = Params.Main.bUseMain2ndTex;
	Summary.bUseMain3rdTex = Params.Main.bUseMain3rdTex;
	Summary.bUseMatCap = Params.MatCap.bUseMatCap;
	Summary.bUseMatCap2nd = Params.MatCap.bUseMatCap2nd;
	Summary.bUseRim = Params.Rim.bUseRim;
	Summary.bUseEmission = Params.Emission.bUseEmission;
	Summary.bUseOutline = Params.Outline.bUseOutline;
	if (!External)
	{
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("Main2ndTex"), TEXT("_UseMain2ndTex"), Params.Main.bUseMain2ndTex, false, { TEXT("_Main2ndTex") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("Main3rdTex"), TEXT("_UseMain3rdTex"), Params.Main.bUseMain3rdTex, false, { TEXT("_Main3rdTex") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("MatCap"), TEXT("_UseMatCap"), Params.MatCap.bUseMatCap, false, { TEXT("_MatCapTex") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("MatCap2nd"), TEXT("_UseMatCap2nd"), Params.MatCap.bUseMatCap2nd, false, { TEXT("_MatCap2ndTex") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("Emission"), TEXT("_UseEmission"), Params.Emission.bUseEmission, false, { TEXT("_EmissionMap") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("Emission2nd"), TEXT("_UseEmission2nd"), Params.Emission.bUseEmission2nd, false, { TEXT("_Emission2ndMap") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("Rim"), TEXT("_UseRim"), Params.Rim.bUseRim, false, { TEXT("_RimColorTex") });
	AddUnityFeatureFlagSummary(Summary, UnityMaterial, TEXT("Backlight"), TEXT("_UseBacklight"), Params.Lighting.bUseBacklight, false, { TEXT("_BacklightColorTex") });
	}
	Summary.BaseColor = FindUnitySerializedColor(UnityMaterial, { TEXT("_Color"), TEXT("_BaseColor") }, Params.Main.BaseColor);
	Summary.ShaderBaseColor = ConvertUnitySerializedMaterialColor(Context, Params.Main.BaseColor);
	Summary.ShadowColor1 = FindUnitySerializedColor(UnityMaterial, { TEXT("_ShadowColor") }, Params.Lighting.ShadowColor1);
	Summary.ShaderShadowColor1 = ConvertUnitySerializedMaterialColor(Context, Params.Lighting.ShadowColor1);
	Summary.ShadowColor2 = FindUnitySerializedColor(UnityMaterial, { TEXT("_Shadow2ndColor") }, Params.Lighting.ShadowColor2);
	Summary.ShaderShadowColor2 = ConvertUnitySerializedMaterialColor(Context, Params.Lighting.ShadowColor2);
	Summary.ShadowColor3 = FindUnitySerializedColor(UnityMaterial, { TEXT("_Shadow3rdColor") }, Params.Lighting.ShadowColor3);
	Summary.ShaderShadowColor3 = ConvertUnitySerializedMaterialColor(Context, Params.Lighting.ShadowColor3);
	Summary.bUseShadow = Params.Lighting.bUseShadow;
	Summary.ShadowStrength = Params.Lighting.ShadowStrength;
	Summary.ShadowEnvStrength = Params.Lighting.ShadowEnvStrength;
	Summary.ShadowBorder = Params.Lighting.ShadowBorder;
	Summary.ShadowBlur = Params.Lighting.ShadowBlur;
	Summary.bUseBacklight = Params.Lighting.bUseBacklight;
	Summary.bUseReflection = Params.Reflection.bUseReflection;
	Summary.bUseSpecular = Params.Reflection.bApplySpecular;
	Summary.bUseAnisotropy = Params.Reflection.bUseAnisotropy;
	Summary.bUseGlitter = Params.Glitter.bUseGlitter;
	Summary.bUseRefraction = Params.RenderState.BlendMode == ElilToonBlendMode::Refraction || Params.RenderState.BlendMode == ElilToonBlendMode::RefractionBlur;
	Summary.bUseFur =
		(Params.RenderState.MaterialRole == ElilToonMaterialRole::Surface ||
		 Params.RenderState.MaterialRole == ElilToonMaterialRole::FurOnly) &&
		(Params.RenderState.BlendMode == ElilToonBlendMode::Fur ||
		 Params.RenderState.BlendMode == ElilToonBlendMode::FurCutout);
	Summary.bUseGem = Params.RenderState.BlendMode == ElilToonBlendMode::Gem;
	if (Params.RenderState.BlendMode == ElilToonBlendMode::Gem)
	{
		Summary.FeatureFlags.Add(FString::Printf(
			TEXT("GemInputs BaseColor=%s MainTex=%s ReflectionCubeTex=%s ReflectionCubeOverride=%s ReflectionCubeColor=%s GemEnvColor=%s RefractionStrength=%s"),
			*Params.Main.BaseColor.ToString(),
			Params.Main.MainTex ? *FSoftObjectPath(Params.Main.MainTex).ToString() : TEXT("<none>"),
			Params.Reflection.ReflectionCubeTex ? *FSoftObjectPath(Params.Reflection.ReflectionCubeTex).ToString() : TEXT("<none>"),
			Params.Reflection.bReflectionCubeOverride ? TEXT("true") : TEXT("false"),
			*Params.Reflection.ReflectionCubeColor.ToString(),
			*Params.Reflection.GemEnvColor.ToString(),
			*FString::SanitizeFloat(Params.Reflection.RefractionStrength)));
		if (Params.Main.BaseColor.R >= 0.9f && Params.Main.BaseColor.G >= 0.9f && Params.Main.BaseColor.B >= 0.9f &&
			!Params.Main.MainTex && !Params.Reflection.ReflectionCubeTex)
		{
			Summary.FeatureFlags.Add(TEXT("GemVisualParityWarning=near-white BaseColor with no MainTex or ReflectionCubeTex can appear white/gray until scene background and environment inputs are matched"));
		}
	}
	Summary.bUseFakeShadow = Params.Lighting.bUseFakeShadow;
	Summary.LightMinLimit = Params.Lighting.LightMinLimit;
	Summary.LightMaxLimit = Params.Lighting.LightMaxLimit;
	Summary.AsUnlit = Params.Lighting.AsUnlit;
	Summary.MonochromeLighting = Params.Lighting.MonochromeLighting;
}

struct FUnityGradientColorKey
{
	float Time = 0.0f;
	FLinearColor Color = FLinearColor::White;
};

struct FUnityGradientAlphaKey
{
	float Time = 0.0f;
	float Alpha = 1.0f;
};

FLinearColor EvaluatelilToonUnityGradientColor(const TArray<FUnityGradientColorKey>& Keys, float Time)
{
	if (Keys.Num() == 0)
	{
		return FLinearColor::White;
	}
	if (Time <= Keys[0].Time)
	{
		return Keys[0].Color;
	}
	for (int32 Index = 1; Index < Keys.Num(); ++Index)
	{
		if (Time <= Keys[Index].Time)
		{
			const FUnityGradientColorKey& A = Keys[Index - 1];
			const FUnityGradientColorKey& B = Keys[Index];
			const float Denom = FMath::Max(B.Time - A.Time, UE_SMALL_NUMBER);
			return FMath::Lerp(A.Color, B.Color, FMath::Clamp((Time - A.Time) / Denom, 0.0f, 1.0f));
		}
	}
	return Keys.Last().Color;
}

float EvaluatelilToonUnityGradientAlpha(const TArray<FUnityGradientAlphaKey>& Keys, float Time)
{
	if (Keys.Num() == 0)
	{
		return 1.0f;
	}
	if (Time <= Keys[0].Time)
	{
		return Keys[0].Alpha;
	}
	for (int32 Index = 1; Index < Keys.Num(); ++Index)
	{
		if (Time <= Keys[Index].Time)
		{
			const FUnityGradientAlphaKey& A = Keys[Index - 1];
			const FUnityGradientAlphaKey& B = Keys[Index];
			const float Denom = FMath::Max(B.Time - A.Time, UE_SMALL_NUMBER);
			return FMath::Lerp(A.Alpha, B.Alpha, FMath::Clamp((Time - A.Time) / Denom, 0.0f, 1.0f));
		}
	}
	return Keys.Last().Alpha;
}

float ResolveGradientFloat(FUnityMaterialData& Material, const FString& Key, float DefaultValue)
{
	if (const float* Value = Material.Floats.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		return *Value;
	}
	return DefaultValue;
}

FLinearColor ResolveGradientColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue)
{
	if (const FLinearColor* Value = Material.Colors.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		return *Value;
	}
	return DefaultValue;
}

uint8 EncodeUnitySerializedColorChannel(float Value)
{
	return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(FMath::Clamp(Value, 0.0f, 1.0f) * 255.0f), 0, 255));
}

UTexture2D* CreateUnityGradientTexture(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	const FString& AssetSuffix,
	const TCHAR* ColorPrefix,
	const TCHAR* AlphaPrefix,
	const TCHAR* ColorCountKey,
	const TCHAR* AlphaCountKey)
{
	const bool bHasGradientData =
		Material.Colors.Contains(FString::Printf(TEXT("%s0"), ColorPrefix)) ||
		Material.Colors.Contains(FString::Printf(TEXT("%s0"), AlphaPrefix));
	if (!bHasGradientData)
	{
		return nullptr;
	}

	const int32 ColorKeyCount = FMath::Clamp(FMath::RoundToInt(ResolveGradientFloat(Material, ColorCountKey, 2.0f)), 1, 8);
	const int32 AlphaKeyCount = FMath::Clamp(FMath::RoundToInt(ResolveGradientFloat(Material, AlphaCountKey, 2.0f)), 1, 8);
	TArray<FUnityGradientColorKey> ColorKeys;
	TArray<FUnityGradientAlphaKey> AlphaKeys;
	ColorKeys.Reserve(ColorKeyCount);
	AlphaKeys.Reserve(AlphaKeyCount);

	for (int32 Index = 0; Index < ColorKeyCount; ++Index)
	{
		const FString Key = FString::Printf(TEXT("%s%d"), ColorPrefix, Index);
		const FLinearColor Packed = ResolveGradientColor(Material, Key, Index == 0 ? FLinearColor(1, 1, 1, 0) : FLinearColor(1, 1, 1, 1));
		FUnityGradientColorKey& ColorKey = ColorKeys.AddDefaulted_GetRef();
		ColorKey.Time = FMath::Clamp(Packed.A, 0.0f, 1.0f);
		ColorKey.Color = FLinearColor(Packed.R, Packed.G, Packed.B, 1.0f);
	}
	for (int32 Index = 0; Index < AlphaKeyCount; ++Index)
	{
		const FString Key = FString::Printf(TEXT("%s%d"), AlphaPrefix, Index);
		const FLinearColor Packed = ResolveGradientColor(Material, Key, Index == 0 ? FLinearColor(1, 0, 0, 0) : FLinearColor(1, 0, 0, 1));
		FUnityGradientAlphaKey& AlphaKey = AlphaKeys.AddDefaulted_GetRef();
		AlphaKey.Time = FMath::Clamp(Packed.A, 0.0f, 1.0f);
		AlphaKey.Alpha = FMath::Clamp(Packed.R, 0.0f, 1.0f);
	}

	ColorKeys.Sort([](const FUnityGradientColorKey& A, const FUnityGradientColorKey& B) { return A.Time < B.Time; });
	AlphaKeys.Sort([](const FUnityGradientAlphaKey& A, const FUnityGradientAlphaKey& B) { return A.Time < B.Time; });

	constexpr int32 Width = 256;
	TArray<uint8> SourceData;
	SourceData.SetNumZeroed(Width * 4);
	for (int32 X = 0; X < Width; ++X)
	{
		const float Time = static_cast<float>(X) / static_cast<float>(Width - 1);
		FLinearColor Color = EvaluatelilToonUnityGradientColor(ColorKeys, Time);
		Color.A = EvaluatelilToonUnityGradientAlpha(AlphaKeys, Time);
		const int32 Offset = X * 4;
		SourceData[Offset + 0] = EncodeUnitySerializedColorChannel(Color.B);
		SourceData[Offset + 1] = EncodeUnitySerializedColorChannel(Color.G);
		SourceData[Offset + 2] = EncodeUnitySerializedColorChannel(Color.R);
		SourceData[Offset + 3] = EncodeUnitySerializedColorChannel(Color.A);
	}

	const FString PackageName = MakeLongPackagePath(
		Context.DestinationRoot,
		TEXT("Textures/Generated"),
		TEXT("T_"),
		Material.Name + TEXT("_") + AssetSuffix);
	UPackage* Package = CreatePackage(*PackageName);
	UTexture2D* Texture = NewObject<UTexture2D>(
		Package,
		*GetPackageObjectName(PackageName),
		RF_Public | RF_Standalone | RF_Transactional);
	if (!Texture)
	{
		return nullptr;
	}

	Texture->Source.Init(Width, 1, 1, 1, TSF_BGRA8, SourceData.GetData());
	Texture->SRGB = true;
	Texture->CompressionSettings = TC_Default;
	Texture->MipGenSettings = TMGS_NoMipmaps;
	Texture->AddressX = TA_Wrap;
	Texture->AddressY = TA_Clamp;
	Texture->Filter = TF_Bilinear;
	Texture->PostEditChange();
	Package->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(Texture);

	const FString GeneratedGuid = (Material.Source ? Material.Source->UnityGuid : Material.Name) + TEXT(":") + AssetSuffix;
	const FString GeneratedPath = (Material.Source ? Material.Source->UnityPath : Material.Name) + TEXT("#") + AssetSuffix;
	AddGeneratedAsset(Context, TEXT("GeneratedTexture"), GeneratedGuid, GeneratedPath, Texture);
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("GeneratedEmissionGradient"),
		FString::Printf(TEXT("Generated lilToon emission gradient texture for %s (%s)."), *Material.Name, *AssetSuffix),
		GeneratedGuid,
		GeneratedPath,
		Texture);
	return Texture;
}

} // namespace

bool CreateMaterialAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	if (!Context.Options.bTranslateMaterials)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportSkipMaterials", "Skipping lilToon material conversion"));
	}

	TArray<FUnityMaterialData*> SourceMaterials;
	for (FUnityMaterialData& UnityMaterial : Context.UnityMaterials)
	{
		if (UnityMaterial.Source)
		{
			SourceMaterials.Add(&UnityMaterial);
		}
	}

	if (SourceMaterials.Num() == 0)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoMaterials", "No Unity materials to convert"));
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnityMaterialColorPolicy"),
		DescribeUnityPackageColorImportPolicy(Context) +
			TEXT(" Material summaries include raw serialized colors, shader-facing colors, major texture paths, render queue, and shadow controls for visual parity checks."));

	FString ParentError;
	UMaterial* UEStandardParent = ::lilToon::Editor::LoadUEStandardParentMaterial(ParentError);
	if (!UEStandardParent)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("MissingUEStandardParent"), ParentError);
		return false;
	}

	UMaterial* DefaultLitParent = ::lilToon::Editor::LoadDefaultLitParentMaterial(ParentError);
	if (!DefaultLitParent)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("MissingDefaultLitParent"), ParentError);
		return false;
	}

	const float WorkPerMaterial = WorkBudget / static_cast<float>(SourceMaterials.Num());
	const TArray<FPriorUnityMaterialCandidate> PriorMaterials = FindPriorMaterialSettingsCandidates(Context);
	FUnityImportStepTotal ApplyTotal(TEXT("Materials.Apply"));
	FUnityImportStepTotal FinalizeTotal(TEXT("Materials.Finalize"));
	for (int32 MaterialIndex = 0; MaterialIndex < SourceMaterials.Num(); ++MaterialIndex)
	{
		FUnityMaterialData& UnityMaterial = *SourceMaterials[MaterialIndex];
		if (!EnterProgress(
			WorkPerMaterial,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportMaterialItem", "Creating lilToon material {0}/{1}: {2}"),
				FText::AsNumber(MaterialIndex + 1),
				FText::AsNumber(SourceMaterials.Num()),
				FText::FromString(UnityMaterial.Name))))
		{
			return false;
		}

		const FString MaterialSubPath = MakeUnitySourceSubPath(Context, *UnityMaterial.Source, TEXT("Materials"));
		const FPriorUnityMaterialSettings Prior = FindPriorMaterialSettings(Context, UnityMaterial.Source->UnityGuid, UnityMaterial.Source->UnityPath, PriorMaterials);
		const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, MaterialSubPath, TEXT("MI_"), UnityMaterial.Name);
		UPackage* Package = CreatePackage(*PackageName);
		const FString AssetName = GetPackageObjectName(PackageName);
		UlilToonMaterialInstance* MaterialInstance = NewObject<UlilToonMaterialInstance>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);

		MaterialInstance->SetParentEditorOnly(Prior.bFoundSource ? Prior.Parent.Get() : DefaultLitParent);

		FlilToonMaterialDefinition Params =
			ExecuteUnityShaderConversion(Context, UnityMaterial);
		if (Prior.bFoundSource)
		{
			Params.Import.RenderPipeline = Prior.RenderPipeline;
		}
		if (!Params.Emission.EmissionGradTex && Params.Emission.bEmissionUseGrad)
		{
			Params.Emission.EmissionGradTex = CreateUnityGradientTexture(
				Context,
				UnityMaterial,
				TEXT("EmissionGrad"),
				TEXT("_egc"),
				TEXT("_ega"),
				TEXT("_egci"),
				TEXT("_egai"));
		}
		if (!Params.Emission.Emission2ndGradTex && Params.Emission.bEmission2ndUseGrad)
		{
			Params.Emission.Emission2ndGradTex = CreateUnityGradientTexture(
				Context,
				UnityMaterial,
				TEXT("Emission2ndGrad"),
				TEXT("_e2gc"),
				TEXT("_e2ga"),
				TEXT("_e2gci"),
				TEXT("_e2gai"));
		}
		{
			// Also applies the UE Standard parameter overrides to the new instance.
			FUnityImportStepTotal::FScope Scope(ApplyTotal);
			MaterialInstance->SetMaterialDefinition(Params);
		}
		{
			FUnityImportStepTotal::FScope Scope(FinalizeTotal);
			::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(MaterialInstance);
			Context.FinalizedRenderMaterials.Add(MaterialInstance);
		}

		FAssetRegistryModule::AssetCreated(MaterialInstance);
		Package->MarkPackageDirty();

		const FString UEStandardPackageName = MakeLongPackagePath(
			Context.DestinationRoot,
			MaterialSubPath,
			TEXT("MI_"),
			UnityMaterial.Name + TEXT("_UEStandard"));
		UPackage* UEStandardPackage = CreatePackage(*UEStandardPackageName);
		const FString UEStandardAssetName = GetPackageObjectName(UEStandardPackageName);
		UMaterialInstanceConstant* UEStandardMaterialInstance = NewObject<UMaterialInstanceConstant>(
			UEStandardPackage,
			*UEStandardAssetName,
			RF_Public | RF_Standalone | RF_Transactional);
		if (UEStandardMaterialInstance)
		{
			UEStandardMaterialInstance->SetParentEditorOnly(Prior.bFoundUEStandard ? Prior.UEStandardParent.Get() : UEStandardParent);
			{
				FUnityImportStepTotal::FScope Scope(ApplyTotal);
				UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(UEStandardMaterialInstance, Params);
			}
			{
				FUnityImportStepTotal::FScope Scope(FinalizeTotal);
				::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(UEStandardMaterialInstance);
				Context.FinalizedRenderMaterials.Add(UEStandardMaterialInstance);
			}
			FAssetRegistryModule::AssetCreated(UEStandardMaterialInstance);
			UEStandardPackage->MarkPackageDirty();

			Context.UEStandardMaterialsByGuid.Add(UnityMaterial.Source->UnityGuid, UEStandardMaterialInstance);
			Context.UEStandardMaterialsBylilToonMaterial.Add(MaterialInstance, UEStandardMaterialInstance);
			AddGeneratedAsset(
				Context,
				TEXT("UEStandardMaterialInstance"),
				UnityMaterial.Source->UnityGuid,
				UnityMaterial.Source->UnityPath,
				UEStandardMaterialInstance);
			AddGuidMapping(
				Context, UnityMaterial.Source->UnityGuid, UnityMaterial.Source->UnityPath, UnityMaterial.Source->AssetHash,
				UEStandardMaterialInstance, UnityMaterial.UnityFileId, TEXT("UEStandardMaterialInstance"));
		}

		Context.MaterialsByObjectKey.Add(
			MakeUnityObjectKey(UnityMaterial.Source->UnityGuid, UnityMaterial.UnityFileId),
			MaterialInstance);
		if (UnityMaterial.bGeneratedByModelImporter)
		{
			Context.ModelGeneratedMaterialsByGuid
				.FindOrAdd(UnityMaterial.Source->UnityGuid.ToLower())
				.Emplace(UnityMaterial.Name, MaterialInstance);
		}
		// 2100000 (Material class 21 x 100000) is a .mat file's main object
		// (measured on files Unity 2022.3 writes).
		else if (UnityMaterial.UnityFileId == 2100000 ||
			!Context.MaterialsByGuid.Contains(UnityMaterial.Source->UnityGuid))
		{
			Context.MaterialsByGuid.Add(UnityMaterial.Source->UnityGuid, MaterialInstance);
		}
		if (!UnityMaterial.bGeneratedByModelImporter)
		{
			AddMaterialNameLookup(Context.MaterialsByName, UnityMaterial.Name, MaterialInstance);
			AddMaterialNameLookup(Context.MaterialsByName, FPaths::GetBaseFilename(UnityMaterial.Source->UnityPath), MaterialInstance);
		}
		AddGeneratedAsset(Context, TEXT("lilToonMaterialInstance"), UnityMaterial.Source->UnityGuid, UnityMaterial.Source->UnityPath, MaterialInstance);
		AddGuidMapping(
			Context, UnityMaterial.Source->UnityGuid, UnityMaterial.Source->UnityPath, UnityMaterial.Source->AssetHash,
			MaterialInstance, UnityMaterial.UnityFileId, TEXT("lilToonMaterialInstance"));
		AddMaterialSummary(Context, UnityMaterial, Params, MaterialInstance);
		RecordUnsupportedMaterialProperties(Context, UnityMaterial);
	}

	return true;
}

}
