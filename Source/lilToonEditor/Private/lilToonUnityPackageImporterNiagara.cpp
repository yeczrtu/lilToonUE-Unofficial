#include "lilToonUnityPackageImporterInternal.h"

#include "UnityExternalReferences.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Curves/RichCurve.h"
#include "EdGraph/EdGraphNodeUtils.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "NiagaraDataInterfaceColorCurve.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraDataInterfaceVector2DCurve.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraExternalSystemEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "lilToonUEStandardMaterial.h"

namespace UE::lilToon::UnityPackage::Private
{
namespace
{
enum class EUnityParticleSpriteBlendMode : uint8
{
	Opaque,
	Masked,
	Additive,
	Translucent
};

struct FUnityParticleSpriteMaterialState
{
	EUnityParticleSpriteBlendMode BlendMode = EUnityParticleSpriteBlendMode::Additive;
	bool bDisableDepthTest = false;
	bool bTwoSided = false;
	float OpacityMaskClipValue = 0.3333f;
};

constexpr const TCHAR* GlilToonParticleSpriteAdditiveParentAssetName = TEXT("M_lilToonUnityParticleSprite");
constexpr const TCHAR* GlilToonDefaultParticleTexturePath = TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture");

EBlendMode ToUnrealParticleSpriteBlendMode(EUnityParticleSpriteBlendMode BlendMode)
{
	switch (BlendMode)
	{
	case EUnityParticleSpriteBlendMode::Opaque:
		return BLEND_Opaque;
	case EUnityParticleSpriteBlendMode::Masked:
		return BLEND_Masked;
	case EUnityParticleSpriteBlendMode::Translucent:
		return BLEND_Translucent;
	case EUnityParticleSpriteBlendMode::Additive:
	default:
		return BLEND_Additive;
	}
}

const TCHAR* GetUnityParticleSpriteBlendToken(EUnityParticleSpriteBlendMode BlendMode)
{
	switch (BlendMode)
	{
	case EUnityParticleSpriteBlendMode::Opaque:
		return TEXT("Opaque");
	case EUnityParticleSpriteBlendMode::Masked:
		return TEXT("Masked");
	case EUnityParticleSpriteBlendMode::Translucent:
		return TEXT("Translucent");
	case EUnityParticleSpriteBlendMode::Additive:
	default:
		return TEXT("Additive");
	}
}

FString GetUnityParticleSpriteParentAssetName(const FUnityParticleSpriteMaterialState& State)
{
	const bool bDefaultAdditiveState =
		State.BlendMode == EUnityParticleSpriteBlendMode::Additive &&
		!State.bDisableDepthTest &&
		!State.bTwoSided;
	if (bDefaultAdditiveState)
	{
		return GlilToonParticleSpriteAdditiveParentAssetName;
	}

	FString AssetName = FString::Printf(
		TEXT("%s_%s"),
		GlilToonParticleSpriteAdditiveParentAssetName,
		GetUnityParticleSpriteBlendToken(State.BlendMode));
	if (State.bDisableDepthTest)
	{
		AssetName += TEXT("_NoDepthTest");
	}
	if (State.bTwoSided)
	{
		AssetName += TEXT("_TwoSided");
	}
	if (State.BlendMode == EUnityParticleSpriteBlendMode::Masked)
	{
		const int32 ClipToken = FMath::Clamp(FMath::RoundToInt(State.OpacityMaskClipValue * 1000.0f), 0, 1000);
		AssetName += FString::Printf(TEXT("_Clip%03d"), ClipToken);
	}
	return AssetName;
}

template <typename ExpressionType>
ExpressionType* AddParticleMaterialExpression(UMaterial* Material, const int32 EditorX, const int32 EditorY)
{
	ExpressionType* Expression = NewObject<ExpressionType>(Material);
	Expression->MaterialExpressionEditorX = EditorX;
	Expression->MaterialExpressionEditorY = EditorY;
	Material->GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

UMaterialExpressionTextureSampleParameter2D* AddParticleTextureParameter(
	UMaterial* Material,
	const FName ParameterName,
	const int32 EditorX,
	const int32 EditorY)
{
	UMaterialExpressionTextureSampleParameter2D* Expression =
		AddParticleMaterialExpression<UMaterialExpressionTextureSampleParameter2D>(Material, EditorX, EditorY);
	Expression->ParameterName = ParameterName;
	Expression->ExpressionGUID = FGuid::NewGuid();
	Expression->Group = TEXT("Particle");
	Expression->SortPriority = 0;
	if (UTexture* DefaultTexture = LoadObject<UTexture>(nullptr, GlilToonDefaultParticleTexturePath))
	{
		Expression->Texture = DefaultTexture;
	}
	else
	{
		Expression->SetDefaultTexture();
	}
	Expression->SamplerType = SAMPLERTYPE_Color;
	Expression->SamplerSource = SSM_Wrap_WorldGroupSettings;
	return Expression;
}

UMaterialExpressionVectorParameter* AddParticleVectorParameter(
	UMaterial* Material,
	const FName ParameterName,
	const FLinearColor DefaultValue,
	const int32 EditorX,
	const int32 EditorY)
{
	UMaterialExpressionVectorParameter* Expression =
		AddParticleMaterialExpression<UMaterialExpressionVectorParameter>(Material, EditorX, EditorY);
	Expression->ParameterName = ParameterName;
	Expression->ExpressionGUID = FGuid::NewGuid();
	Expression->Group = TEXT("Particle");
	Expression->SortPriority = 1;
	Expression->DefaultValue = DefaultValue;
	return Expression;
}

UMaterialExpressionMultiply* AddParticleMultiply(
	UMaterial* Material,
	UMaterialExpression* A,
	UMaterialExpression* B,
	const int32 EditorX,
	const int32 EditorY,
	const int32 AOutputIndex = 0,
	const int32 BOutputIndex = 0)
{
	UMaterialExpressionMultiply* Expression =
		AddParticleMaterialExpression<UMaterialExpressionMultiply>(Material, EditorX, EditorY);
	Expression->A.Connect(AOutputIndex, A);
	Expression->B.Connect(BOutputIndex, B);
	return Expression;
}

void ConfigureUnityParticleSpriteParentMaterial(UMaterial* Material, const FUnityParticleSpriteMaterialState& State)
{
	if (!Material)
	{
		return;
	}

	Material->Modify();
	Material->MaterialDomain = MD_Surface;
	Material->BlendMode = ToUnrealParticleSpriteBlendMode(State.BlendMode);
	Material->SetShadingModel(MSM_Unlit);
	Material->TwoSided = State.bTwoSided;
	Material->bDisableDepthTest = State.bDisableDepthTest;
	Material->OpacityMaskClipValue = State.OpacityMaskClipValue;
	Material->bAutomaticallySetUsageInEditor = true;

	Material->GetExpressionCollection().Empty();
	UMaterialExpressionTextureSampleParameter2D* MainTex = AddParticleTextureParameter(Material, TEXT("MainTex"), -900, -160);
	UMaterialExpressionVectorParameter* TintColor = AddParticleVectorParameter(Material, TEXT("TintColor"), FLinearColor::White, -900, 40);
	UMaterialExpressionScalarParameter* TintScale =
		AddParticleMaterialExpression<UMaterialExpressionScalarParameter>(Material, -600, 260);
	TintScale->ParameterName = TEXT("TintScale");
	TintScale->ExpressionGUID = FGuid::NewGuid();
	TintScale->Group = TEXT("Particle");
	TintScale->SortPriority = 2;
	TintScale->DefaultValue = 1.0f;
	// Per-particle color carries Unity's start color and Color over Lifetime.
	UMaterialExpressionParticleColor* ParticleColor =
		AddParticleMaterialExpression<UMaterialExpressionParticleColor>(Material, -900, 260);
	UMaterialExpressionMultiply* TextureTintRgb = AddParticleMultiply(Material, MainTex, TintColor, -600, -160);
	UMaterialExpressionMultiply* ParticleTintRgb = AddParticleMultiply(Material, TextureTintRgb, ParticleColor, -400, -160);
	UMaterialExpressionMultiply* TintedRgb = AddParticleMultiply(Material, ParticleTintRgb, TintScale, -200, -120);
	UMaterialExpressionMultiply* TextureTintAlpha = AddParticleMultiply(Material, MainTex, TintColor, -600, 100, 4, 4);
	UMaterialExpressionMultiply* TintedAlpha = AddParticleMultiply(Material, TextureTintAlpha, ParticleColor, -400, 140, 0, 4);

	if (UMaterialEditorOnlyData* EditorOnlyData = Material->GetEditorOnlyData())
	{
		EditorOnlyData->EmissiveColor.Connect(0, TintedRgb);
		if (State.BlendMode == EUnityParticleSpriteBlendMode::Masked)
		{
			EditorOnlyData->OpacityMask.Connect(0, TintedAlpha);
		}
		else if (State.BlendMode != EUnityParticleSpriteBlendMode::Opaque)
		{
			EditorOnlyData->Opacity.Connect(0, TintedAlpha);
		}
	}

	// Set the usage bit after the graph is complete. Calling SetMaterialUsage
	// earlier can kick off a compile for a half-built transient graph and leave
	// the asset on the default material during import.
	Material->SetUsageByFlag(MATUSAGE_NiagaraSprites, true);

	::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Material);
	Material->MarkPackageDirty();
}

UMaterial* CreateUnityParticleSpriteParentMaterialAssetAtRoot(
	const FString& PackageRoot,
	const FUnityParticleSpriteMaterialState& State)
{
	const FString PackagePath = PackageRoot.IsEmpty() ? FString(TEXT("/Game")) : PackageRoot;
	const FString ParentAssetName = GetUnityParticleSpriteParentAssetName(State);
	const FString PackageName = PackagePath / ParentAssetName;
	const FString ObjectPath = FString::Printf(
		TEXT("%s.%s"),
		*PackageName,
		*ParentAssetName);

	if (UMaterial* ExistingMaterial = LoadObject<UMaterial>(nullptr, *ObjectPath))
	{
		ConfigureUnityParticleSpriteParentMaterial(ExistingMaterial, State);
		return ExistingMaterial;
	}

	UPackage* Package = CreatePackage(*PackageName);
	if (!Package)
	{
		return nullptr;
	}

	UMaterial* Material = NewObject<UMaterial>(
		Package,
		UMaterial::StaticClass(),
		FName(*ParentAssetName),
		RF_Public | RF_Standalone | RF_Transactional);
	if (!Material)
	{
		return nullptr;
	}

	ConfigureUnityParticleSpriteParentMaterial(Material, State);
	FAssetRegistryModule::AssetCreated(Material);
	Package->MarkPackageDirty();
	return Material;
}

} // namespace

FString MakeUnityParticleSystemKey(const FUnityParticleSystemData& ParticleSystem)
{
	const FString Guid = ParticleSystem.Source ? ParticleSystem.Source->UnityGuid : FString();
	if (Guid.IsEmpty() || ParticleSystem.UnityFileId == 0)
	{
		return FString();
	}
	return Guid.ToLower() + TEXT(":") + LexToString(ParticleSystem.UnityFileId);
}

namespace
{
FUnityMaterialData* FindUnityMaterialDataByGuid(FlilToonUnityPackageImportContext& Context, const FString& Guid)
{
	if (Guid.IsEmpty())
	{
		return nullptr;
	}

	for (FUnityMaterialData& UnityMaterial : Context.UnityMaterials)
	{
		if (UnityMaterial.Source && UnityMaterial.Source->UnityGuid.Equals(Guid, ESearchCase::IgnoreCase))
		{
			return &UnityMaterial;
		}
	}
	return nullptr;
}

UTexture2D* ResolveUnityParticleTexture(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial)
{
	for (const TCHAR* TextureKey : { TEXT("_MainTex"), TEXT("_BaseMap"), TEXT("_Main2ndTex") })
	{
		if (const FUnityTexEnvLite* TexEnv = UnityMaterial.Textures.Find(FString(TextureKey)))
		{
			if (UTexture2D* const* Texture = Context.TexturesByGuid.Find(TexEnv->Texture.Guid))
			{
				return *Texture;
			}
			if (UTexture2D* ExternalTexture = ResolveExternalUnityTexture(
				Context, TexEnv->Texture, EUnityExternalTextureDefault::White, UnityMaterial.Name + TEXT(".") + TextureKey))
			{
				return ExternalTexture;
			}
		}
	}
	return nullptr;
}

/**
 * Built-in legacy particle shaders (Particles/Additive, Alpha Blended, ...) read
 * _TintColor and double the result. They also expose _InvFade, which the
 * Standard particle shaders do not. Both facts are read from Unity's built-in
 * shader source (DefaultResourcesExtra/Particle*.shader, MIT; see
 * ThirdPartyNotices.md).
 */
bool IsUnityLegacyParticleTintMaterial(const FUnityMaterialData& UnityMaterial)
{
	return UnityMaterial.Colors.Contains(TEXT("_TintColor")) &&
		(UnityMaterial.Floats.Contains(TEXT("_InvFade")) || !UnityMaterial.Colors.Contains(TEXT("_Color")));
}

FLinearColor ResolveUnityParticleTint(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial)
{
	const FLinearColor Tint = IsUnityLegacyParticleTintMaterial(UnityMaterial)
		? FindUnitySerializedColor(UnityMaterial, { TEXT("_TintColor") }, FLinearColor::White)
		: FindUnitySerializedColor(
			UnityMaterial,
			{ TEXT("_Color"), TEXT("_BaseColor"), TEXT("_TintColor") },
			FLinearColor::White);
	return ConvertUnitySerializedColorToLinear(Context, Tint);
}

float ResolveUnityParticleTintScale(const FUnityMaterialData& UnityMaterial)
{
	return IsUnityLegacyParticleTintMaterial(UnityMaterial) ? 2.0f : 1.0f;
}

float ResolveUnityParticleFloat(const FUnityMaterialData& UnityMaterial, const TCHAR* Key, float DefaultValue)
{
	if (const float* Value = UnityMaterial.Floats.Find(FString(Key)))
	{
		return *Value;
	}
	return DefaultValue;
}

bool TryResolveUnityParticleFloat(const FUnityMaterialData& UnityMaterial, const TCHAR* Key, float& OutValue)
{
	if (const float* Value = UnityMaterial.Floats.Find(FString(Key)))
	{
		OutValue = *Value;
		return true;
	}
	return false;
}

FUnityParticleSpriteMaterialState ResolveUnityParticleSpriteMaterialState(const FUnityMaterialData& UnityMaterial)
{
	const FString RenderType = UnityMaterial.StringTags.FindRef(TEXT("RenderType"));
	const bool bTransparentTag = RenderType.Equals(TEXT("Transparent"), ESearchCase::IgnoreCase) ||
		RenderType.Equals(TEXT("Fade"), ESearchCase::IgnoreCase);
	const bool bCutoutTag = RenderType.Equals(TEXT("TransparentCutout"), ESearchCase::IgnoreCase) ||
		RenderType.Equals(TEXT("Cutout"), ESearchCase::IgnoreCase);
	const bool bAlphaTestKeyword = UnityMaterial.ValidShaderKeywords.Contains(TEXT("_ALPHATEST_ON"));
	const bool bAlphaBlendKeyword =
		UnityMaterial.ValidShaderKeywords.Contains(TEXT("_ALPHABLEND_ON")) ||
		UnityMaterial.ValidShaderKeywords.Contains(TEXT("_ALPHAPREMULTIPLY_ON"));
	const int32 Mode = FMath::RoundToInt(ResolveUnityParticleFloat(UnityMaterial, TEXT("_Mode"), 0.0f));
	const int32 SrcBlend = FMath::RoundToInt(ResolveUnityParticleFloat(UnityMaterial, TEXT("_SrcBlend"), 1.0f));
	const int32 DstBlend = FMath::RoundToInt(ResolveUnityParticleFloat(UnityMaterial, TEXT("_DstBlend"), 0.0f));
	const bool bAlphaBlendState = SrcBlend == 5 || SrcBlend == 10 || DstBlend == 5 || DstBlend == 10;
	const bool bAdditiveBlendState = DstBlend == 1 && (SrcBlend == 1 || SrcBlend == 5);
	const FString ShaderPath = UnityMaterial.ShaderPath;

	FUnityParticleSpriteMaterialState State;
	if (bAlphaTestKeyword || bCutoutTag || Mode == 1 || ShaderPath.Contains(TEXT("Cutout"), ESearchCase::IgnoreCase))
	{
		State.BlendMode = EUnityParticleSpriteBlendMode::Masked;
	}
	else if (bAdditiveBlendState || ShaderPath.Contains(TEXT("Additive"), ESearchCase::IgnoreCase))
	{
		State.BlendMode = EUnityParticleSpriteBlendMode::Additive;
	}
	else if (bTransparentTag || bAlphaBlendKeyword || Mode == 2 || Mode == 3 || bAlphaBlendState ||
		ShaderPath.Contains(TEXT("Transparent"), ESearchCase::IgnoreCase) ||
		ShaderPath.Contains(TEXT("Alpha Blended"), ESearchCase::IgnoreCase))
	{
		State.BlendMode = EUnityParticleSpriteBlendMode::Translucent;
	}
	else
	{
		State.BlendMode = EUnityParticleSpriteBlendMode::Additive;
	}

	float ZTest = 4.0f;
	if (TryResolveUnityParticleFloat(UnityMaterial, TEXT("_ZTest"), ZTest))
	{
		const int32 ZTestMode = FMath::RoundToInt(ZTest);
		State.bDisableDepthTest = ZTestMode == 0 || ZTestMode == 8;
	}

	float Cull = 2.0f;
	if (TryResolveUnityParticleFloat(UnityMaterial, TEXT("_Cull"), Cull))
	{
		State.bTwoSided = FMath::RoundToInt(Cull) == 0;
	}

	State.OpacityMaskClipValue = FMath::Clamp(
		ResolveUnityParticleFloat(UnityMaterial, TEXT("_Cutoff"), State.OpacityMaskClipValue),
		0.0f,
		1.0f);
	return State;
}

UMaterialInterface* CreateUnityParticleSpriteMaterialInstance(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& UnityMaterial,
	UMaterial* ParentMaterial)
{
	if (!UnityMaterial.Source || !ParentMaterial)
	{
		return ParentMaterial;
	}

	const FString MaterialSubPath = MakeUnitySourceSubPath(Context, *UnityMaterial.Source, TEXT("Materials"));
	const FString PackageName = MakeLongPackagePath(
		Context.DestinationRoot,
		MaterialSubPath,
		TEXT("MI_"),
		UnityMaterial.Name + TEXT("_NiagaraSprite"));
	const FString AssetName = GetPackageObjectName(PackageName);
	const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *PackageName, *AssetName);

