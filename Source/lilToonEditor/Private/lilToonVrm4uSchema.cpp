#include "lilToonVrm4uSchema.h"

#include "Components/ActorComponent.h"
#include "Engine/Texture2D.h"
#include "Interfaces/IPluginManager.h"
#include "lilToonColor.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace lilToon::Vrm4u
{
const TCHAR* const ValidatedRelease = TEXT("VRM4U_5_8_20261110");

namespace
{
const TCHAR* const PluginName = TEXT("VRM4U");
const TCHAR* const ContentRoot = TEXT("/VRM4U/");
const TCHAR* const MaterialSetClassPath = TEXT("/Script/VRM4U.VrmImportMaterialSet");
const TCHAR* const OutlineComponentClassPath = TEXT("/VRM4U/Util/Actor/latest/BP_VrmOutlineComponent.BP_VrmOutlineComponent_C");
/** The outline component builds its outline materials from the mesh's materials when this is set. */
const TCHAR* const OutlineUseCommonMaterial = TEXT("bUseCommonMaterial");

/** UVrmImportMaterialSet's parents, indexed by [bTranslucent][bTwoSided]. */
const TCHAR* const MaterialSetProperties[2][2] = {{TEXT("Opaque"), TEXT("OpaqueTwoSided")}, {TEXT("Translucent"), TEXT("TranslucentTwoSided")}};

/** The UE5 import data sets, in ETarget order. */
const TCHAR* const TargetDataSets[] = {
	TEXT("/VRM4U/ImportDataSet/UE5/DS_VRM_UE5_MToonUnLit.DS_VRM_UE5_MToonUnLit"),
	TEXT("/VRM4U/ImportDataSet/UE5/DS_VRM_UE5_MToonLit.DS_VRM_UE5_MToonLit"),
	TEXT("/VRM4U/ImportDataSet/UE5/DS_VRM_UE5_SSS.DS_VRM_UE5_SSS"),
	TEXT("/VRM4U/ImportDataSet/UE5/DS_VRM_UE5_SSSProfile.DS_VRM_UE5_SSSProfile"),
};

/** VRM4U's placeholder textures (in PlaceholderFolder) and what each stands for. */
const TCHAR* const PlaceholderFolder = TEXT("/VRM4U/MaterialUtil/");
const TPair<const TCHAR*, EPlaceholder> Placeholders[] = {
	{TEXT("T_DummyWhite"), EPlaceholder::White},
	{TEXT("T_DummyWhite_Linear"), EPlaceholder::White},
	{TEXT("T_DummyBlack"), EPlaceholder::Black},
	{TEXT("T_DummyZero"), EPlaceholder::Black},
	{TEXT("T_DummyGray"), EPlaceholder::Gray},
	{TEXT("T_Dummy_N"), EPlaceholder::FlatNormal},
	{TEXT("MaterialBackdrop"), EPlaceholder::MissingTexture},
};
const TCHAR* const WhiteTexturePath = TEXT("/VRM4U/MaterialUtil/T_DummyWhite.T_DummyWhite");

/** Overrides VRM4U's importer writes that the conversion does not read on purpose. */
const TCHAR* const IgnoredOverrides[] = {
	// Unity render state: zero for VRM 1.0 and stale after a parent change; the effective blend
	// mode, sidedness and clip value are read instead.
	TEXT("mtoon_BlendMode"), TEXT("mtoon_CullMode"), TEXT("mtoon_Cutoff"), TEXT("mtoon_SrcBlend"), TEXT("mtoon_DstBlend"),
	TEXT("mtoon_ZWrite"), TEXT("mtoon_OutlineCullMode"), TEXT("mtoon_OutlineColorMode"), TEXT("mtoon_MToonVersion"),
	TEXT("mtoon_DebugMode"), TEXT("mtoon_OutlineScaledMaxDistance"),
	// glTF PBR factors, which MToon does not use.
	TEXT("gltf_basecolor"), TEXT("gltf_RM"),
};

struct FSchema
{
	UClass* MaterialSet = nullptr;
	const FObjectPropertyBase* MaterialSetParents[2][2] = {};
};

FString Resolve(FSchema& S)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindEnabledPlugin(PluginName);
	if (!Plugin) { return TEXT("The VRM4U plugin is not enabled in this project."); }
	const FString Version = Plugin->GetDescriptor().VersionName;
	TArray<FString> Missing;
	S.MaterialSet = FindObject<UClass>(nullptr, MaterialSetClassPath);
	if (!S.MaterialSet) { Missing.Add(MaterialSetClassPath); }
	for (int32 Translucent = 0; Translucent < 2; ++Translucent)
	{
		for (int32 TwoSided = 0; TwoSided < 2; ++TwoSided)
		{
			const TCHAR* Name = MaterialSetProperties[Translucent][TwoSided];
			const FObjectPropertyBase* Property = S.MaterialSet ? FindFProperty<FObjectPropertyBase>(S.MaterialSet, Name) : nullptr;
			if (Property && !Property->PropertyClass->IsChildOf(UMaterialInterface::StaticClass())) { Property = nullptr; }
			S.MaterialSetParents[Translucent][TwoSided] = Property;
			if (!Property && S.MaterialSet) { Missing.Add(FString(MaterialSetClassPath) + TEXT(".") + Name); }
		}
	}
	if (!Missing.IsEmpty())
	{
		return FString::Printf(TEXT("VRM4U %s does not have what lilToonUE uses (validated with %s): %s."),
			*Version, ValidatedRelease, *FString::Join(Missing, TEXT(", ")));
	}
	return FString();
}

/** Plugins are only enabled or disabled with a restart, so the first answer holds. */
const FSchema* GetSchema(FString* OutReason)
{
	static FSchema Schema;
	static TOptional<FString> Reason;
	if (!Reason.IsSet()) { Reason = Resolve(Schema); }
	if (OutReason) { *OutReason = Reason.GetValue(); }
	return Reason->IsEmpty() ? &Schema : nullptr;
}

EMaterialKind ClassifyName(FStringView ObjectName)
{
	const FString Name(ObjectName);
	if (Name.Contains(TEXT("Outline"))) { return EMaterialKind::Outline; }
	if (Name.StartsWith(TEXT("MI_VrmMToon")) || Name.StartsWith(TEXT("M_VrmMToon"))) { return EMaterialKind::MToon; }
	return EMaterialKind::Other;
}

TArray<FParamSpec> MakeParamSpecs()
{
	TArray<FParamSpec> Specs;
	Specs.SetNum(static_cast<int32>(EParam::Count));
	auto Set = [&Specs](EParam Param, EParamType Type, std::initializer_list<const TCHAR*> Names)
	{
		FParamSpec& Spec = Specs[static_cast<int32>(Param)];
		Spec.Type = Type;
		for (const TCHAR* Name : Names) { Spec.Candidates.Add(FName(Name)); }
	};
	// The UE5 parents sample the VRM 1.0 texture names; the UE4 ones the VRM 0.x names.
	Set(EParam::BaseColor, EParamType::Vector, {TEXT("mtoon_Color")});
	Set(EParam::MainTex, EParamType::Texture, {TEXT("gltf_tex_diffuse"), TEXT("mtoon_tex_MainTex")});
	Set(EParam::ShadeColor, EParamType::Vector, {TEXT("mtoon_ShadeColor")});
	Set(EParam::ShadeTex, EParamType::Texture, {TEXT("mtoon_tex_Shade"), TEXT("mtoon_tex_ShadeTexture")});
	Set(EParam::ShadeShift, EParamType::Scalar, {TEXT("mtoon_ShadeShift")});
	Set(EParam::ShadeToony, EParamType::Scalar, {TEXT("mtoon_ShadeToony")});
	Set(EParam::ReceiveShadowRate, EParamType::Scalar, {TEXT("mtoon_ReceiveShadowRate")});
	Set(EParam::LightColorAttenuation, EParamType::Scalar, {TEXT("mtoon_LightColorAttenuation")});
	Set(EParam::NormalTex, EParamType::Texture, {TEXT("mtoon_tex_Normal"), TEXT("mtoon_tex_BumpMap")});
	Set(EParam::NormalScale, EParamType::Scalar, {TEXT("mtoon_NormalScale"), TEXT("mtoon_BumpScale")});
	Set(EParam::RimColor, EParamType::Vector, {TEXT("mtoon_RimColor")});
	Set(EParam::RimTex, EParamType::Texture, {TEXT("mtoon_tex_RimMultiply"), TEXT("mtoon_tex_RimTexture")});
	Set(EParam::RimFresnelPower, EParamType::Scalar, {TEXT("mtoon_RimFresnelPower")});
	Set(EParam::RimLift, EParamType::Scalar, {TEXT("mtoon_RimLift")});
	Set(EParam::RimLightingMix, EParamType::Scalar, {TEXT("mtoon_RimLightingMix")});
	Set(EParam::MatCapTex, EParamType::Texture, {TEXT("mtoon_tex_MatCap"), TEXT("mtoon_tex_SphereAdd")});
	Set(EParam::EmissionColor, EParamType::Vector, {TEXT("mtoon_EmissionColor")});
	Set(EParam::EmissionTex, EParamType::Texture, {TEXT("mtoon_tex_Emissive"), TEXT("mtoon_tex_EmissionMap")});
	Set(EParam::OutlineWidthMode, EParamType::Scalar, {TEXT("mtoon_OutlineWidthMode")});
	Set(EParam::OutlineWidth, EParamType::Scalar, {TEXT("mtoon_OutlineWidth")});
	Set(EParam::OutlineColor, EParamType::Vector, {TEXT("mtoon_OutlineColor")});
	Set(EParam::OutlineLightingMix, EParamType::Scalar, {TEXT("mtoon_OutlineLightingMix")});
	Set(EParam::OutlineWidthTex, EParamType::Texture, {TEXT("mtoon_tex_OutlineWidthMultiply"), TEXT("mtoon_tex_OutlineWidthTexture")});
	Set(EParam::UvAnimScrollX, EParamType::Scalar, {TEXT("mtoon_UvAnimScrollX")});
	Set(EParam::UvAnimScrollY, EParamType::Scalar, {TEXT("mtoon_UvAnimScrollY")});
	Set(EParam::UvAnimRotation, EParamType::Scalar, {TEXT("mtoon_UvAnimRotation")});
	Set(EParam::UvAnimMaskTex, EParamType::Texture, {TEXT("mtoon_tex_UvAnimationMask"), TEXT("mtoon_tex_UvAnimMaskTexture")});
	Set(EParam::Vrm10Mode, EParamType::Bool, {TEXT("bVRM10Mode")});
	Set(EParam::Opaque, EParamType::Bool, {TEXT("bOpaque")});
	Set(EParam::UseNormalMap, EParamType::Bool, {TEXT("bUseNormalmap")});
	Set(EParam::UseRim, EParamType::Bool, {TEXT("bUseRimLight")});
	Set(EParam::UseMatCap, EParamType::Bool, {TEXT("bUseMatCap")});
	Set(EParam::UseEmissionMap, EParamType::Bool, {TEXT("bUseEmissiveMap")});
	Set(EParam::UseUvAnim, EParamType::Bool, {TEXT("bUseUvAnim")});
	return Specs;
}
}

