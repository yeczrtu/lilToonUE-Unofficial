#include "UnitySceneLights.h"
#include "lilToonLightShadowSettingsComponent.h"

#include "UnityHierarchyState.h"
#include "UnityPackageDiagnostics.h"
#include "UnitySceneImport.h"
#include "UnityYamlRecord.h"
#include "Components/DirectionalLightComponent.h"
#include "GameFramework/Actor.h"

namespace
{
const TArray<FString>& LightProperties()
{
	static const TArray<FString> Fields = {
		TEXT("m_Type"), TEXT("m_Enabled"), TEXT("m_Intensity"),
		TEXT("m_Color.r"), TEXT("m_Color.g"), TEXT("m_Color.b"), TEXT("m_Color.a"),
		TEXT("m_ColorTemperature"), TEXT("m_UseColorTemperature"),
		TEXT("m_Shadows.m_Type"), TEXT("m_Shadows.m_Strength"),
		TEXT("m_Shadows.m_Resolution"), TEXT("m_Shadows.m_CustomResolution"),
		TEXT("m_Shadows.m_Bias"), TEXT("m_Shadows.m_NormalBias"), TEXT("m_Shadows.m_NearPlane"),
		TEXT("m_Shadows.m_UseCullingMatrixOverride"), TEXT("m_Cookie"), TEXT("m_CullingMask.m_Bits"),
		TEXT("m_RenderingLayerMask"), TEXT("m_Lightmapping"), TEXT("m_BounceIntensity"),
		TEXT("m_ShadowRadius"), TEXT("m_ShadowAngle"), TEXT("m_DrawHalo"), TEXT("m_Flare"), TEXT("m_RenderMode")};
	return Fields;
}
}

bool IsUnityLightProperty(const FString& Property)
{
	return LightProperties().Contains(Property);
}

void CaptureUnityLightProperties(FUnityPrefabObjectAliasData& Object, const FString& Block)
{
	auto Lines = MakeShared<TArray<FString>>();
	Block.ParseIntoArrayLines(*Lines, false);
	const FUnityYamlRecord Record{Lines, 0, Lines->Num(), 2, false};
	for (const auto& Property : LightProperties())
	{
		FString Parent, Leaf;
		if (Property.Split(TEXT("."), &Parent, &Leaf))
		{
			const auto Child = Record.Child(*Parent);
			if (Child.Find(*Leaf) != INDEX_NONE) { Object.LightProperties.Add(Property, Child.Get(*Leaf)); }
			else if (Record.Find(*Parent) != INDEX_NONE && Parent == TEXT("m_Color"))
			{
				FString Value;
				// Preserve malformed values as present so validation cannot silently turn them white.
				ExtractInlineMapValue(Record.Get(*Parent), Leaf, Value);
				Object.LightProperties.Add(Property, Value);
			}
		}
		else if (Record.Find(*Property) != INDEX_NONE) { Object.LightProperties.Add(Property, Record.Get(*Property)); }
	}
}

namespace
{
float UnityLightGammaToLinear(float Value)
{
    // Unity GammaToLinearSpaceExact (extended sRGB), including HDR values above one.
    // From Unity's built-in shaders (UnityCG.cginc, MIT; ThirdParty/UnityBuiltinShaders/LICENSE).
    if (Value <= 0.04045f) return Value / 12.92f;
    if (Value < 1.0f) return FMath::Pow((Value + 0.055f) / 1.055f, 2.4f);
    return FMath::Pow(Value, 2.2f);
}
}