	UMaterialInstanceConstant* MaterialInstance = LoadObject<UMaterialInstanceConstant>(nullptr, *ObjectPath);
	bool bCreated = false;
	if (!MaterialInstance)
	{
		UPackage* Package = CreatePackage(*PackageName);
		MaterialInstance = NewObject<UMaterialInstanceConstant>(
			Package,
			*AssetName,
			RF_Public | RF_Standalone | RF_Transactional);
		bCreated = MaterialInstance != nullptr;
	}

	if (!MaterialInstance)
	{
		return ParentMaterial;
	}

	MaterialInstance->Modify();
	MaterialInstance->SetParentEditorOnly(ParentMaterial);
	if (UTexture2D* MainTexture = ResolveUnityParticleTexture(Context, UnityMaterial))
	{
		MaterialInstance->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("MainTex")), MainTexture);
	}
	MaterialInstance->SetVectorParameterValueEditorOnly(
		FMaterialParameterInfo(TEXT("TintColor")),
		ResolveUnityParticleTint(Context, UnityMaterial));
	MaterialInstance->SetScalarParameterValueEditorOnly(
		FMaterialParameterInfo(TEXT("TintScale")),
		ResolveUnityParticleTintScale(UnityMaterial));
	::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(MaterialInstance);

	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(MaterialInstance);
	}
	MaterialInstance->GetPackage()->MarkPackageDirty();
	Context.TrackCreatedAsset(MaterialInstance);
	AddGeneratedAsset(
		Context,
		TEXT("NiagaraSpriteMaterialInstance"),
		UnityMaterial.Source->UnityGuid,
		UnityMaterial.Source->UnityPath,
		MaterialInstance);
	return MaterialInstance;
}

UMaterialInterface* ResolveUnityParticleSpriteMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem)
{
	if (FUnityMaterialData* UnityMaterial = FindUnityMaterialDataByGuid(Context, ParticleSystem.RendererMaterial.Guid))
	{
		const FUnityParticleSpriteMaterialState State = ResolveUnityParticleSpriteMaterialState(*UnityMaterial);
		UMaterial* ParentMaterial = CreateUnityParticleSpriteParentMaterialAssetAtRoot(Context.DestinationRoot, State);
		if (!ParentMaterial)
		{
			ParentMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
		}
		return CreateUnityParticleSpriteMaterialInstance(Context, *UnityMaterial, ParentMaterial);
	}

	const FUnityParticleSpriteMaterialState DefaultState;
	if (UMaterial* DefaultParentMaterial = CreateUnityParticleSpriteParentMaterialAssetAtRoot(Context.DestinationRoot, DefaultState))
	{
		return DefaultParentMaterial;
	}
	return UMaterial::GetDefaultMaterial(MD_Surface);
}

UNiagaraNodeOutput* FindNiagaraOutputNode(UNiagaraGraph* Graph, ENiagaraScriptUsage ScriptUsage)
{
	if (!Graph)
	{
		return nullptr;
	}

	for (UEdGraphNode* Node : Graph->Nodes)
	{
		UNiagaraNodeOutput* OutputNode = Cast<UNiagaraNodeOutput>(Node);
		if (OutputNode && OutputNode->GetUsage() == ScriptUsage)
		{
			return OutputNode;
		}
	}
	return nullptr;
}

UNiagaraNodeFunctionCall* AddNiagaraModuleFromAssetPath(const TCHAR* AssetPath, UNiagaraNodeOutput* TargetOutputNode)
{
	if (!AssetPath || !TargetOutputNode)
	{
		return nullptr;
	}

	UNiagaraScript* ModuleScript = LoadObject<UNiagaraScript>(nullptr, AssetPath);
	if (!ModuleScript)
	{
		UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("Failed to load Niagara module '%s'."), AssetPath);
		return nullptr;
	}

	return FNiagaraStackGraphUtilities::AddScriptModuleToStack(ModuleScript, *TargetOutputNode);
}