bool IsAvailable(FString* OutReason)
{
	return GetSchema(OutReason) != nullptr;
}

FString GetVersion()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindEnabledPlugin(PluginName);
	return Plugin ? Plugin->GetDescriptor().VersionName : FString();
}

bool IsContentPath(FStringView Path)
{
	return Path.StartsWith(ContentRoot, ESearchCase::IgnoreCase);
}

bool IsContent(const UObject* Object)
{
	return Object && IsContentPath(Object->GetPathName());
}

EMaterialKind Classify(const UMaterialInterface& Material)
{
	for (const UMaterialInterface* Current = &Material; Current;)
	{
		if (IsContent(Current)) { return ClassifyName(Current->GetName()); }
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
		Current = Instance ? Instance->Parent.Get() : nullptr;
	}
	return EMaterialKind::None;
}

EMaterialKind ClassifyParentPath(FStringView ParentObjectPath)
{
	if (!IsContentPath(ParentObjectPath)) { return EMaterialKind::None; }
	int32 Dot = INDEX_NONE;
	ParentObjectPath.FindLastChar(TEXT('.'), Dot);
	return ClassifyName(Dot == INDEX_NONE ? ParentObjectPath : ParentObjectPath.RightChop(Dot + 1));
}

const FParamSpec& GetParamSpec(EParam Param)
{
	static const TArray<FParamSpec> Specs = MakeParamSpecs();
	return Specs[static_cast<int32>(Param)];
}