FLinearColor ConvertUnityDirectionalLightToIlluminance(const FlilToonUnityPackageImportContext& Context,
    const FLinearColor& SerializedColor, float AuthoredIntensity)
{
    const ElilToonRenderPipeline Pipeline = Context.SourceRenderPipeline == ElilToonMaterialRenderPipeline::ProjectDefault
        ? Context.ProjectRenderPipeline : static_cast<ElilToonRenderPipeline>(static_cast<uint8>(Context.SourceRenderPipeline) - 1u);
    const float Scale = Pipeline == ElilToonRenderPipeline::HDRP ? 1.0f : Context.ReferenceIlluminanceLux;
    // GraphicsSettings.lightsUseLinearIntensity once the pipeline runs: URP 14 sets true in Linear and false
    // in Gamma, HDRP 14 sets true (measured).
    const bool bLinearIntensity = Pipeline == ElilToonRenderPipeline::HDRP ||
        (Pipeline == ElilToonRenderPipeline::URP ? Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear : Context.bSourceLightsUseLinearIntensity);
    auto Convert = [&](float Channel)
    {
        // Gamma-source shader values are re-encoded by the receiver. Store their linear equivalent in the UE light.
        // Built-in legacy multiplies intensity before the color-space conversion; SRPs use linear intensity.
        return Scale * ((!bLinearIntensity)
            ? UnityLightGammaToLinear(Channel * AuthoredIntensity)
            : UnityLightGammaToLinear(Channel) * AuthoredIntensity);
    };
    return FLinearColor(Convert(SerializedColor.R), Convert(SerializedColor.G), Convert(SerializedColor.B), 1.0f);
}