template <typename DataInterfaceType>
DataInterfaceType* SetNiagaraDataInterfaceInput(UNiagaraNodeFunctionCall* TargetFunctionCallNode, FName InputName)
{
	if (!TargetFunctionCallNode)
	{
		return nullptr;
	}

	FNiagaraParameterHandle InputHandle = FNiagaraParameterHandle::CreateModuleParameterHandle(InputName);
	FNiagaraParameterHandle AliasedInputHandle =
		FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(InputHandle, TargetFunctionCallNode);
	UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(
		*TargetFunctionCallNode,
		AliasedInputHandle,
		FNiagaraTypeDefinition(DataInterfaceType::StaticClass()),
		FGuid(),
		FGuid());

	if (OverridePin.LinkedTo.Num() > 0)
	{
		TArray<UEdGraphNode*> LinkedInputNodes;
		for (UEdGraphPin* LinkedPin : OverridePin.LinkedTo)
		{
			if (LinkedPin && Cast<UNiagaraNodeInput>(LinkedPin->GetOwningNode()))
			{
				LinkedInputNodes.AddUnique(LinkedPin->GetOwningNode());
			}
		}
		OverridePin.BreakAllPinLinks(true);
		for (UEdGraphNode* LinkedInputNode : LinkedInputNodes)
		{
			if (LinkedInputNode && LinkedInputNode->GetGraph())
			{
				LinkedInputNode->GetGraph()->RemoveNode(LinkedInputNode);
			}
		}
	}

	UNiagaraDataInterface* DataInterface = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(
		OverridePin,
		DataInterfaceType::StaticClass(),
		AliasedInputHandle.GetParameterHandleString().ToString(),
		DataInterface);
	if (DataInterface)
	{
		DataInterface->Modify();
	}
	return Cast<DataInterfaceType>(DataInterface);
}

void AddUnityParticleCurveKey(FRichCurve& TargetCurve, float Time, float Value)
{
	const FKeyHandle KeyHandle = TargetCurve.AddKey(FMath::Clamp(Time, 0.0f, 1.0f), Value);
	TargetCurve.SetKeyInterpMode(KeyHandle, RCIM_Linear);
}

/** Lifetime curve keys with Unity's curve multiplier applied, or a flat constant. */
void FillUnityParticleRichCurve(FRichCurve& TargetCurve, const FUnityParticleFloatCurve& UnityCurve, float DefaultValue)
{
	TargetCurve.Reset();
	const bool bUseCurveKeys = UnityCurve.MinMaxState == 1 || UnityCurve.MinMaxState == 2;
	const bool bUseMaxCurve = UnityCurve.MaxCurveKeys.Num() > 0;
	static const TArray<FUnityParticleCurveKey> EmptyCurveKeys;
	const TArray<FUnityParticleCurveKey>& Keys = bUseCurveKeys
		? (bUseMaxCurve ? UnityCurve.MaxCurveKeys : UnityCurve.MinCurveKeys)
		: EmptyCurveKeys;
	const float CurveScalar = bUseMaxCurve ? UnityCurve.Scalar : UnityCurve.MinScalar;
	if (Keys.Num() == 0)
	{
		const float ConstantValue = UnityCurve.GetConstant(DefaultValue);
		AddUnityParticleCurveKey(TargetCurve, 0.0f, ConstantValue);
		AddUnityParticleCurveKey(TargetCurve, 1.0f, ConstantValue);
		return;
	}

	if (Keys[0].Time > 0.0f)
	{
		AddUnityParticleCurveKey(TargetCurve, 0.0f, Keys[0].Value * CurveScalar);
	}
	for (const FUnityParticleCurveKey& Key : Keys)
	{
		AddUnityParticleCurveKey(TargetCurve, Key.Time, Key.Value * CurveScalar);
	}
	if (Keys.Last().Time < 1.0f)
	{
		AddUnityParticleCurveKey(TargetCurve, 1.0f, Keys.Last().Value * CurveScalar);
	}
}

template <typename CurveDataInterfaceType>
void FinishUnityParticleCurveDataInterface(CurveDataInterfaceType* CurveDataInterface)
{
	CurveDataInterface->UpdateTimeRanges();
#if WITH_EDITORONLY_DATA
	CurveDataInterface->UpdateLUT();
#endif
}

bool SetUnityParticleFloatCurveInput(
	UNiagaraNodeFunctionCall* Node,
	FName InputName,
	const FUnityParticleFloatCurve& UnityCurve,
	float DefaultValue)
{
	UNiagaraDataInterfaceCurve* Curve = SetNiagaraDataInterfaceInput<UNiagaraDataInterfaceCurve>(Node, InputName);
	if (!Curve)
	{
		return false;
	}
	FillUnityParticleRichCurve(Curve->Curve, UnityCurve, DefaultValue);
	FinishUnityParticleCurveDataInterface(Curve);
	return true;
}

bool SetUnityParticleVector2DCurveInput(
	UNiagaraNodeFunctionCall* Node,
	FName InputName,
	const FUnityParticleFloatCurve& UnityCurveX,
	const FUnityParticleFloatCurve& UnityCurveY,
	float DefaultValue)
{
	UNiagaraDataInterfaceVector2DCurve* Curve =
		SetNiagaraDataInterfaceInput<UNiagaraDataInterfaceVector2DCurve>(Node, InputName);
	if (!Curve)
	{
		return false;
	}
	FillUnityParticleRichCurve(Curve->XCurve, UnityCurveX, DefaultValue);
	FillUnityParticleRichCurve(Curve->YCurve, UnityCurveY, DefaultValue);
	FinishUnityParticleCurveDataInterface(Curve);
	return true;
}

bool SetUnityParticleGradientInput(
	const FlilToonUnityPackageImportContext& Context,
	UNiagaraNodeFunctionCall* Node,
	FName InputName,
	const FUnityParticleGradient& Gradient)
{
	UNiagaraDataInterfaceColorCurve* Curve =
		SetNiagaraDataInterfaceInput<UNiagaraDataInterfaceColorCurve>(Node, InputName);
	if (!Curve)
	{
		return false;
	}
	Curve->RedCurve.Reset();
	Curve->GreenCurve.Reset();
	Curve->BlueCurve.Reset();
	Curve->AlphaCurve.Reset();
	// Sample every key time so each channel keeps the gradient's shape; Fixed
	// gradients get a second key just before each step.
	TArray<float> Times = Gradient.GetKeyTimes();
	if (Gradient.bFixed)
	{
		const TArray<float> StepTimes = Times;
		for (const float Time : StepTimes)
		{
			if (Time > 0.001f)
			{
				Times.AddUnique(Time - 0.001f);
			}
		}
		Times.Sort();
	}
	for (const float Time : Times)
	{
		const FLinearColor Color = ConvertUnitySerializedColorToLinear(Context, Gradient.Evaluate(Time));
		AddUnityParticleCurveKey(Curve->RedCurve, Time, Color.R);
		AddUnityParticleCurveKey(Curve->GreenCurve, Time, Color.G);
		AddUnityParticleCurveKey(Curve->BlueCurve, Time, Color.B);
		AddUnityParticleCurveKey(Curve->AlphaCurve, Time, Color.A);
	}
	FinishUnityParticleCurveDataInterface(Curve);
	return true;
}

/**
 * A module input written through the Niagara stack after the emitter is part
 * of the system. The stack resolves static switches, rapid-iteration values
 * and dynamic inputs exactly as the editor does, and reports unknown inputs.
 */
struct FUnityParticleStackInputWrite
{
	ENiagaraScriptUsage ScriptUsage = ENiagaraScriptUsage::ParticleSpawnScript;
	FName ModuleName;
	TArray<FName> InputPath;
	/** Non-empty for enum and static-switch inputs, matched against display names. */
	FString EnumDisplayName;
	/** Enum asset for switches whose stack input reports a plain integer type. */
	const TCHAR* EnumAssetPath = nullptr;
	FNiagaraExt_StackInputValue Value;
};

struct FUnityParticleEmitterBuild
{
	TArray<FUnityParticleStackInputWrite> StackWrites;
	TArray<FString> Approximations;
	TArray<FString> Modules;
	bool bComplete = true;

	FUnityParticleStackInputWrite& AddWrite(
		ENiagaraScriptUsage ScriptUsage,
		const UNiagaraNodeFunctionCall* Node,
		std::initializer_list<FName> InputPath)
	{
		FUnityParticleStackInputWrite& Write = StackWrites.AddDefaulted_GetRef();
		Write.ScriptUsage = ScriptUsage;
		Write.ModuleName = FName(*Node->GetFunctionName());
		Write.InputPath = InputPath;
		return Write;
	}

	void SetEnum(
		ENiagaraScriptUsage ScriptUsage,
		const UNiagaraNodeFunctionCall* Node,
		FName InputName,
		const TCHAR* DisplayName,
		const TCHAR* EnumAssetPath = nullptr)
	{
		if (Node)
		{
			FUnityParticleStackInputWrite& Write = AddWrite(ScriptUsage, Node, { InputName });
			Write.EnumDisplayName = DisplayName;
			Write.EnumAssetPath = EnumAssetPath;
		}
	}

	void SetFloat(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, float Value)
	{
		if (Node)
		{
			AddWrite(ScriptUsage, Node, { InputName }).Value.InitializeAs<FNiagaraFloat>().Value = Value;
		}
	}

	void SetInt(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, int32 Value)
	{
		if (Node)
		{
			AddWrite(ScriptUsage, Node, { InputName }).Value.InitializeAs<FNiagaraInt32>().Value = Value;
		}
	}

	void SetBool(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, bool bValue)
	{
		if (Node)
		{
			AddWrite(ScriptUsage, Node, { InputName }).Value.InitializeAs<FNiagaraBool>().SetValue(bValue);
		}
	}

	/** Float math types are described by TVariantStructure, not TBaseStructure. */
	template <typename ValueType>
	static void InitializeVariantValue(FNiagaraExt_StackInputValue& Target, const ValueType& Value)
	{
		Target.InitializeAs(TVariantStructure<ValueType>::Get(), reinterpret_cast<const uint8*>(&Value));
	}

	void SetVector(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, const FVector3f& Value)
	{
		if (Node)
		{
			InitializeVariantValue(AddWrite(ScriptUsage, Node, { InputName }).Value, Value);
		}
	}

	void SetVector2(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, const FVector2f& Value)
	{
		if (Node)
		{
			InitializeVariantValue(AddWrite(ScriptUsage, Node, { InputName }).Value, Value);
		}
	}

	void SetColor(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, const FLinearColor& Value)
	{
		if (Node)
		{
			AddWrite(ScriptUsage, Node, { InputName }).Value.InitializeAs<FLinearColor>(Value);
		}
	}

	/** A constant, or a standard uniform-random dynamic input when Min and Max differ. */
	void SetFloatRange(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, float Min, float Max)
	{
		if (!Node)
		{
			return;
		}
		if (FMath::IsNearlyEqual(Min, Max))
		{
			SetFloat(ScriptUsage, Node, InputName, Max);
			return;
		}
		AddWrite(ScriptUsage, Node, { InputName }).Value.InitializeAs<FNiagaraExt_StackInputData_DynamicInput>().DynamicInputAsset =
			LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/DynamicInputs/UniformRange/UniformRangedFloat.UniformRangedFloat"));
		AddWrite(ScriptUsage, Node, { InputName, TEXT("Minimum") }).Value.InitializeAs<FNiagaraFloat>().Value = Min;
		AddWrite(ScriptUsage, Node, { InputName, TEXT("Maximum") }).Value.InitializeAs<FNiagaraFloat>().Value = Max;
	}