bool IsIgnoredOverride(FName ParameterName)
{
	for (const TCHAR* Name : IgnoredOverrides) { if (ParameterName == Name) { return true; } }
	return false;
}

UMaterialInterface* ResolveTargetParent(ETarget Target, bool bTranslucent, bool bTwoSided, FString& OutError)
{
	const FSchema* S = GetSchema(&OutError);
	if (!S) { return nullptr; }
	const TCHAR* DataSetPath = TargetDataSets[static_cast<int32>(Target)];
	UObject* DataSet = FSoftObjectPath(DataSetPath).TryLoad();
	if (!DataSet || !DataSet->IsA(S->MaterialSet))
	{
		OutError = FString::Printf(TEXT("VRM4U's material set %s could not be loaded."), DataSetPath);
		return nullptr;
	}
	const FObjectPropertyBase* Property = S->MaterialSetParents[bTranslucent ? 1 : 0][bTwoSided ? 1 : 0];
	UMaterialInterface* Parent = Cast<UMaterialInterface>(Property->GetObjectPropertyValue_InContainer(DataSet));
	if (!Parent)
	{
		OutError = FString::Printf(TEXT("VRM4U's material set %s has no %s material."), *DataSet->GetName(), *Property->GetName());
	}
	return Parent;
}

EPlaceholder ClassifyPlaceholder(const UTexture& Texture)
{
	const FString Package = Texture.GetPackage()->GetName();
	if (!Package.StartsWith(PlaceholderFolder) || Package.Len() != FCString::Strlen(PlaceholderFolder) + Texture.GetName().Len()) { return EPlaceholder::None; }
	for (const TPair<const TCHAR*, EPlaceholder>& Placeholder : Placeholders)
	{
		if (Texture.GetName() == Placeholder.Key) { return Placeholder.Value; }
	}
	return EPlaceholder::None;
}