int32 CreateUnitySceneLights(FlilToonUnityPackageImportContext& Context, const FUnitySceneData& Scene,
	TFunctionRef<AActor*(int64)> EnsureActor, FlilToonImportProgress Progress, bool& bCanceled)
{
	const auto& Entry = *Scene.Source;
	TMap<FString, int64> Transforms;
	TSet<FString> AmbiguousTransforms;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != Entry.UnityGuid || Alias.bRemoved || Alias.bAmbiguous || Alias.Kind != EUnityPrefabObjectKind::Transform) { continue; }
		const FString Key = UnityHierarchyObjectKey(Alias.AssetGuid, Alias.CanonicalGameObject, Alias.PrefabInstanceIdentity);
		if (Transforms.Contains(Key)) { AmbiguousTransforms.Add(Key); }
		else { Transforms.Add(Key, Alias.LocalFileId); }
	}
	int32 Count = 0;
	TMap<FString, int32> Omitted;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != Entry.UnityGuid || Alias.Kind != EUnityPrefabObjectKind::Light || Alias.bRemoved) { continue; }
		if (!Progress(0, FText::FromString(TEXT("Creating Scene light")))) { bCanceled = true; break; }
		auto Report = [&](const FString& Reason)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnitySceneLightSkipped"),
				FString::Printf(TEXT("Light %lld (%s) skipped: %s"), Alias.LocalFileId, *Alias.PrefabInstanceIdentity, *Reason), Entry.UnityGuid, Entry.UnityPath);
		};
		bool bValid = true;
		FString InvalidProperty;
		auto Number = [&](const TCHAR* Key, double Default, double Min, double Max, bool bInteger = false)
		{
			const FString* Text = Alias.LightProperties.Find(Key);
			if (!Text) { return Default; }
			const double Value = FCString::Atod(**Text);
			if (!IsUnityFloatLiteral(*Text) || !FMath::IsFinite(Value) || Value < Min || Value > Max || (bInteger && FMath::FloorToDouble(Value) != Value))
			{
				bValid = false; InvalidProperty = Key; return Default;
			}
			return Value;
		};
		const int32 Type = static_cast<int32>(Number(TEXT("m_Type"), -1, 0, 10, true));
		if (!bValid || Type < 0) { Report(TEXT("missing or invalid m_Type")); continue; }
		if (Type != 1) { ++Omitted.FindOrAdd(FString::Printf(TEXT("LightType%d"), Type)); continue; }
		const FString Key = UnityHierarchyObjectKey(Alias.AssetGuid, Alias.CanonicalGameObject, Alias.PrefabInstanceIdentity);
		const int64* TransformId = Transforms.Find(Key);
		const FUnitySceneNode* Node = TransformId ? Scene.Nodes.Find(*TransformId) : nullptr;
		if (Alias.bAmbiguous || !Node || !Node->bValid || AmbiguousTransforms.Contains(Key) || !Alias.bHasResolvedHierarchyActive)
		{
			Report(TEXT("owning GameObject, hierarchy, or active state could not be resolved uniquely")); continue;
		}
		const bool bEnabled = Number(TEXT("m_Enabled"), 1, 0, 1, true) != 0 && Alias.bHierarchyActive;
		const float Intensity = Number(TEXT("m_Intensity"), 1, 0, MAX_flt);
		FLinearColor Color;
		Color.R = Number(TEXT("m_Color.r"), 1, 0, 1);
		Color.G = Number(TEXT("m_Color.g"), 1, 0, 1);
		Color.B = Number(TEXT("m_Color.b"), 1, 0, 1);
		Color.A = Number(TEXT("m_Color.a"), 1, 0, 1);
		const bool bTemperature = Number(TEXT("m_UseColorTemperature"), 0, 0, 1, true) != 0;
		const float Temperature = Number(TEXT("m_ColorTemperature"), 6500, 1, MAX_flt);
		const int32 ShadowType = Number(TEXT("m_Shadows.m_Type"), 0, 0, 2, true);
		const float ShadowStrength = Number(TEXT("m_Shadows.m_Strength"), 1, 0, 1);
		const float ShadowBias = Number(TEXT("m_Shadows.m_Bias"), 0.05, 0, 2);
		const float NormalBias = Number(TEXT("m_Shadows.m_NormalBias"), 0.4, 0, 4);
		const float NearPlaneCm = 100 * Number(TEXT("m_Shadows.m_NearPlane"), 0.2, 0.001, 1000);
		const int32 Resolution = Number(TEXT("m_Shadows.m_Resolution"), -1, -1, 3, true);
		const int32 CustomResolution = Number(TEXT("m_Shadows.m_CustomResolution"), -1, -1, 16384, true);
		if (!bValid) { Report(TEXT("invalid value in ") + InvalidProperty); continue; }

		AActor* Actor = EnsureActor(*TransformId);
		if (!Actor) { Report(TEXT("could not create hierarchy Actor")); continue; }
		const FName Name = MakeUniqueObjectName(Actor, UDirectionalLightComponent::StaticClass(),
			FName(*FString::Printf(TEXT("Light_%lld"), Alias.LocalFileId)));
		auto* Light = NewObject<UDirectionalLightComponent>(Actor, Name, RF_Transactional);
		Actor->AddInstanceComponent(Light);
		Light->SetupAttachment(Actor->GetRootComponent());
		Light->SetRelativeTransform(FTransform::Identity);
		Light->SetMobility(EComponentMobility::Movable);
		// Unity's +Z light forward maps to Unreal's +X through the shared hierarchy conversion.
		const FLinearColor Illuminance = ConvertUnityDirectionalLightToIlluminance(Context, Color, Intensity);
		const float IlluminanceLux = FMath::Max3(Illuminance.R, Illuminance.G, Illuminance.B);
		if (!FMath::IsFinite(IlluminanceLux))
		{
			Report(TEXT("converted illuminance exceeds the supported float range"));
			Actor->RemoveInstanceComponent(Light);
			Light->DestroyComponent();
			continue;
		}
		// UE stores its light tint as sRGB bytes; isolate the amplitude in the lux intensity to avoid clipping.
		Light->SetLightColor(IlluminanceLux > 0.0f ? Illuminance / IlluminanceLux : FLinearColor::White, true);
		Light->SetIntensity(IlluminanceLux);
		Light->SetTemperature(Temperature);
		const ElilToonRenderPipeline EffectivePipeline = Context.SourceRenderPipeline == ElilToonMaterialRenderPipeline::ProjectDefault
			? Context.ProjectRenderPipeline : static_cast<ElilToonRenderPipeline>(static_cast<uint8>(Context.SourceRenderPipeline) - 1u);
		// The same pipeline rule as ConvertUnityDirectionalLightToIlluminance.
		const bool bEffectiveLinearIntensity = EffectivePipeline == ElilToonRenderPipeline::HDRP ||
			(EffectivePipeline == ElilToonRenderPipeline::URP ? Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear : Context.bSourceLightsUseLinearIntensity);
		Light->SetUseTemperature(bTemperature && bEffectiveLinearIntensity);
		Light->SetCastShadows(ShadowType != 0 && ShadowStrength > 0);
		Light->SetAtmosphereSunLight(false);
		Light->SetVisibility(bEnabled);
		Light->SetHiddenInGame(!bEnabled);
		Light->ComponentTags.Add(FName(*(TEXT("UnitySource:") + Node->Identity + TEXT(":") + LexToString(Alias.LocalFileId))));
		Light->RegisterComponent();
		auto* Shadow = NewObject<UlilToonLightShadowSettingsComponent>(Actor,
			MakeUniqueObjectName(Actor, UlilToonLightShadowSettingsComponent::StaticClass(), FName(*(Name.ToString() + TEXT("_Shadow")))), RF_Transactional);
		Actor->AddInstanceComponent(Shadow);
		Shadow->TargetLight = Light;
		Shadow->Settings.Mode = ShadowType == 0 ? ElilToonLightShadowMode::Disabled :
			ShadowType == 1 ? ElilToonLightShadowMode::Hard : ElilToonLightShadowMode::Soft;
		Shadow->Settings.Strength = ShadowStrength;
		Shadow->Settings.NormalBias = NormalBias;
		// Bias is an approximation: Unity's 0.05 default becomes one D16 depth unit.
		Shadow->Settings.DepthBias = FMath::Min(ShadowBias * 20.0f, 16.0f);
		Shadow->Settings.NearPlane = NearPlaneCm;
		Shadow->Settings.RequestedResolution = CustomResolution > 0 ? CustomResolution :
			Resolution >= 0 ? (256 << Resolution) : 0;
		Shadow->RegisterComponent();
		++Count;

		auto NonDefault = [&](const TCHAR* Field, const TCHAR* Default, const TCHAR* Category)
		{
			if (const auto* Value = Alias.LightProperties.Find(Field); Value && *Value != Default) { ++Omitted.FindOrAdd(Category); }
		};
		for (const TCHAR* Field : {TEXT("m_Cookie"), TEXT("m_Flare")})
		{
			if (const auto* Value = Alias.LightProperties.Find(Field); Value && ParseUnityObjectRef(*Value).FileId != 0) { ++Omitted.FindOrAdd(Field); }
		}
		NonDefault(TEXT("m_CullingMask.m_Bits"), TEXT("4294967295"), TEXT("CullingMask"));
		NonDefault(TEXT("m_RenderingLayerMask"), TEXT("1"), TEXT("RenderingLayerMask"));
		NonDefault(TEXT("m_Lightmapping"), TEXT("4"), TEXT("BakedOrMixedLighting"));
		NonDefault(TEXT("m_BounceIntensity"), TEXT("1"), TEXT("BounceIntensity"));
		NonDefault(TEXT("m_DrawHalo"), TEXT("0"), TEXT("Halo"));
		NonDefault(TEXT("m_RenderMode"), TEXT("0"), TEXT("RenderMode"));
		NonDefault(TEXT("m_Shadows.m_UseCullingMatrixOverride"), TEXT("0"), TEXT("ShadowCullingMatrixOverride"));
		NonDefault(TEXT("m_ShadowRadius"), TEXT("0"), TEXT("ShadowRadius"));
		NonDefault(TEXT("m_ShadowAngle"), TEXT("0"), TEXT("ShadowAngle"));
	}
	if (!Omitted.IsEmpty())
	{
		TArray<FString> Keys, Summary; Omitted.GetKeys(Keys); Keys.Sort();
		for (const auto& Key : Keys) { Summary.Add(FString::Printf(TEXT("%s=%d"), *Key, Omitted[Key])); }
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("UnitySceneLightFeaturesOmitted"),
			TEXT("Unsupported light features: ") + FString::Join(Summary, TEXT(", ")), Entry.UnityGuid, Entry.UnityPath);
	}
	if (Count > 0)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("UnitySceneLightUnits"),
			FString::Printf(TEXT("Converted %d Directional lights to linear RGB illuminance in lux. Source pipeline=%s; project fallback=%s; reference=%.6g lux; source color space=%s. Unity color/intensity conversion is performed once on import. UE light tint storage introduces 8-bit sRGB quantization."),
				Count, *StaticEnum<ElilToonMaterialRenderPipeline>()->GetNameStringByValue(static_cast<int64>(Context.SourceRenderPipeline)),
				*StaticEnum<ElilToonRenderPipeline>()->GetNameStringByValue(static_cast<int64>(Context.ProjectRenderPipeline)), Context.ReferenceIlluminanceLux,
				Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? TEXT("Gamma") : TEXT("Linear")), Entry.UnityGuid, Entry.UnityPath);
	}
	return Count;
}