	void SetVectorRange(ENiagaraScriptUsage ScriptUsage, const UNiagaraNodeFunctionCall* Node, FName InputName, const FVector3f& Min, const FVector3f& Max)
	{
		if (!Node)
		{
			return;
		}
		if (Min.Equals(Max))
		{
			SetVector(ScriptUsage, Node, InputName, Max);
			return;
		}
		AddWrite(ScriptUsage, Node, { InputName }).Value.InitializeAs<FNiagaraExt_StackInputData_DynamicInput>().DynamicInputAsset =
			LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/DynamicInputs/UniformRange/UniformRangedVector.UniformRangedVector"));
		InitializeVariantValue(AddWrite(ScriptUsage, Node, { InputName, TEXT("Minimum") }).Value, Min);
		InitializeVariantValue(AddWrite(ScriptUsage, Node, { InputName, TEXT("Maximum") }).Value, Max);
	}

	UNiagaraNodeFunctionCall* AddModule(const TCHAR* AssetPath, UNiagaraNodeOutput* Output)
	{
		UNiagaraNodeFunctionCall* Node = AddNiagaraModuleFromAssetPath(AssetPath, Output);
		if (Node)
		{
			Modules.Add(Node->GetFunctionName());
		}
		else
		{
			bComplete = false;
		}
		return Node;
	}
};

float GetUnityParticleAbsMaxComponent(const FVector& Value)
{
	return static_cast<float>(FMath::Max3(FMath::Abs(Value.X), FMath::Abs(Value.Y), FMath::Abs(Value.Z)));
}

/** Unity values converted to Unreal units, seconds and the emitter's local frame. */
struct FUnityParticleNiagaraValues
{
	float TimeScale = 1.0f;
	float SizeScale = 1.0f;
	float ShapeScale = 1.0f;
	bool bLocalSpace = true;
	float SpawnRate = 0.0f;
	float LifetimeMin = 1.0f;
	float LifetimeMax = 1.0f;
	float SpeedMin = 0.0f;
	float SpeedMax = 0.0f;
	bool bNonUniformSize = false;
	FVector2f SizeMin = FVector2f(1.0f);
	FVector2f SizeMax = FVector2f(1.0f);
	float RotationMin = 0.0f;
	float RotationMax = 0.0f;
	FLinearColor ColorMin = FLinearColor::White;
	FLinearColor ColorMax = FLinearColor::White;
	FVector3f Gravity = FVector3f::ZeroVector;
	FVector3f Force = FVector3f::ZeroVector;
	bool bForceInWorldSpace = false;
	FVector3f ExtraVelocity = FVector3f::ZeroVector;
	bool bExtraVelocityInWorldSpace = false;
	float RotationRate = 0.0f;
	float LoopDuration = 5.0f;
	float LoopDelay = 0.0f;
	float ShapeRadius = 0.0f;
	FVector3f ShapeBoxSize = FVector3f(100.0f);
};

/** Unity world axes to Unreal world axes (see ConvertUnityPrefabPositionToUnreal). */
FVector3f ConvertUnityParticleWorldVector(const FVector& UnityValue, float Scale)
{
	return FVector3f(
		static_cast<float>(UnityValue.Z) * Scale,
		static_cast<float>(UnityValue.X) * Scale,
		static_cast<float>(UnityValue.Y) * Scale);
}

/**
 * Unity particle-system local vector in the emitter frame. The emitter keeps
 * Unity's local axes but includes the ShapeModule rotation, so undo it.
 */
FVector3f ConvertUnityParticleLocalVector(const FUnityParticleSystemData& ParticleSystem, const FVector& UnityValue, float Scale)
{
	return FVector3f(MakeUnityParticleShapeTransform(ParticleSystem).GetRotation().UnrotateVector(UnityValue) * Scale);
}

FVector GetUnityParticleVectorCurveConstant(const FUnityParticleVectorCurve& Curve)
{
	return FVector(Curve.X.GetConstant(0.0f), Curve.Y.GetConstant(0.0f), Curve.Z.GetConstant(0.0f));
}

FUnityParticleNiagaraValues ComputeUnityParticleNiagaraValues(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem)
{
	FUnityParticleNiagaraValues Values;
	const float SimulationSpeed = FMath::Max(ParticleSystem.SimulationSpeed, 0.0f);
	Values.TimeScale = FMath::Max(SimulationSpeed, 0.001f);
	const float HierarchyScale = FMath::Max(GetUnityParticleAbsMaxComponent(ParticleSystem.PrefabScale), 0.01f);
	const float LocalScale = FMath::Max(GetUnityParticleAbsMaxComponent(ParticleSystem.LocalScale), 0.01f);
	switch (ParticleSystem.ScalingMode)
	{
	case 1:
		Values.SizeScale = LocalScale;
		Values.ShapeScale = LocalScale;
		break;
	case 2:
		Values.SizeScale = 1.0f;
		Values.ShapeScale = HierarchyScale;
		break;
	default:
		Values.SizeScale = HierarchyScale;
		Values.ShapeScale = HierarchyScale;
		break;
	}
	Values.bLocalSpace = ParticleSystem.SimulationSpace == 0;

	Values.SpawnRate = FMath::Max(ParticleSystem.EmissionRateOverTime.GetConstant(10.0f) * SimulationSpeed, 0.0f);
	ParticleSystem.StartLifetime.GetStartRange(5.0f, Values.LifetimeMin, Values.LifetimeMax);
	Values.LifetimeMin = FMath::Max(Values.LifetimeMin / Values.TimeScale, 0.016f);
	Values.LifetimeMax = FMath::Max(Values.LifetimeMax / Values.TimeScale, Values.LifetimeMin);

	ParticleSystem.StartSpeed.GetStartRange(0.0f, Values.SpeedMin, Values.SpeedMax);
	const float SpeedScale = 100.0f * Values.SizeScale * SimulationSpeed;
	Values.SpeedMin *= SpeedScale;
	Values.SpeedMax *= SpeedScale;

	float SizeXMin = 0.5f;
	float SizeXMax = 0.5f;
	ParticleSystem.StartSize.GetStartRange(0.5f, SizeXMin, SizeXMax);
	float SizeYMin = SizeXMin;
	float SizeYMax = SizeXMax;
	Values.bNonUniformSize = ParticleSystem.bStartSize3D;
	if (Values.bNonUniformSize)
	{
		ParticleSystem.StartSizeY.GetStartRange(SizeXMax, SizeYMin, SizeYMax);
	}
	const float SizeScale = 100.0f * Values.SizeScale;
	Values.SizeMin = FVector2f(FMath::Max(SizeXMin * SizeScale, UE_KINDA_SMALL_NUMBER), FMath::Max(SizeYMin * SizeScale, UE_KINDA_SMALL_NUMBER));
	Values.SizeMax = FVector2f(FMath::Max(SizeXMax * SizeScale, UE_KINDA_SMALL_NUMBER), FMath::Max(SizeYMax * SizeScale, UE_KINDA_SMALL_NUMBER));

	ParticleSystem.StartRotation.GetStartRange(0.0f, Values.RotationMin, Values.RotationMax);
	Values.RotationMin = FMath::RadiansToDegrees(Values.RotationMin);
	Values.RotationMax = FMath::RadiansToDegrees(Values.RotationMax);

	ParticleSystem.StartColor.GetStartRange(FLinearColor::White, Values.ColorMin, Values.ColorMax);
	Values.ColorMin = ConvertUnitySerializedColorToLinear(Context, Values.ColorMin);
	Values.ColorMax = ConvertUnitySerializedColorToLinear(Context, Values.ColorMax);

	const float TimeScaleSquared = SimulationSpeed * SimulationSpeed;
	Values.Gravity = FVector3f(0.0f, 0.0f, -ParticleSystem.GravityModifier.GetConstant(0.0f) * 981.0f * TimeScaleSquared);
	if (ParticleSystem.bForceOverLifetimeEnabled)
	{
		const FVector Force = GetUnityParticleVectorCurveConstant(ParticleSystem.ForceOverLifetime);
		const float ForceScale = 100.0f * Values.SizeScale * TimeScaleSquared;
		Values.bForceInWorldSpace = ParticleSystem.bForceOverLifetimeInWorldSpace;
		Values.Force = Values.bForceInWorldSpace
			? ConvertUnityParticleWorldVector(Force, ForceScale)
			: ConvertUnityParticleLocalVector(ParticleSystem, Force, ForceScale);
	}
	if (ParticleSystem.bVelocityOverLifetimeEnabled)
	{
		// Constant Velocity over Lifetime moves a particle exactly like an extra
		// start velocity, so it is folded into spawn.
		const FVector Velocity = GetUnityParticleVectorCurveConstant(ParticleSystem.VelocityOverLifetime);
		Values.bExtraVelocityInWorldSpace = ParticleSystem.bVelocityOverLifetimeInWorldSpace;
		Values.ExtraVelocity = Values.bExtraVelocityInWorldSpace
			? ConvertUnityParticleWorldVector(Velocity, SpeedScale)
			: ConvertUnityParticleLocalVector(ParticleSystem, Velocity, SpeedScale);
	}
	Values.RotationRate = ParticleSystem.bRotationOverLifetimeEnabled
		? FMath::RadiansToDegrees(ParticleSystem.RotationOverLifetime.Z.GetConstant(0.0f)) * SimulationSpeed
		: 0.0f;

	Values.LoopDuration = FMath::Max(ParticleSystem.LengthInSeconds / Values.TimeScale, 0.05f);
	Values.LoopDelay = FMath::Max(ParticleSystem.StartDelay.GetConstant(0.0f) / Values.TimeScale, 0.0f);

	const float ShapeExtentScale = 100.0f * Values.ShapeScale;
	Values.ShapeRadius = FMath::Max(ParticleSystem.ShapeRadius, 0.0f) * ShapeExtentScale *
		FMath::Max(FMath::Max(FMath::Abs(ParticleSystem.ShapeScale.X), FMath::Abs(ParticleSystem.ShapeScale.Y)), 0.01f);
	Values.ShapeBoxSize = FVector3f(ParticleSystem.ShapeScale.GetAbs() * ShapeExtentScale);
	return Values;
}

enum class EUnityParticleEmitterShape : uint8
{
	Point,
	Sphere,
	Hemisphere,
	Cone,
	Box,
	Rectangle,
	Circle
};

EUnityParticleEmitterShape ResolveUnityParticleEmitterShape(const FUnityParticleSystemData& ParticleSystem, bool& bOutApproximated)
{
	bOutApproximated = false;
	if (!ParticleSystem.bShapeEnabled)
	{
		return EUnityParticleEmitterShape::Point;
	}
	switch (ParticleSystem.ShapeType)
	{
	case 0:
	case 1:
		return EUnityParticleEmitterShape::Sphere;
	case 2:
	case 3:
		return EUnityParticleEmitterShape::Hemisphere;
	case 4:
	case 7:
		return EUnityParticleEmitterShape::Cone;
	case 8:
	case 9:
		// ConeVolume also spreads particles along the cone length.
		bOutApproximated = true;
		return EUnityParticleEmitterShape::Cone;
	case 5:
	case 15:
	case 16:
		return EUnityParticleEmitterShape::Box;
	case 18:
		return EUnityParticleEmitterShape::Rectangle;
	case 10:
	case 11:
		return EUnityParticleEmitterShape::Circle;
	default:
		bOutApproximated = true;
		return EUnityParticleEmitterShape::Point;
	}
}

const TCHAR* GetUnityParticleCoordinateSpaceName(bool bWorldSpace)
{
	return bWorldSpace ? TEXT("World") : TEXT("Local");
}

