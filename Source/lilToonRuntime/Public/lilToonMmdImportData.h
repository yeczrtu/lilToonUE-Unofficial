#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "lilToonMmdImportData.generated.h"

UENUM(BlueprintType)
enum class ElilToonMmdDiagnosticSeverity : uint8
{
	Info = 0,
	Warning = 1,
	Error = 2,
	Critical = 3
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonMmdDiagnostic
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	ElilToonMmdDiagnosticSeverity Severity = ElilToonMmdDiagnosticSeverity::Info;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString Code;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString Message;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString SourcePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FSoftObjectPath UEAssetPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	TArray<FString> SuggestedActions;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonMmdGeneratedAsset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString Role;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString SourcePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FSoftObjectPath UEAssetPath;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonMmdMaterialSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString MaterialName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 MaterialIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString TexturePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString SphereTexturePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FSoftObjectPath lilToonMaterialPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FSoftObjectPath UEStandardMaterialPath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FSoftObjectPath MainTex;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FSoftObjectPath MatCapTex;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FLinearColor BaseColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FLinearColor OutlineColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	float OutlineWidth = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString BlendMode;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString CullMode;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString SphereMode;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	bool bUseOutline = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	bool bInvisible = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	bool bMainTextureHasAlpha = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	bool bUnsupportedSphereSubTexture = false;
};

UCLASS(BlueprintType, meta = (DisplayName = "lilToon MMD Import Report"))
class LILTOONRUNTIME_API UlilToonMmdImportReport : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString SourceFilePath;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString SourceFileHash;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString DestinationRoot;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString ModelName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	FString ModelEnglishName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	float PmxVersion = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 VertexCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 TriangleCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 TextureCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 MaterialCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 BoneCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 MorphCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 VertexMorphCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 GroupMorphCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 MaterialMorphCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 RigidBodyCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	int32 JointCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	TArray<FlilToonMmdGeneratedAsset> GeneratedAssets;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	TArray<FlilToonMmdMaterialSummary> MaterialSummaries;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	TArray<FString> UnsupportedFeatures;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon|MMD")
	TArray<FlilToonMmdDiagnostic> Diagnostics;
};
