#pragma once

#include "UnityPackageImportContext.h"
#include "lilToonMaterialDefinition.h"

#include <initializer_list>

class UTexture2D;
class UTextureCube;
struct FUnitylilToonShader;
struct FUnitylilToonVariant;

namespace UE::lilToon::UnityMaterial::Private
{
/** The lilToon 2.3.4 shader a material names: by GUID, or by the declared name of a bundled copy. */
const FUnitylilToonShader* FindKnownUnitylilToonShader(const FUnityMaterialData& Material);
/** What the material's lilToon shader draws (lts.shader for a material built without a shader). */
const FUnitylilToonVariant& GetUnitylilToonVariant(const FUnityMaterialData& Material);
/**
 * Resolves the lilToon shader a material renders with and applies what Unity does before it draws:
 * lilToon 2.3.4's import-time migration and Multi setup, then each declared property's saved value
 * or shader default, with undeclared saved values dropped. Runs once per material.
 */
void PrepareUnitylilToonMaterial(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material);
bool HasUnityShaderKeyword(const FUnityMaterialData& Material, const TCHAR* Keyword);
/** The shader itself is lilToon: a known GUID or file name, a lilToon path or declaration, or a .lilcontainer. */
bool HasUnitylilToonShaderIdentity(const FUnityMaterialData& Material);
/** Saved properties score as lilToon's and include one only lilToon declares. */
bool HasUnitylilToonPropertySet(const FUnityMaterialData& Material);
bool HasUnitylilToonPropertySet(
	TFunctionRef<bool(const TCHAR*)> HasFloat,
	TFunctionRef<bool(const TCHAR*)> HasColor,
	TFunctionRef<bool(const TCHAR*)> HasTexture);
int32 GetUnityDefaultRenderQueueForBlendMode(ElilToonBlendMode BlendMode);

bool HasUnityMaterialTextureRefNoMark(const FUnityMaterialData& Material, const FString& Key);

UTexture2D* FindImportedTextureByGuid(const FlilToonUnityPackageImportContext& Context, const FString& Guid);

UTexture2D* ResolveTexture(const FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material, const FString& Key);

FLinearColor ResolveST(const FUnityMaterialData& Material, const FString& Key);

float ResolveFloat(FUnityMaterialData& Material, const FString& Key, float DefaultValue);

FLinearColor ResolveColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue);

FLinearColor ResolveMaterialColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue);

UTexture2D* ResolveTextureAndMark(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material, const FString& Key);

UTextureCube* ResolveTextureCubeAndMark(
	const FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	const FString& Key);

void MarkUnityPropertiesUsed(FUnityMaterialData& Material, std::initializer_list<const TCHAR*> Keys);

void MarkDeferredlilToonProperties(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	std::initializer_list<const TCHAR*> Keys,
	const TCHAR* Reason);

void MarkUnityGradientPropertiesUsed(
	FUnityMaterialData& Material,
	const TCHAR* ColorPrefix,
	const TCHAR* AlphaPrefix,
	const TCHAR* ColorCountKey,
	const TCHAR* AlphaCountKey);

bool ResolveFeatureToggleWithTextureFallback(
	FUnityMaterialData& Material,
	const FString& UseKey,
	bool bDefaultValue,
	std::initializer_list<const TCHAR*> TextureKeys);

bool ResolvelilToonBool(FUnityMaterialData& Material, const FString& Key, bool bDefaultValue);

UTexture2D* ResolveFurNoiseMask(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material);

bool HasUnityRgbAlphaBlendState(FUnityMaterialData& Material);

ElilToonBlendMode ResolveUnitylilToonBlendMode(const FUnityMaterialData& Material);

ElilToonTransparentPassMode ResolveUnitylilToonTransparentPassMode(const FUnityMaterialData& Material, ElilToonBlendMode BlendMode);

FLinearColor ResolveUnityDistanceFade(
	FUnityMaterialData& Material,
	const FString& Key,
	const FLinearColor& DefaultValueCm);

ElilToonCullMode ConvertUnityCullMode(float Cull);

ElilToonZTest ResolveUnityZTest(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	const TCHAR* Property,
	float DefaultValue);

ElilToonBlendOperation ConvertBlendOperation(float Value);

ElilToonRenderBlendFactor ConvertRenderBlendFactor(float Value);

ElilToonRenderBlendOperation ConvertRenderBlendOperation(float Value);

ElilToonStencilCompare ConvertStencilCompare(float Value);

ElilToonStencilOperation ConvertStencilOperation(float Value);

ElilToonLayerAlphaMode ConvertLayerAlphaMode(float Value);

ElilToonUVMode ConvertUVMode(float Value, int32 MaxMode);

ElilToonOutlineVertexColorMode ConvertOutlineVertexColorMode(float Value);

ElilToonDissolveMode ConvertDissolveMode(float Value);

ElilToonDissolveShape ConvertDissolveShape(float Value);

void ApplyDissolvePackedParams(
	FUnityMaterialData& Material,
	const FString& Key,
	ElilToonDissolveMode& Mode,
	ElilToonDissolveShape& Shape,
	float& Threshold,
	float& Border);

void ApplyBlinkPackedParams(
	FUnityMaterialData& Material,
	const FString& Key,
	float& Strength,
	bool& bSequence,
	float& Speed,
	float& Offset);

ElilToonDistanceFadeMode ConvertDistanceFadeMode(float Value);

ElilToonUDIMDiscardMode ConvertUDIMDiscardMode(float Value);

ElilToonIDMaskSource ConvertIDMaskSource(float Value);

float ToUnityIDMaskSourceValue(ElilToonIDMaskSource Source);

ElilToonAudioLinkUVMode ConvertAudioLinkUVMode(float Value);

ElilToonAudioLinkVertexUVMode ConvertAudioLinkVertexUVMode(float Value);

void AddGemVisualParityDiagnostics(
	FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial,
	const FlilToonMaterialDefinition& Params);

void ApplyUnityMaterialColorPolicy(const FlilToonUnityPackageImportContext& Context, FlilToonMaterialDefinition& Params);

void ApplyUnityMultiKeywords(const FUnityMaterialData& Material, FlilToonMaterialDefinition& Params);
/**
 * Sets the surface, outline, two-pass back and fur render states from the render-state commands of
 * the passes the material's lilToon shader draws ("[_Cull]", "Off"), so each reads the property its
 * pass names. A shader without table passes keeps the property reads of the translation.
 */
void ApplyUnitylilToonPassRenderStates(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material, FlilToonMaterialDefinition& Params);
void TranslateSourceShaderContract(FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateBaseAndMainTextures(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateRenderState(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateLayeredMainTextures(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateShadow(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateMatCap(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateRimBacklightReflection(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateEmission(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateFurGemAdvanced(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateOutline(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void TranslateForwardAddBlend(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

void FinalizeUsedProperties(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params);

}