void AddUnityParticleSpawnShape(
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityParticleNiagaraValues& Values,
	UNiagaraNodeOutput* ParticleSpawnOutput,
	FUnityParticleEmitterBuild& Build)
{
	constexpr ENiagaraScriptUsage Spawn = ENiagaraScriptUsage::ParticleSpawnScript;
	bool bShapeApproximated = false;
	const EUnityParticleEmitterShape Shape = ResolveUnityParticleEmitterShape(ParticleSystem, bShapeApproximated);
	if (bShapeApproximated)
	{
		Build.Approximations.Add(FString::Printf(TEXT("shape type %d is emitted as a nearby supported shape"), ParticleSystem.ShapeType));
	}

	const bool bHasRadius = Values.ShapeRadius > 0.5f;
	switch (Shape)
	{
	case EUnityParticleEmitterShape::Sphere:
	case EUnityParticleEmitterShape::Hemisphere:
		if (bHasRadius)
		{
			UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Location/SphereLocation.SphereLocation"), ParticleSpawnOutput);
			Build.SetFloat(Spawn, Node, TEXT("Sphere Radius"), Values.ShapeRadius);
			if (Shape == EUnityParticleEmitterShape::Hemisphere)
			{
				Build.SetBool(Spawn, Node, TEXT("Hemisphere Z"), true);
			}
		}
		break;
	case EUnityParticleEmitterShape::Cone:
	case EUnityParticleEmitterShape::Circle:
		if (bHasRadius)
		{
			// Unity emits from the cone base, a disc in the local XY plane.
			UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Location/CylinderLocation.CylinderLocation"), ParticleSpawnOutput);
			Build.SetFloat(Spawn, Node, TEXT("Cylinder Radius"), Values.ShapeRadius);
			Build.SetFloat(Spawn, Node, TEXT("Cylinder Height"), 0.0f);
		}
		break;
	case EUnityParticleEmitterShape::Box:
	case EUnityParticleEmitterShape::Rectangle:
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Location/BoxLocation.BoxLocation"), ParticleSpawnOutput);
		FVector3f BoxSize = Values.ShapeBoxSize;
		if (Shape == EUnityParticleEmitterShape::Rectangle)
		{
			BoxSize.Z = 0.0f;
		}
		Build.SetVector(Spawn, Node, TEXT("Box Size"), BoxSize);
		break;
	}
	default:
		break;
	}

	if (FMath::IsNearlyZero(Values.SpeedMin) && FMath::IsNearlyZero(Values.SpeedMax))
	{
		return;
	}

	// Unity blends between the shape direction, a random direction and the
	// direction from the shape centre. Pick the dominant one.
	const bool bRandomDirection = ParticleSystem.bShapeEnabled && ParticleSystem.ShapeRandomDirectionAmount >= 0.5f;
	const bool bSphericalDirection = ParticleSystem.bShapeEnabled && !bRandomDirection && ParticleSystem.ShapeSphericalDirectionAmount >= 0.5f;
	if (ParticleSystem.bShapeEnabled &&
		((ParticleSystem.ShapeRandomDirectionAmount > UE_KINDA_SMALL_NUMBER && ParticleSystem.ShapeRandomDirectionAmount < 1.0f) ||
		 (ParticleSystem.ShapeSphericalDirectionAmount > UE_KINDA_SMALL_NUMBER && ParticleSystem.ShapeSphericalDirectionAmount < 1.0f)))
	{
		Build.Approximations.Add(TEXT("partial random/spherical direction amounts use the dominant direction"));
	}

	const float ConeAngle = FMath::Clamp(ParticleSystem.ShapeAngleDegrees, 0.0f, 90.0f);
	const bool bRadialFromCentre =
		bSphericalDirection ||
		(!bRandomDirection && (Shape == EUnityParticleEmitterShape::Sphere ||
			Shape == EUnityParticleEmitterShape::Hemisphere ||
			Shape == EUnityParticleEmitterShape::Circle));
	if (bRandomDirection || (Shape == EUnityParticleEmitterShape::Cone && !bHasRadius && ConeAngle > 0.01f))
	{
		// Random direction is a full sphere. A cone without a base radius emits
		// from its apex inside the half angle.
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityInCone.AddVelocityInCone"), ParticleSpawnOutput);
		Build.SetFloatRange(Spawn, Node, TEXT("Velocity Strength"), Values.SpeedMin, Values.SpeedMax);
		Build.SetVector(Spawn, Node, TEXT("Cone Axis"), FVector3f(0.0f, 0.0f, 1.0f));
		Build.SetFloat(Spawn, Node, TEXT("Cone Angle"), bRandomDirection ? 180.0f : ConeAngle);
		Build.SetEnum(Spawn, Node, TEXT("Cone Axis Coordinate Space"), GetUnityParticleCoordinateSpaceName(false));
	}
	else if (bRadialFromCentre || (Shape == EUnityParticleEmitterShape::Cone && ConeAngle > 0.01f))
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityFromPoint.AddVelocityFromPoint"), ParticleSpawnOutput);
		Build.SetFloatRange(Spawn, Node, TEXT("Velocity Strength"), Values.SpeedMin, Values.SpeedMax);
		if (!bRadialFromCentre)
		{
			// Directions through the base disc meet at the cone's virtual apex.
			const float ApexDistance = Values.ShapeRadius / FMath::Tan(FMath::DegreesToRadians(ConeAngle));
			Build.SetVector(Spawn, Node, TEXT("Origin Offset"), FVector3f(0.0f, 0.0f, -ApexDistance));
			Build.SetEnum(Spawn, Node, TEXT("Origin Offset Coordinate Space"), GetUnityParticleCoordinateSpaceName(false));
		}
	}
	else
	{
		// AddVelocity's default rotation mode follows the component, i.e. the emitter frame.
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity"), ParticleSpawnOutput);
		Build.SetVectorRange(
			Spawn,
			Node,
			TEXT("Velocity"),
			FVector3f(0.0f, 0.0f, Values.SpeedMin),
			FVector3f(0.0f, 0.0f, Values.SpeedMax));
	}
}

void AddUnityParticleTextureSheet(
	const FUnityParticleSystemData& ParticleSystem,
	UNiagaraNodeOutput* ParticleUpdateOutput,
	FUnityParticleEmitterBuild& Build)
{
	const int32 TilesX = FMath::Max(1, ParticleSystem.TextureSheetTilesX);
	const int32 TilesY = FMath::Max(1, ParticleSystem.TextureSheetTilesY);
	const int32 FrameCount = TilesX * TilesY;
	if (!ParticleSystem.bTextureSheetAnimationEnabled || FrameCount <= 1)
	{
		return;
	}

	constexpr ENiagaraScriptUsage Update = ENiagaraScriptUsage::ParticleUpdateScript;
	UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Update/SubUV/SubUVAnimation.SubUVAnimation"), ParticleUpdateOutput);
	Build.SetFloat(Update, Node, TEXT("Number Of Frames"), static_cast<float>(FrameCount));

	// Random mode keeps one frame per particle. Its default lookup index is a
	// per-particle random value over the whole sheet; a single frame is pinned
	// by a constant normalized index.
	auto UseStaticFrames = [&](int32 MinFrame, int32 MaxFrame)
	{
		MinFrame = FMath::Clamp(MinFrame, 0, FrameCount - 1);
		MaxFrame = FMath::Clamp(MaxFrame, MinFrame, FrameCount - 1);
		Build.SetEnum(Update, Node, TEXT("SubUV Animation Mode"), TEXT("Random"));
		if (MinFrame == MaxFrame)
		{
			Build.SetFloat(
				Update,
				Node,
				TEXT("Random SubUV Lookup Index"),
				(static_cast<float>(MinFrame) + 0.5f) / static_cast<float>(FrameCount));
		}
		else if (MinFrame != 0 || MaxFrame != FrameCount - 1)
		{
			Build.Approximations.Add(TEXT("a random frame from part of the texture sheet uses the whole sheet"));
		}
	};

	const bool bSingleRow = ParticleSystem.TextureSheetAnimationType == 1;
	const int32 FramesPerRun = bSingleRow ? TilesX : FrameCount;
	// Unity stores frame values either normalized or in frames, depending on version.
	auto ToFrame = [FramesPerRun](float Value)
	{
		return FMath::FloorToInt(Value <= 1.0f ? Value * FramesPerRun : Value);
	};

	const FUnityParticleFloatCurve& FrameOverTime = ParticleSystem.TextureSheetFrameOverTime;
	const bool bAnimatedOverTime = FrameOverTime.MinMaxState == 1 || FrameOverTime.MinMaxState == 2;
	if (bSingleRow && TilesX == 1)
	{
		// One frame per row: the row choice is the whole animation.
		const bool bRandomRow = ParticleSystem.TextureSheetRowMode == 1;
		const int32 Row = FMath::Clamp(ParticleSystem.TextureSheetRowIndex, 0, TilesY - 1);
		UseStaticFrames(bRandomRow ? 0 : Row, bRandomRow ? FrameCount - 1 : Row);
		return;
	}
	if (!bAnimatedOverTime)
	{
		// A constant frame-over-time shows one frame, or a random one, per particle.
		float FrameMin = 0.0f;
		float FrameMax = 0.0f;
		FrameOverTime.GetStartRange(0.0f, FrameMin, FrameMax);
		float StartMin = 0.0f;
		float StartMax = 0.0f;
		ParticleSystem.TextureSheetStartFrame.GetStartRange(0.0f, StartMin, StartMax);
		UseStaticFrames(ToFrame(FrameMin) + ToFrame(StartMin), ToFrame(FrameMax) + ToFrame(StartMax));
		return;
	}

	Build.SetEnum(Update, Node, TEXT("SubUV Animation Mode"), TEXT("Linear"));
	if (bSingleRow || ParticleSystem.TextureSheetCycles > 1)
	{
		Build.Approximations.Add(TEXT("texture sheet rows and cycles play as one pass over the whole sheet"));
	}
}