UTexture2D* LoadWhiteTexture()
{
	if (!GetSchema(nullptr)) { return nullptr; }
	return Cast<UTexture2D>(FSoftObjectPath(WhiteTexturePath).TryLoad());
}

UClass* LoadOutlineComponentClass(FString& OutError)
{
	if (!GetSchema(&OutError)) { return nullptr; }
	UClass* Class = Cast<UClass>(FSoftObjectPath(OutlineComponentClassPath).TryLoad());
	if (!Class || !Class->IsChildOf(UActorComponent::StaticClass()))
	{
		OutError = FString::Printf(TEXT("VRM4U's outline component %s could not be loaded."), OutlineComponentClassPath);
		return nullptr;
	}
	return Class;
}

bool ConfigureOutlineComponent(UObject& ComponentTemplate, FString& OutError)
{
	const FBoolProperty* Property = FindFProperty<FBoolProperty>(ComponentTemplate.GetClass(), OutlineUseCommonMaterial);
	if (!Property)
	{
		OutError = FString::Printf(TEXT("VRM4U's outline component has no %s; its outlines may not follow the converted materials."), OutlineUseCommonMaterial);
		return false;
	}
	Property->SetPropertyValue_InContainer(&ComponentTemplate, true);
	return true;
}

FLinearColor DecodeColor(const FLinearColor& Stored, bool bVrm10Mode)
{
	// VRM 0.x stores Unity's serialized (gamma) colors and VRM4U linearizes them in the graph;
	// VRM 1.0 stores glTF's linear factors.
	return bVrm10Mode ? Stored : ::lilToon::Color::UnitySerializedToLinear(Stored);
}

FLinearColor EncodeColor(const FLinearColor& Linear, bool bVrm10Mode)
{
	return bVrm10Mode ? Linear : ::lilToon::Color::LinearToUnitySerialized(Linear);
}
}
