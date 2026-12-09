#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "Engine/DataAsset.h"
#include "lilToonUnityPackageImportData.generated.h"

class UlilToonUnityPackageImportSession;

UENUM(BlueprintType)
enum class ElilToonUnityPackageDiagnosticSeverity : uint8
{
	Info = 0,
	Warning = 1,
	Error = 2,
	Critical = 3
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageDiagnostic
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	ElilToonUnityPackageDiagnosticSeverity Severity = ElilToonUnityPackageDiagnosticSeverity::Info;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString Code;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString Message;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath UEAssetPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> SuggestedActions;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageGeneratedAsset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString Role;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath UEAssetPath;
};

/** One secondary motion asset created from a prefab and skeleton. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageSecondaryMotionSummary
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath Asset;

	/** Converter that produced PostProcessAnimBlueprint; None when conversion was off. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FName Converter;

	/** ControlRigDynamics rig converted from Asset; empty for other converters or when conversion failed. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath ControlRig;

	/** Post-process AnimBP converted from Asset (running ControlRig, or KawaiiPhysics nodes). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath PostProcessAnimBlueprint;

	/** Skeletal meshes that received PostProcessAnimBlueprint. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 AssignedMeshes = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString Skeleton;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 SourceComponents = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 Chains = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 SimulatedBones = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 Colliders = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 Links = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 UnsupportedSettings = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 SkippedComponents = 0;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageAnimatorSummary
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") FString UnityGuid;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") int64 UnityFileId = 0;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") FString UnityName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") FString ConversionKind;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") FSoftObjectPath TargetSkeleton;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FSoftObjectPath> GeneratedAssets;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FString> TargetPrefabGuids;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FString> SourceStates;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FString> DependencyClips;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FString> Unresolved;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") FString ConversionResult;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FString> BehaviorChanges;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") TArray<FString> GraphNodes;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package") bool bConversionComplete = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageMaterialSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityMaterialName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityShaderPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath UEAssetPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString BlendMode;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceUnityColorSpace;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceRenderPipeline;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString EffectiveRenderPipeline;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceRenderPipelineAssetGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bSourceLightsUseLinearIntensity = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bSourceLightsUseLinearIntensityDetected = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceRenderPipelineDetection;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bSourceUnityColorSpaceDetectedFromProjectSettings = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bProjectSettingsMissingGammaFallback = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString ColorImportPolicy;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 UnityCustomRenderQueue = -1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath MainTex;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath NormalMap;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath MatCapTex;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath AlphaMask;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString AlphaMaskMode;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float AlphaMaskScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float AlphaMaskValue = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bAlphaMaskMissing = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseMain2ndTex = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseMain3rdTex = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseMatCap = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseMatCap2nd = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseRim = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseEmission = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseOutline = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> FeatureFlags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> DisabledTextureBackedFeatures;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor BaseColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShaderBaseColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShadowColor1 = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShaderShadowColor1 = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShadowColor2 = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShaderShadowColor2 = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShadowColor3 = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor ShaderShadowColor3 = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseShadow = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float ShadowStrength = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float ShadowEnvStrength = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float ShadowBorder = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float ShadowBlur = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseBacklight = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseReflection = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseSpecular = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseAnisotropy = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseGlitter = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseRefraction = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseFur = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseGem = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUseFakeShadow = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float LightMinLimit = 0.05f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float LightMaxLimit = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float AsUnlit = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float MonochromeLighting = 0.0f;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageTextureSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityTextureName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath UEAssetPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> UsageProperties;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bClassifiedAsColor = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bClassifiedAsMask = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bClassifiedAsNormal = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bSRGB = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 CompressionSettings = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 Filter = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 AddressX = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 AddressY = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 MipGenSettings = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 MaxTextureSize = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 LODBias = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bPreserveBorder = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bScaleMipsForAlphaCoverage = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FVector4 AlphaCoverageThresholds = FVector4(0.0, 0.0, 0.0, 0.0);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bCompressionNoAlpha = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 CompressionQuality = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityTextureFormat;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUnityTextureFormatAutomatic = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceFormatBefore;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceFormatAfter;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bNormalizedAutomaticRGBA16ToBGRA8 = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUnityMetaHadSRGBTexture = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bUnityMetaSRGBTexture = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bOverrodeSRGBForMaskData = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 UnityTextureType = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 UnityAlphaSource = -1;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageAnimationSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int64 UnityFileId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString ConversionKind;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FSoftObjectPath> GeneratedAssetPaths;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath TargetSkeleton;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString ClassificationReason;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> SourceReferencePaths;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> UnresolvedBindings;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bConversionComplete = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityClipName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath UEAssetPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float SampleRate = 60.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float LengthSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bLoopTime = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 MorphCurveCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 TransformCurveCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 HumanoidCurveCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 SkippedCurveCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 UnresolvedMorphCount = 0;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageLightingSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceUnityPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceUnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bHasRenderSettings = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 AmbientMode = -1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bFog = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int32 FogMode = 3;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor FogColor = FLinearColor::Black;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float FogDensity = 0.01f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float FogStart = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float FogEnd = 300.0f;


	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor AmbientSkyColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor AmbientEquatorColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FLinearColor AmbientGroundColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float AmbientIntensity = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float ReflectionIntensity = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SkyboxMaterialGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SkyboxMaterialPath;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageRendererBindingSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString RendererLabel;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnitySourceRoot;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPrefabGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPrefabPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceModelGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceModelPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bSynthesizedFromModelPrefab = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int64 UnityRendererFileId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bSkinned = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bVisible = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath MeshPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	bool bHasUnityLocalTransform = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FVector UnityLocalPosition = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FVector4 UnityLocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FVector UnityLocalScale = FVector::OneVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> MaterialSlots;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageGuidMapping
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourceHash;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath UEAssetPath;

	/** Unity object fileID within the GUID's asset; 0 when the product has no single Unity object. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int64 UnityFileId = 0;

	/** Generated asset role, as in FlilToonUnityPackageGeneratedAsset::Role. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString Role;
};

/** How an import bound a Unity reference whose asset is not in its package. */
UENUM(BlueprintType)
enum class ElilToonUnityExternalReferenceResolution : uint8
{
	/** The asset from the earliest import that provides it, referenced directly. */
	Direct = 0,
	/** The destination of the redirector at the reference's address. */
	Redirector = 1,
	/** An asset someone placed or edited at the reference's address. */
	UserAsset = 2,
	/** A placeholder at the reference's address, replaced once an import provides the asset. */
	Stub = 3
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageExternalReference
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString UnityGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	int64 UnityFileId = 0;