bool ConfigureNiagaraEmitterForUnityParticle(
	const FlilToonUnityPackageImportContext& Context,
	UNiagaraEmitter* Emitter,
	const FUnityParticleSystemData& ParticleSystem,
	UMaterialInterface* SpriteMaterial,
	FUnityParticleEmitterBuild& Build)
{
	if (!Emitter)
	{
		return false;
	}

	FVersionedNiagaraEmitterData* EmitterData = Emitter->GetLatestEmitterData();
	UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	UNiagaraGraph* Graph = Source ? Source->NodeGraph : nullptr;
	UNiagaraNodeOutput* EmitterUpdateOutput = FindNiagaraOutputNode(Graph, ENiagaraScriptUsage::EmitterUpdateScript);
	UNiagaraNodeOutput* ParticleSpawnOutput = FindNiagaraOutputNode(Graph, ENiagaraScriptUsage::ParticleSpawnScript);
	UNiagaraNodeOutput* ParticleUpdateOutput = FindNiagaraOutputNode(Graph, ENiagaraScriptUsage::ParticleUpdateScript);
	if (!EmitterData || !Graph || !EmitterUpdateOutput || !ParticleSpawnOutput || !ParticleUpdateOutput)
	{
		return false;
	}

	const FUnityParticleNiagaraValues Values = ComputeUnityParticleNiagaraValues(Context, ParticleSystem);
	EmitterData->SimTarget = ENiagaraSimTarget::CPUSim;
	EmitterData->bLocalSpace = Values.bLocalSpace;
	EmitterData->bDeterminism = false;
	if (ParticleSystem.SimulationSpace == 2)
	{
		Build.Approximations.Add(TEXT("custom simulation space simulates in world space"));
	}

	UNiagaraSpriteRendererProperties* SpriteRenderer = NewObject<UNiagaraSpriteRendererProperties>(Emitter, TEXT("Renderer"));
	Emitter->AddRenderer(SpriteRenderer, EmitterData->Version.VersionGuid);
	SpriteRenderer->Material = SpriteMaterial;
	SpriteRenderer->Alignment = ENiagaraSpriteAlignment::Unaligned;
	// Unity View alignment faces the camera plane; Facing faces the camera position.
	SpriteRenderer->FacingMode = ParticleSystem.RenderAlignment == 0
		? ENiagaraSpriteFacingMode::FaceCameraPlane
		: ENiagaraSpriteFacingMode::FaceCamera;
	if (ParticleSystem.RenderAlignment != 0 && ParticleSystem.RenderAlignment != 3)
	{
		Build.Approximations.Add(FString::Printf(TEXT("render alignment %d faces the camera"), ParticleSystem.RenderAlignment));
	}
	const bool bUseTextureSheet = ParticleSystem.bTextureSheetAnimationEnabled &&
		ParticleSystem.TextureSheetTilesX * ParticleSystem.TextureSheetTilesY > 1;
	SpriteRenderer->SubImageSize = bUseTextureSheet
		? FVector2D(ParticleSystem.TextureSheetTilesX, ParticleSystem.TextureSheetTilesY)
		: FVector2D(1.0, 1.0);
	SpriteRenderer->bSubImageBlend = false;

	// Emitter update: lifecycle, continuous rate and bursts.
	constexpr ENiagaraScriptUsage EmitterUpdate = ENiagaraScriptUsage::EmitterUpdateScript;
	UNiagaraNodeFunctionCall* EmitterState = Build.AddModule(TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState"), EmitterUpdateOutput);
	Build.SetEnum(EmitterUpdate, EmitterState, TEXT("Life Cycle Mode"), TEXT("Self"));
	// Infinite looping repeats Loop Duration, which also restarts the burst timeline.
	Build.SetEnum(EmitterUpdate, EmitterState, TEXT("Loop Behavior"), ParticleSystem.bLooping ? TEXT("Infinite") : TEXT("Once"));
	Build.SetFloat(EmitterUpdate, EmitterState, TEXT("Loop Duration"), Values.LoopDuration);
	if (Values.LoopDelay > 0.0f)
	{
		Build.SetBool(EmitterUpdate, EmitterState, TEXT("UseLoopDelay"), true);
		Build.SetFloat(EmitterUpdate, EmitterState, TEXT("Loop Delay"), Values.LoopDelay);
		if (ParticleSystem.bLooping)
		{
			// Unity's start delay happens once, not before every loop.
			Build.SetBool(EmitterUpdate, EmitterState, TEXT("Delay First Loop Only"), true);
		}
	}

	UNiagaraNodeFunctionCall* SpawnRate = Build.AddModule(TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate"), EmitterUpdateOutput);
	Build.SetFloat(EmitterUpdate, SpawnRate, TEXT("SpawnRate"), Values.SpawnRate);

	constexpr int32 MaxBurstModules = 16;
	int32 BurstModuleCount = 0;
	for (const FUnityParticleBurst& Burst : ParticleSystem.Bursts)
	{
		float CountMin = 0.0f;
		float CountMax = 0.0f;
		Burst.Count.GetStartRange(0.0f, CountMin, CountMax);
		const int32 Count = FMath::Max(0, FMath::RoundToInt((CountMin + CountMax) * 0.5f));
		// cycleCount 0 repeats for the whole duration.
		const int32 Cycles = Burst.CycleCount <= 0
			? FMath::Max(1, FMath::FloorToInt((ParticleSystem.LengthInSeconds - Burst.Time) / Burst.RepeatInterval) + 1)
			: Burst.CycleCount;
		for (int32 Cycle = 0; Cycle < Cycles && Count > 0; ++Cycle)
		{
			const float Time = (Burst.Time + Cycle * Burst.RepeatInterval) / Values.TimeScale;
			if (Time >= Values.LoopDuration)
			{
				break;
			}
			if (BurstModuleCount >= MaxBurstModules)
			{
				Build.Approximations.Add(FString::Printf(TEXT("bursts beyond %d spawn events are dropped"), MaxBurstModules));
				break;
			}
			UNiagaraNodeFunctionCall* BurstNode = Build.AddModule(TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous"), EmitterUpdateOutput);
			Build.SetInt(EmitterUpdate, BurstNode, TEXT("Spawn Count"), Count);
			Build.SetFloat(EmitterUpdate, BurstNode, TEXT("Spawn Time"), Time);
			if (Burst.Probability < 1.0f)
			{
				Build.SetBool(EmitterUpdate, BurstNode, TEXT("Use Spawn Probability"), true);
				Build.SetFloat(EmitterUpdate, BurstNode, TEXT("Spawn Probability"), Burst.Probability);
			}
			++BurstModuleCount;
		}
	}
	const float ExpectedParticles = Values.SpawnRate * Values.LifetimeMax;
	if (ParticleSystem.MaxParticles > 0 && ExpectedParticles > ParticleSystem.MaxParticles * 1.05f)
	{
		Build.Approximations.Add(FString::Printf(TEXT("Unity caps this system at %d particles; Niagara does not"), ParticleSystem.MaxParticles));
	}

	// Particle spawn: start values, shape and start velocity.
	constexpr ENiagaraScriptUsage Spawn = ENiagaraScriptUsage::ParticleSpawnScript;
	UNiagaraNodeFunctionCall* Initialize = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Initialization/V2/InitializeParticle.InitializeParticle"), ParticleSpawnOutput);
	Build.SetEnum(Spawn, Initialize, TEXT("Position Mode"), TEXT("Simulation Position"));
	if (FMath::IsNearlyEqual(Values.LifetimeMin, Values.LifetimeMax))
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Lifetime Mode"), TEXT("Direct Set"));
		Build.SetFloat(Spawn, Initialize, TEXT("Lifetime"), Values.LifetimeMax);
	}
	else
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Lifetime Mode"), TEXT("Random"));
		Build.SetFloat(Spawn, Initialize, TEXT("Lifetime Min"), Values.LifetimeMin);
		Build.SetFloat(Spawn, Initialize, TEXT("Lifetime Max"), Values.LifetimeMax);
	}
	if (Values.ColorMin.Equals(Values.ColorMax))
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Color Mode"), TEXT("Direct Set"));
		Build.SetColor(Spawn, Initialize, TEXT("Color"), Values.ColorMax);
	}
	else
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Color Mode"), TEXT("Random Range"));
		Build.SetColor(Spawn, Initialize, TEXT("Color Minimum"), Values.ColorMin);
		Build.SetColor(Spawn, Initialize, TEXT("Color Maximum"), Values.ColorMax);
	}
	const bool bRandomSize = !Values.SizeMin.Equals(Values.SizeMax);
	if (Values.bNonUniformSize)
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Sprite Size Mode"), bRandomSize ? TEXT("Random Non-Uniform") : TEXT("Non-Uniform"));
		if (bRandomSize)
		{
			Build.SetVector2(Spawn, Initialize, TEXT("Sprite Size Min"), Values.SizeMin);
			Build.SetVector2(Spawn, Initialize, TEXT("Sprite Size Max"), Values.SizeMax);
		}
		else
		{
			Build.SetVector2(Spawn, Initialize, TEXT("Sprite Size"), Values.SizeMax);
		}
	}
	else
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Sprite Size Mode"), bRandomSize ? TEXT("Random Uniform") : TEXT("Uniform"));
		if (bRandomSize)
		{
			Build.SetFloat(Spawn, Initialize, TEXT("Uniform Sprite Size Min"), Values.SizeMin.X);
			Build.SetFloat(Spawn, Initialize, TEXT("Uniform Sprite Size Max"), Values.SizeMax.X);
		}
		else
		{
			Build.SetFloat(Spawn, Initialize, TEXT("Uniform Sprite Size"), Values.SizeMax.X);
		}
	}
	if (FMath::IsNearlyEqual(Values.RotationMin, Values.RotationMax))
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Sprite Rotation Mode"), TEXT("Direct Angle (Degrees)"));
		Build.SetFloat(Spawn, Initialize, TEXT("Sprite Rotation Angle"), Values.RotationMax);
	}
	else
	{
		Build.SetEnum(Spawn, Initialize, TEXT("Sprite Rotation Mode"), TEXT("Random"));
		Build.SetFloat(Spawn, Initialize, TEXT("Sprite Rotation Angle Min"), Values.RotationMin);
		Build.SetFloat(Spawn, Initialize, TEXT("Sprite Rotation Angle Max"), Values.RotationMax);
	}
	Build.SetEnum(Spawn, Initialize, TEXT("Mass Mode"), TEXT("Unset / (Mass of 1)"));

	AddUnityParticleSpawnShape(ParticleSystem, Values, ParticleSpawnOutput, Build);
	if (!Values.ExtraVelocity.IsNearlyZero())
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity"), ParticleSpawnOutput);
		Build.SetVector(Spawn, Node, TEXT("Velocity"), Values.ExtraVelocity);
		if (Values.bExtraVelocityInWorldSpace)
		{
			// Without rotation the vector stays in simulation space, which is
			// world space unless the emitter simulates locally.
			Build.SetEnum(Spawn, Node, TEXT("Rotation Mode"), TEXT("None"));
			if (Values.bLocalSpace)
			{
				Build.Approximations.Add(TEXT("world-space Velocity over Lifetime in a local simulation follows the component"));
			}
		}
	}

	// Particle update: age first so normalized age drives the curves below.
	constexpr ENiagaraScriptUsage Update = ENiagaraScriptUsage::ParticleUpdateScript;
	Build.AddModule(TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState"), ParticleUpdateOutput);
	AddUnityParticleTextureSheet(ParticleSystem, ParticleUpdateOutput, Build);
	if (ParticleSystem.bSizeOverLifetimeEnabled)
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSize.ScaleSpriteSize"), ParticleUpdateOutput);
		if (ParticleSystem.bSizeOverLifetimeSeparateAxes)
		{
			Build.SetEnum(Update, Node, TEXT("Scale Sprite Size Mode"), TEXT("Non-Uniform Curve"));
			Build.bComplete &= SetUnityParticleVector2DCurveInput(
				Node,
				TEXT("Non-Uniform Curve Sprite Scale"),
				ParticleSystem.SizeOverLifetime,
				ParticleSystem.SizeOverLifetimeY,
				1.0f);
		}
		else
		{
			Build.SetEnum(Update, Node, TEXT("Scale Sprite Size Mode"), TEXT("Uniform Curve"));
			Build.bComplete &= SetUnityParticleFloatCurveInput(
				Node,
				TEXT("Uniform Curve Sprite Scale"),
				ParticleSystem.SizeOverLifetime,
				1.0f);
		}
	}
	if (!FMath::IsNearlyZero(Values.RotationRate))
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Update/Orientation/SpriteRotationRate.SpriteRotationRate"), ParticleUpdateOutput);
		Build.SetFloat(Update, Node, TEXT("Rotation Rate"), Values.RotationRate);
	}
	if (ParticleSystem.bColorOverLifetimeEnabled)
	{
		if (const FUnityParticleGradient* Gradient = ParticleSystem.ColorOverLifetime.GetLifetimeGradient())
		{
			// ScaleColor multiplies Particles.Initial.Color, so random start
			// colors survive the gradient.
			UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"), ParticleUpdateOutput);
			Build.SetEnum(
				Update,
				Node,
				TEXT("Scale Mode"),
				TEXT("RGBA Linear Color Curve"),
				TEXT("/Niagara/Enums/ENiagaraScaleColorMode.ENiagaraScaleColorMode"));
			Build.bComplete &= SetUnityParticleGradientInput(Context, Node, TEXT("Linear Color Curve"), *Gradient);
			if (ParticleSystem.ColorOverLifetime.MinMaxState == 3)
			{
				Build.Approximations.Add(TEXT("Color over Lifetime between two gradients uses the second gradient"));
			}
		}
		else
		{
			Build.Approximations.Add(TEXT("constant Color over Lifetime is not converted"));
		}
	}

	const bool bNeedsSolver =
		!Values.Gravity.IsNearlyZero() ||
		!Values.Force.IsNearlyZero() ||
		!Values.ExtraVelocity.IsNearlyZero() ||
		!FMath::IsNearlyZero(Values.SpeedMin) ||
		!FMath::IsNearlyZero(Values.SpeedMax);
	if (!Values.Gravity.IsNearlyZero())
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Update/Forces/GravityForce.GravityForce"), ParticleUpdateOutput);
		Build.SetVector(Update, Node, TEXT("Gravity"), Values.Gravity);
	}
	if (!Values.Force.IsNearlyZero())
	{
		UNiagaraNodeFunctionCall* Node = Build.AddModule(TEXT("/Niagara/Modules/Update/Forces/AccelerationForce.AccelerationForce"), ParticleUpdateOutput);
		Build.SetVector(Update, Node, TEXT("Acceleration"), Values.Force);
		Build.SetEnum(Update, Node, TEXT("Coordinate Space"), GetUnityParticleCoordinateSpaceName(Values.bForceInWorldSpace));
	}
	if (bNeedsSolver)
	{
		Build.AddModule(TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity"), ParticleUpdateOutput);
	}

	// Fixed bounds keep the preview stable; size them from the furthest reach.
	const float MaxSpeed = FMath::Max(FMath::Abs(Values.SpeedMin), FMath::Abs(Values.SpeedMax)) + Values.ExtraVelocity.Length();
	const float SizeOverLifetimeScale = ParticleSystem.bSizeOverLifetimeEnabled
		? FMath::Max(ParticleSystem.SizeOverLifetime.GetMaximum(1.0f), 0.01f)
		: 1.0f;
	const float MaxSpriteSize = FMath::Max(Values.SizeMax.X, Values.SizeMax.Y) * SizeOverLifetimeScale;
	const float AccelerationTravel = 0.5f * (Values.Gravity + Values.Force).Length() * Values.LifetimeMax * Values.LifetimeMax;
	const float ShapeExtent = FMath::Max(Values.ShapeRadius, Values.ShapeBoxSize.GetMax() * 0.5f);
	const float BoundsRadius = FMath::Max(
		100.0f,
		ShapeExtent + MaxSpriteSize + MaxSpeed * Values.LifetimeMax + AccelerationTravel + 100.0f);
	EmitterData->CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Fixed;
	EmitterData->FixedBounds = FBox(FVector(-BoundsRadius), FVector(BoundsRadius));

	Graph->NotifyGraphChanged();
	EmitterData->InterpolatedSpawnMode = ENiagaraInterpolatedSpawnMode::Interpolation;
	EmitterData->SpawnScriptProps.Script->SetUsage(ENiagaraScriptUsage::ParticleSpawnScriptInterpolated);
	UE_LOG(
		LoglilToonUnityPackageImporter,
		Display,
		TEXT("Unity ParticleSystem Niagara values '%s': spawnRate=%.3f bursts=%d lifetime=(%.3f, %.3f) speed=(%.3f, %.3f) size=(%.3f, %.3f) gravity=%.3f shapeType=%d shapeRadius=%.3f localSpace=%d loop=%d duration=%.3f modules=[%s]."),
		*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath),
		Values.SpawnRate,
		BurstModuleCount,
		Values.LifetimeMin,
		Values.LifetimeMax,
		Values.SpeedMin,
		Values.SpeedMax,
		Values.SizeMin.X,
		Values.SizeMax.X,
		Values.Gravity.Z,
		ParticleSystem.bShapeEnabled ? ParticleSystem.ShapeType : -1,
		Values.ShapeRadius,
		Values.bLocalSpace ? 1 : 0,
		ParticleSystem.bLooping ? 1 : 0,
		Values.LoopDuration,
		*FString::Join(Build.Modules, TEXT(", ")));
	return Build.bComplete;
}

