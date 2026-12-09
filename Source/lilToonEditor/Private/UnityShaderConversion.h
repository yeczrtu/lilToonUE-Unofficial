#pragma once

#include "CoreMinimal.h"
#include "UnityImportReferenceTypes.h"
#include "lilToonMaterialDefinition.h"

struct FlilToonUnityPackageImportContext;
struct FUnityAnimationMorphCurveData;
struct FUnityAnimationClipData;
struct FlilToonUnityStateWrite;

enum class EUnityToonShader : uint8 { Unknown, LilToon, UTS2, Poiyomi, MToon, MToon10, Sunao, Arktoon, UnlitWF };
enum class EUnityShaderTextureRole : uint8 { Color, Mask, Normal, Ramp };

struct FUnitySourceShaderIdentity
{
	EUnityToonShader Family = EUnityToonShader::Unknown;
	FString Profile;
	FString Evidence;
};

/** One scalar/channel affine mapping; curves transform values AND slopes. */
struct FUnityMaterialPropertyMapping
{
	FString Source;
	FString Destination;
	float Scale = 1;
	float Bias = 0;
};

struct FUnityShaderTextureBinding
{
	FString Source;
	FString Destination;
	EUnityShaderTextureRole Role = EUnityShaderTextureRole::Color;
};

/** Each output channel samples an input channel, or a constant for an empty input. */
struct FUnityTextureBakeChannel
{
	FString Source;
	int32 Channel = 0;
	float Scale = 1;
	float Bias = 0;
	FString MultiplySource;
	int32 MultiplyChannel = 0;
};

struct FUnityTextureBakeRequest
{
	FString Destination;
	FUnityTextureBakeChannel Channels[4];
	bool bSRGB = false;
	bool bHDR = false;
	/** Output uses this property's UV transform; all other inputs must match. */
	FString UVSource;
	/** Source scalar controls whose values have been folded into the bake. */
	TArray<FString> Parameters;
};

struct FUnityMaterialConversionPlan
{
	FUnitySourceShaderIdentity Identity;
	FlilToonMaterialDefinition Definition;
	TArray<FUnityShaderTextureBinding> Textures;
	TArray<FUnityTextureBakeRequest> Bakes;
	TArray<FUnityMaterialPropertyMapping> Mappings;
	TSet<FString> UsedProperties;
	/** Saved properties left out because the resolved shader does not declare them. */
	TSet<FString> IgnoredProperties;
	TSet<FString> AnimatedProperties;
	TArray<FString> Warnings;
	FString RampProperty;
};

void ParseUnityShaderConversionMetadata(const FString& Source, FUnityMaterialData& Material);
FUnitySourceShaderIdentity IdentifyUnityToonShader(const FUnityMaterialData& Material);
/**
 * True when a material is converted without its shader, from its base color and texture only:
 * the shader is not a lilToon one the importer knows by GUID or path, and was found in neither
 * the package, a search directory nor a catalog.
 */
bool IsUnityMaterialShaderMissing(const FUnityMaterialData& Material);
TSharedPtr<FUnityMaterialConversionPlan> PlanUnityShaderConversion(const FUnityMaterialData& Material,
	const TSet<FString>& AnimatedProperties = {});
void PrepareUnityShaderConversions(FlilToonUnityPackageImportContext& Context);
FlilToonMaterialDefinition ExecuteUnityShaderConversion(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material);
UTexture2D* ResolveUnityShaderTexture(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material,
	const FUnityShaderTextureBinding& Binding, TArray<FString>& Warnings);
UTexture2D* BakeUnityShaderTexture(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material,
	const FUnityTextureBakeRequest& Request, TArray<FString>& Warnings);
void FitUnityShaderRamp(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material,
	FUnityMaterialConversionPlan& Plan, FlilToonMaterialDefinition& Definition);
bool ConvertUnityShaderAnimation(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	FUnityAnimationMorphCurveData& Curve, FlilToonUnityStateWrite& Write, bool& bOutExternal);

namespace UE::lilToon::ShaderConversion
{
bool SetScalar(FlilToonMaterialDefinition& Definition, const FString& Field, float Value);
bool SetColor(FlilToonMaterialDefinition& Definition, const FString& Field, FLinearColor Value);
bool SetTexture(FlilToonMaterialDefinition& Definition, const FString& Field, UTexture2D* Value);
}