	/** Texture, NormalTexture, TextureCube, lilToonMaterial or UEStandardMaterial. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString Product;

	/** Unity-side referencers, such as "Hair._MainTex" or a renderer path and slot. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> Referencers;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath AddressPath;

	/** The object this import referenced: the real asset, or the placeholder at AddressPath. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FSoftObjectPath ResolvedAsset;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	ElilToonUnityExternalReferenceResolution Resolution = ElilToonUnityExternalReferenceResolution::Stub;
};

/** Marks a placeholder the importer created at a Unity reference address. */
UCLASS()
class LILTOONRUNTIME_API UlilToonUnityReferenceStubData : public UAssetUserData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Unity Import")
	FString UnityGuid;

	UPROPERTY(VisibleAnywhere, Category = "Unity Import")
	int64 UnityFileId = 0;

	UPROPERTY(VisibleAnywhere, Category = "Unity Import")
	FString Product;

	UPROPERTY(VisibleAnywhere, Category = "Unity Import")
	FString ExpectedClass;

	UPROPERTY(VisibleAnywhere, Category = "Unity Import")
	FSoftObjectPath CreatedBySession;

	/** Content of the placeholder when it was created; a different value means someone edited it. */
	UPROPERTY(VisibleAnywhere, Category = "Unity Import")
	FString Fingerprint;

	virtual bool IsEditorOnly() const override { return true; }
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPackageRendererSettingsSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString CompositeLocation;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString RenderPipeline;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float ReferenceIlluminanceLux = 3.14f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString AntiAliasing;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float MainDirectionalLightIntensityScale = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float AdditionalLightIntensityScale = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString EnvironmentLightingPolicy;

	/** Authored input SH coefficient gain, separate from the post-evaluation per-side strengths below. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float EnvironmentSHBoost = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float EnvironmentDirectStrength = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	float EnvironmentIndirectStrength = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package", meta = (MultiLine = "true"))
	FString VisualParityNotes;
};

UCLASS(BlueprintType, meta = (DisplayName = "lilToon Unity Package Import Report"))
class LILTOONRUNTIME_API UlilToonUnityPackageImportReport : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourcePackagePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourcePackageHash;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString DestinationRoot;

	/** Original destination before the importer allocates a collision-free child folder. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString RequestedDestinationRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FDateTime ImportedAtUtc;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageGeneratedAsset> GeneratedAssets;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageDiagnostic> Diagnostics;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageMaterialSummary> MaterialSummaries;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageTextureSummary> TextureSummaries;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageAnimationSummary> AnimationSummaries;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="lilToon|Unity Package")
	TArray<FlilToonUnityPackageAnimatorSummary> AnimatorSummaries;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageSecondaryMotionSummary> SecondaryMotionSummaries;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageLightingSummary> LightingSummaries;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FlilToonUnityPackageRendererSettingsSummary RendererSettingsSummary;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageRendererBindingSummary> RendererBindingSummaries;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> UnsupportedlilToonProperties;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> DeferredlilToonProperties;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FString> MissingDependencies;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TSoftObjectPtr<UlilToonUnityPackageImportSession> Session;
};

UCLASS(BlueprintType, meta = (DisplayName = "lilToon Unity Package Import Session"))
class LILTOONRUNTIME_API UlilToonUnityPackageImportSession : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourcePackagePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString SourcePackageHash;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString DestinationRoot;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FString ImportOptionsJson;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageGuidMapping> GuidMappings;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TObjectPtr<UlilToonUnityPackageImportReport> LastReport = nullptr;

	/** Orders imports that provide the same Unity asset: the earliest one is used. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	FDateTime ImportedAtUtc;

	/** References to Unity assets that are not in this package. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon|Unity Package")
	TArray<FlilToonUnityPackageExternalReference> ExternalReferences;
};

UCLASS(BlueprintType, meta = (DisplayName = "lilToon VRC Avatar Descriptor Data"))
class LILTOONRUNTIME_API UlilToonVrcAvatarDescriptorData : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|VRChat")
	FString SourcePrefabGuid;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|VRChat")
	FString SourcePrefabPath;
};