/** Writes one stack input; returns an empty string on success or the reason it failed. */
FString ApplyUnityParticleStackInputWrite(
	UNiagaraSystem* System,
	FName EmitterName,
	const FUnityParticleStackInputWrite& Write,
	FNiagaraExternalEditContext& EditContext)
{
	FNiagaraExt_StackItemReference Reference(
		System,
		EmitterName,
		FName(*StaticEnum<ENiagaraScriptUsage>()->GetNameStringByValue(static_cast<int64>(Write.ScriptUsage))),
		Write.ModuleName);
	Reference.InputNameStack = Write.InputPath;

	TArray<FString> PathNames;
	for (const FName& Name : Write.InputPath)
	{
		PathNames.Add(Name.ToString());
	}
	const FString Label = FString::Printf(TEXT("%s.%s"), *Write.ModuleName.ToString(), *FString::Join(PathNames, TEXT(".")));

	if (!Write.EnumDisplayName.IsEmpty())
	{
		FNiagaraExt_StackInputTopology Topology;
		UNiagaraExternalEditUtilities::GetStackInputTopology(Reference, Topology, EditContext);
		const UEnum* Enum = Topology.Type.GetEnum();
		const bool bIntegerSwitch = !Enum && Write.EnumAssetPath;
		if (bIntegerSwitch)
		{
			Enum = LoadObject<UEnum>(nullptr, Write.EnumAssetPath);
		}
		int32 EnumIndex = INDEX_NONE;
		TArray<FString> Options;
		for (int32 Index = 0; Enum && Index < Enum->NumEnums() - 1; ++Index)
		{
			const FString DisplayName = Enum->GetDisplayNameTextByIndex(Index).ToString();
			Options.Add(DisplayName);
			if (EnumIndex == INDEX_NONE &&
				(DisplayName.Equals(Write.EnumDisplayName, ESearchCase::IgnoreCase) ||
				 Enum->GetNameStringByIndex(Index).Equals(Write.EnumDisplayName, ESearchCase::IgnoreCase)))
			{
				EnumIndex = Index;
			}
		}
		if (!EditContext.HasErrors() && EnumIndex == INDEX_NONE)
		{
			return FString::Printf(
				TEXT("%s has no option '%s' (options: %s)"),
				*Label,
				*Write.EnumDisplayName,
				*FString::Join(Options, TEXT(", ")));
		}
		if (!EditContext.HasErrors())
		{
			FNiagaraExt_StackInputValue EnumValue;
			if (bIntegerSwitch)
			{
				EnumValue.InitializeAs<FNiagaraInt32>().Value = static_cast<int32>(Enum->GetValueByIndex(EnumIndex));
			}
			else
			{
				FNiagaraExt_StackInputData_Enum& EnumData = EnumValue.InitializeAs<FNiagaraExt_StackInputData_Enum>();
				EnumData.Enum = const_cast<UEnum*>(Enum);
				EnumData.EnumName = Enum->GetNameByIndex(EnumIndex);
			}
			UNiagaraExternalEditUtilities::SetStackInputData(Reference, EnumValue, EditContext);
		}
	}
	else
	{
		UNiagaraExternalEditUtilities::SetStackInputData(Reference, Write.Value, EditContext);
	}

	if (!EditContext.HasErrors())
	{
		return FString();
	}
	TArray<FString> Messages;
	for (const FText& Error : EditContext.Errors)
	{
		Messages.Add(Error.ToString());
	}
	EditContext.Errors.Reset();
	return FString::Printf(TEXT("%s: %s"), *Label, *FString::Join(Messages, TEXT(" ")));
}

/** Visible inputs of a module, used to explain a failed write. */
FString DescribeUnityParticleStackModuleInputs(
	UNiagaraSystem* System,
	FName EmitterName,
	const FUnityParticleStackInputWrite& Write)
{
	FNiagaraExternalEditContext EditContext(System);
	FNiagaraExt_StackItemReference Reference(
		System,
		EmitterName,
		FName(*StaticEnum<ENiagaraScriptUsage>()->GetNameStringByValue(static_cast<int64>(Write.ScriptUsage))),
		Write.ModuleName);
	FNiagaraExt_ModuleTopology Topology;
	UNiagaraExternalEditUtilities::GetModuleTopology(Reference, Topology, EditContext);
	TArray<FString> Inputs;
	for (const FNiagaraExt_StackInputTopology& Input : Topology.Inputs)
	{
		if (Input.bIsVisible)
		{
			Inputs.Add(FString::Printf(TEXT("%s:%s"), *Input.Name.ToString(), *Input.Type.GetName()));
		}
	}
	return FString::Join(Inputs, TEXT(", "));
}

/**
 * Applies the recorded stack writes; returns one message per write that
 * failed. A stack only re-evaluates which inputs a static switch hides when it
 * is rebuilt, so writes refused in one pass are retried with a fresh stack
 * while earlier passes keep making progress.
 */
TArray<FString> ApplyUnityParticleStackInputWrites(
	UNiagaraSystem* System,
	FName EmitterName,
	const TArray<FUnityParticleStackInputWrite>& Writes)
{
	TArray<int32> Pending;
	for (int32 Index = 0; Index < Writes.Num(); ++Index)
	{
		Pending.Add(Index);
	}

	TMap<int32, FString> Failures;
	constexpr int32 MaxPasses = 4;
	for (int32 Pass = 0; Pass < MaxPasses && Pending.Num() > 0; ++Pass)
	{
		FNiagaraExternalEditContext EditContext(System);
		TArray<int32> Retry;
		for (const int32 Index : Pending)
		{
			const FString Failure = ApplyUnityParticleStackInputWrite(System, EmitterName, Writes[Index], EditContext);
			if (Failure.IsEmpty())
			{
				Failures.Remove(Index);
			}
			else
			{
				Failures.Add(Index, Failure);
				Retry.Add(Index);
			}
		}
		if (Retry.Num() == Pending.Num())
		{
			break;
		}
		Pending = MoveTemp(Retry);
	}

	TArray<FString> Messages;
	Failures.KeySort(TLess<int32>());
	TSet<FName> DescribedModules;
	for (const TPair<int32, FString>& Failure : Failures)
	{
		const FUnityParticleStackInputWrite& Write = Writes[Failure.Key];
		FString Message = Failure.Value;
		if (!DescribedModules.Contains(Write.ModuleName))
		{
			DescribedModules.Add(Write.ModuleName);
			Message += FString::Printf(
				TEXT(" [visible inputs: %s]"),
				*DescribeUnityParticleStackModuleInputs(System, EmitterName, Write));
		}
		Messages.Add(MoveTemp(Message));
	}
	return Messages;
}

void AddUnityParticleCompileDiagnostics(
	FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem,
	UNiagaraSystem* System)
{
	System->WaitForCompilationComplete(false, false);
	FNiagaraExternalEditContext EditContext(System);
	FNiagaraExt_SystemCompileState CompileState;
	UNiagaraExternalEditUtilities::GetSystemCompileState(System, CompileState, EditContext);
	if (!CompileState.bHasErrors && !CompileState.bHasWarnings)
	{
		return;
	}

	TArray<FString> Messages;
	for (const FNiagaraExt_ScriptCompileInfo& Script : CompileState.Scripts)
	{
		for (const FNiagaraExt_CompileEvent& Event : Script.CompileEvents)
		{
			if (Event.Severity == ENiagaraExt_CompileEventSeverity::Error ||
				Event.Severity == ENiagaraExt_CompileEventSeverity::Warning)
			{
				Messages.AddUnique(FString::Printf(TEXT("%s: %s"), *Script.ScriptName.ToString(), *Event.Message));
			}
		}
	}
	AddDiagnostic(
		Context,
		CompileState.bHasErrors ? ElilToonUnityPackageDiagnosticSeverity::Warning : ElilToonUnityPackageDiagnosticSeverity::Info,
		CompileState.bHasErrors ? TEXT("UnityParticleNiagaraCompileError") : TEXT("UnityParticleNiagaraCompileWarning"),
		FString::Printf(
			TEXT("Niagara system %s for Unity ParticleSystem '%s' compiled with %s: %s"),
			*System->GetPathName(),
			*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath),
			CompileState.bHasErrors ? TEXT("errors") : TEXT("warnings"),
			*FString::Join(Messages, TEXT(" | "))),
		ParticleSystem.Source->UnityGuid,
		ParticleSystem.Source->UnityPath,
		System);
}

UNiagaraSystem* CreateNiagaraSystemForUnityParticle(
	FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem,
	UMaterialInterface* SpriteMaterial)
{
	if (!ParticleSystem.Source)
	{
		return nullptr;
	}

	const FString ParticleName = ParticleSystem.Name.IsEmpty()
		? FPaths::GetBaseFilename(ParticleSystem.Source->UnityPath)
		: ParticleSystem.Name;
	const FString ParticleLabel = ParticleSystem.ParticlePath.IsEmpty() ? ParticleName : ParticleSystem.ParticlePath;
	const FString NiagaraSubPath = MakeUnitySourceSubPath(Context, *ParticleSystem.Source, TEXT("Niagara"));
	const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, NiagaraSubPath, TEXT("NS_"), ParticleName);
	const FString AssetName = GetPackageObjectName(PackageName);
	const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *PackageName, *AssetName);
	UPackage* Package = CreatePackage(*PackageName);
	UNiagaraSystem* System = FindObject<UNiagaraSystem>(Package, *AssetName);
	if (!System && FPackageName::DoesPackageExist(PackageName))
	{
		System = LoadObject<UNiagaraSystem>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
	}
	bool bCreated = false;
	if (!System)
	{
		System = NewObject<UNiagaraSystem>(
			Package,
			*AssetName,
			RF_Public | RF_Standalone | RF_Transactional);
		bCreated = System != nullptr;
	}

	if (!System)
	{
		return nullptr;
	}

	System->Modify();
	TSet<FGuid> ExistingEmitterHandleIds;
	for (const FNiagaraEmitterHandle& EmitterHandle : System->GetEmitterHandles())
	{
		ExistingEmitterHandleIds.Add(EmitterHandle.GetId());
	}
	if (ExistingEmitterHandleIds.Num() > 0)
	{
		System->RemoveEmitterHandlesById(ExistingEmitterHandleIds);
	}
	UNiagaraSystemFactoryNew::InitializeSystem(System, true);

	const FString EmitterObjectName = MakeSafeObjectName(ParticleName + TEXT("_Emitter"));
	// Not RF_Transient: AddEmitterToSystem copies this template into the system keeping every flag except
	// Public/Standalone, and a transient copy is not saved, so the handle loads (and cooks) with a null emitter.
	UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(
		GetTransientPackage(),
		*EmitterObjectName,
		RF_Transactional);
	if (!Emitter)
	{
		return nullptr;
	}
	Emitter->SetUniqueEmitterName(EmitterObjectName);
	Emitter->bIsInheritable = false;
	// Start empty: every module below is added explicitly from standard Niagara assets.
	UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter, false);
	FUnityParticleEmitterBuild Build;
	const bool bConfigured = ConfigureNiagaraEmitterForUnityParticle(Context, Emitter, ParticleSystem, SpriteMaterial, Build);

	const FGuid EmitterHandleId = FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Emitter, Emitter->GetExposedVersion().VersionGuid);
	FName EmitterName = NAME_None;
	for (const FNiagaraEmitterHandle& EmitterHandle : System->GetEmitterHandles())
	{
		if (EmitterHandle.GetId() == EmitterHandleId)
		{
			EmitterName = EmitterHandle.GetName();
		}
	}
	TOptional<FUnityImportStepTimer> StackWriteTimer(InPlace, TEXT("Niagara.StackWrites"));
	const TArray<FString> InputFailures = ApplyUnityParticleStackInputWrites(System, EmitterName, Build.StackWrites);
	StackWriteTimer.Reset();
	if (!bConfigured || !InputFailures.IsEmpty())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("NiagaraParticleModuleCreatePartial"),
			FString::Printf(
				TEXT("Niagara system for Unity ParticleSystem '%s' was created with partial module setup%s%s"),
				*ParticleLabel,
				InputFailures.IsEmpty() ? TEXT(".") : TEXT(": "),
				*FString::Join(InputFailures, TEXT(" | "))),
			ParticleSystem.Source->UnityGuid,
			ParticleSystem.Source->UnityPath);
	}
	if (!Build.Approximations.IsEmpty())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityParticleNiagaraApproximation"),
			FString::Printf(
				TEXT("Unity ParticleSystem '%s' is approximated in Niagara: %s."),
				*ParticleLabel,
				*FString::Join(Build.Approximations, TEXT("; "))),
			ParticleSystem.Source->UnityGuid,
			ParticleSystem.Source->UnityPath);
	}

	// Unity prewarm simulates one full loop before the first frame.
	System->SetWarmupTime(ParticleSystem.bPrewarm && ParticleSystem.bLooping
		? FMath::Max(ParticleSystem.LengthInSeconds / FMath::Max(ParticleSystem.SimulationSpeed, 0.001f), 0.0f)
		: 0.0f);
	{
		FUnityImportStepTimer Timer(TEXT("Niagara.Compile"));
		System->RequestCompile(false);
		AddUnityParticleCompileDiagnostics(Context, ParticleSystem, System);
	}
	{
		FUnityImportStepTimer Timer(TEXT("Niagara.FinalizeMaterial"));
		::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(SpriteMaterial);
	}

	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(System);
	}
	Package->MarkPackageDirty();
	Context.TrackCreatedAsset(System);
	AddGeneratedAsset(
		Context,
		TEXT("NiagaraSystem"),
		ParticleSystem.Source->UnityGuid,
		ParticleSystem.Source->UnityPath,
		System);
	return System;
}

} // namespace

bool CreateNiagaraAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	if (!Context.Options.bImportUnityParticleSystems)
	{
		const FString Message = TEXT("Unity ParticleSystem conversion is disabled by import options.");
		UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("%s"), *Message);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityParticleSystemImportDisabled"),
			Message,
			FString(),
			FString());
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportSkipParticles", "Skipping Unity ParticleSystem conversion"));
	}

	if (Context.ParticleSystems.Num() == 0)
	{
		const FString Message = TEXT("No Unity ParticleSystems were parsed from prefab YAML; Niagara conversion has nothing to create.");
		UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("%s"), *Message);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityParticleSystemParseEmpty"),
			Message,
			FString(),
			FString());
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoParticles", "No Unity ParticleSystems to convert"));
	}

	int32 CreatedCount = 0;
	int32 SkippedCount = 0;
	int32 FailedCount = 0;
	const float WorkPerParticle = WorkBudget / static_cast<float>(Context.ParticleSystems.Num());
	for (int32 ParticleIndex = 0; ParticleIndex < Context.ParticleSystems.Num(); ++ParticleIndex)
	{
		const FUnityParticleSystemData& ParticleSystem = Context.ParticleSystems[ParticleIndex];
		if (!EnterProgress(
			WorkPerParticle,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportParticleItem", "Creating Niagara system {0}/{1}: {2}"),
				FText::AsNumber(ParticleIndex + 1),
				FText::AsNumber(Context.ParticleSystems.Num()),
				FText::FromString(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath))))
		{
			return false;
		}

		if (!ParticleSystem.Source)
		{
			++SkippedCount;
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityParticleSourceMissing"),
				FString::Printf(
					TEXT("Unity ParticleSystem '%s' has no source prefab entry; Niagara conversion skipped it."),
					*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath)));
			continue;
		}
		if (ParticleSystem.RenderMode != 0)
		{
			++SkippedCount;
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityParticleRenderModeUnsupported"),
				FString::Printf(
					TEXT("Unity ParticleSystem '%s' uses ParticleSystemRenderer renderMode=%d. Only Billboard renderMode=0 is converted to Niagara sprites in this importer pass."),
					*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath),
					ParticleSystem.RenderMode),
				ParticleSystem.Source->UnityGuid,
				ParticleSystem.Source->UnityPath);
			continue;
		}

		TOptional<FUnityImportStepTimer> MaterialTimer(InPlace, TEXT("Niagara.Material"));
		UMaterialInterface* SpriteMaterial = ResolveUnityParticleSpriteMaterial(Context, ParticleSystem);
		MaterialTimer.Reset();
		if (UNiagaraSystem* NiagaraSystem = CreateNiagaraSystemForUnityParticle(Context, ParticleSystem, SpriteMaterial))
		{
			const FString ParticleKey = MakeUnityParticleSystemKey(ParticleSystem);
			if (!ParticleKey.IsEmpty())
			{
				Context.NiagaraSystemsByParticleKey.Add(ParticleKey, NiagaraSystem);
			}
			++CreatedCount;
			UE_LOG(
				LoglilToonUnityPackageImporter,
				Display,
				TEXT("Created Niagara system %s from Unity ParticleSystem '%s'."),
				*NiagaraSystem->GetPathName(),
				*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath));
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Info,
				TEXT("UnityParticleNiagaraCreated"),
				FString::Printf(
					TEXT("Created Niagara system %s from Unity ParticleSystem '%s'."),
					*NiagaraSystem->GetPathName(),
					*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath)),
				ParticleSystem.Source->UnityGuid,
				ParticleSystem.Source->UnityPath,
				NiagaraSystem);

		}
		else
		{
			++FailedCount;
			UE_LOG(
				LoglilToonUnityPackageImporter,
				Warning,
				TEXT("Failed to create Niagara system from Unity ParticleSystem '%s' in %s."),
				*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath),
				*ParticleSystem.Source->UnityPath);
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityParticleNiagaraCreateFailed"),
				FString::Printf(
					TEXT("Failed to create Niagara system from Unity ParticleSystem '%s'."),
					*(ParticleSystem.ParticlePath.IsEmpty() ? ParticleSystem.Name : ParticleSystem.ParticlePath)),
				ParticleSystem.Source->UnityGuid,
				ParticleSystem.Source->UnityPath);
		}
	}

	const FString SummaryMessage = FString::Printf(
		TEXT("Unity ParticleSystem Niagara conversion summary: parsed=%d, created=%d, skipped=%d, failed=%d."),
		Context.ParticleSystems.Num(),
		CreatedCount,
		SkippedCount,
		FailedCount);
	UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("%s"), *SummaryMessage);
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnityParticleNiagaraSummary"),
		SummaryMessage,
		FString(),
		FString());
	return true;
}

}
