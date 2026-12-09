#include "lilToonMmdPmxImporter.h"
#include "MaterialDomain.h"
#include "UnityAssetImportUtilities.h"
#include "UnityPackagePathResolver.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMmdImportData.h"
#include "lilToonMmdPmxParser.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonSkeletalMeshActor.h"
#include "lilToonSkeletalMeshComponent.h"
#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/Blueprint.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Factories/FbxAssetImportData.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "FbxImporter.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/Package.h"

#include "lilToonMmdPmxImporterInternal.h"

using namespace lilToon::MmdImport::Private;

namespace lilToon::MmdImport::Private
{
FString MakeDuplicateSafeIndexedAssetName(const FString& Name, const FString& Prefix, int32 Index, TSet<FString>& UsedNames)
{
	const FString BaseName = MakeSafeObjectName(Name.IsEmpty() ? FString::Printf(TEXT("%s_%02d"), *Prefix, Index) : Name);
	FString Candidate = BaseName;
	if (UsedNames.Contains(Candidate))
	{
		Candidate = FString::Printf(TEXT("%s_%02d"), *BaseName, Index);
	}

	int32 Suffix = 1;
	while (UsedNames.Contains(Candidate))
	{
		Candidate = FString::Printf(TEXT("%s_%02d_%d"), *BaseName, Index, Suffix++);
	}
	UsedNames.Add(Candidate);
	return Candidate;
}

FString GetEnumName(ElilToonBlendMode BlendMode)
{
	switch (BlendMode)
	{
	case ElilToonBlendMode::Cutout:
		return TEXT("Cutout");
	case ElilToonBlendMode::Transparent:
		return TEXT("Transparent");
	default:
		return TEXT("Opaque");
	}
}

FString GetEnumName(ElilToonCullMode CullMode)
{
	switch (CullMode)
	{
	case ElilToonCullMode::Off:
		return TEXT("Off");
	case ElilToonCullMode::Front:
		return TEXT("Front");
	default:
		return TEXT("Back");
	}
}

FString GetSphereModeName(uint8 SphereMode)
{
	switch (SphereMode)
	{
	case 1:
		return TEXT("Multiply");
	case 2:
		return TEXT("Add");
	case 3:
		return TEXT("SubTexture");
	default:
		return TEXT("None");
	}
}

bool IsLikelyTransparentOverlayMaterial(const FString& MaterialName)
{
	return MaterialName.Contains(TEXT("trans"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("hyojo"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("highlight"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("hightlight"), ESearchCase::IgnoreCase);
}

bool IsMmdFaceDetailMaterial(const FString& MaterialName)
{
	return MaterialName.Contains(TEXT("mouth"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("eye"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("eyelash"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("eyeblow"), ESearchCase::IgnoreCase);
}

float GetPmxOverlayOpacityScale(const FString& MaterialName)
{
	const bool bFaceExpressionLayer =
		MaterialName.Contains(TEXT("hyojo"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("face_trans"), ESearchCase::IgnoreCase);
	if (bFaceExpressionLayer)
	{
		return 0.55f;
	}

	const bool bEyeHighlightLayer =
		MaterialName.Contains(TEXT("highlight"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("hightlight"), ESearchCase::IgnoreCase);
	if (bEyeHighlightLayer)
	{
		return 0.8f;
	}

	return 1.0f;
}

FlilToonMaterialDefinition BuildMaterialDefinition(
	const FlilToonMmdPmxMaterial& PmxMaterial,
	const TMap<int32, FlilToonMmdImportedTexture>& ImportedTextures,
	int32 MaterialIndex,
	FlilToonMmdMaterialSummary& Summary)
{
	FlilToonMaterialDefinition Params;
	// MMD has no per-pixel additional lights; keep the additive fold, not lilToon's Max.
	Params.Lighting.AdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	Params.Outline.OutlineAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	Params.Main.BaseColor = PmxMaterial.Diffuse;
	Params.Lighting.AsUnlit = 1.0f;
	Params.Lighting.DirectionalLightStrength = 0.0f;
	Params.Lighting.LightMinLimit = 1.0f;
	Params.Lighting.LightMaxLimit = 1.0f;
	Params.RenderState.CullMode = (PmxMaterial.DrawFlags & 0x01) != 0 ? ElilToonCullMode::Off : ElilToonCullMode::Back;
	if (IsMmdFaceDetailMaterial(PmxMaterial.Name))
	{
		Params.RenderState.CullMode = ElilToonCullMode::Off;
	}
	Params.RenderState.PreCullMode = Params.RenderState.CullMode;
	Params.Outline.OutlineCullMode = ElilToonCullMode::Front;

	const bool bInvisibleMaterial = IsDefaultInvisiblePmxMaterial(PmxMaterial);
	bool bMainTextureHasAlpha = false;
	bool bMainTextureHasCutoutAlpha = false;
	if (const FlilToonMmdImportedTexture* TextureInfo = ImportedTextures.Find(PmxMaterial.TextureIndex))
	{
		Params.Main.MainTex = TextureInfo->Texture;
		bMainTextureHasAlpha = TextureInfo->bHasAlpha;
		bMainTextureHasCutoutAlpha = TextureInfo->bHasCutoutAlpha;
		Summary.MainTex = FSoftObjectPath(TextureInfo->Texture);
	}

	auto ConfigureTransparentMaterial = [&Params, MaterialIndex]()
	{
		Params.RenderState.BlendMode = ElilToonBlendMode::Transparent;
		Params.RenderState.bAsOverlay = true;
		Params.RenderState.bZWrite = false;
		Params.RenderState.SrcBlend = ElilToonRenderBlendFactor::SrcAlpha;
		Params.RenderState.DstBlend = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
		Params.RenderState.SrcBlendAlpha = ElilToonRenderBlendFactor::One;
		Params.RenderState.DstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
		Params.RenderState.TransparentSortMode = ElilToonTransparentSortMode::ByMeshSection;
		Params.RenderState.TransparentSortPriority = MaterialIndex;
	};

	if (bInvisibleMaterial)
	{
		Params.Main.bInvisible = true;
		Params.Main.BaseColor.A = 0.0f;
		Params.RenderState.BlendMode = ElilToonBlendMode::Cutout;
		Params.Main.AlphaCutoff = 1.0f;
		Params.RenderState.bZWrite = false;
		Params.RenderState.ColorMask = 0;
		Params.Outline.bUseOutline = false;
		Params.Outline.OutlineWidth = 0.0f;
		Params.Lighting.bUseShadow = false;
	}
	else if (PmxMaterial.Diffuse.A < 0.99f)
	{
		ConfigureTransparentMaterial();
	}
	else if (bMainTextureHasAlpha && IsLikelyTransparentOverlayMaterial(PmxMaterial.Name))
	{
		ConfigureTransparentMaterial();
		Params.Main.BaseColor.A *= GetPmxOverlayOpacityScale(PmxMaterial.Name);
	}
	else if (bMainTextureHasAlpha || bMainTextureHasCutoutAlpha)
	{
		Params.RenderState.BlendMode = ElilToonBlendMode::Cutout;
		Params.Main.AlphaCutoff = 0.5f;
	}
	else
	{
		Params.RenderState.BlendMode = ElilToonBlendMode::Opaque;
	}

	if (!bInvisibleMaterial && (PmxMaterial.DrawFlags & 0x10) != 0 && PmxMaterial.EdgeSize > 0.0f)
	{
		Params.Outline.bUseOutline = true;
		Params.Outline.OutlineColor = PmxMaterial.EdgeColor;
		Params.Outline.OutlineWidth = FMath::Clamp(PmxMaterial.EdgeSize * 0.08f, 0.0f, 0.25f);
		// MMD blends the edge by its color alpha.
		Params.Outline.OutlineSrcBlend = ElilToonRenderBlendFactor::SrcAlpha;
		Params.Outline.OutlineDstBlend = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
	}

	if (const FlilToonMmdImportedTexture* SphereTextureInfo = ImportedTextures.Find(PmxMaterial.SphereTextureIndex))
	{
		if (PmxMaterial.SphereMode == 1 || PmxMaterial.SphereMode == 2)
		{
			Params.MatCap.bUseMatCap = true;
			Params.MatCap.MatCapTex = SphereTextureInfo->Texture;
			Params.MatCap.MatCapBlendMode = PmxMaterial.SphereMode == 1 ? ElilToonBlendOperation::Multiply : ElilToonBlendOperation::Add;
			Params.MatCap.MatCapBlend = 1.0f;
			Summary.MatCapTex = FSoftObjectPath(SphereTextureInfo->Texture);
		}
	}

	Summary.BaseColor = Params.Main.BaseColor;
	Summary.CullMode = GetEnumName(Params.RenderState.CullMode);
	Summary.BlendMode = GetEnumName(Params.RenderState.BlendMode);
	Summary.SphereMode = GetSphereModeName(PmxMaterial.SphereMode);
	Summary.bUseOutline = Params.Outline.bUseOutline;
	Summary.bInvisible = Params.Main.bInvisible;
	Summary.OutlineColor = Params.Outline.OutlineColor;
	Summary.OutlineWidth = Params.Outline.OutlineWidth;
	Summary.bMainTextureHasAlpha = bMainTextureHasAlpha;
	Summary.bUnsupportedSphereSubTexture = PmxMaterial.SphereMode == 3;

	lilToon::CompiledMaterial::NormalizeDefinition(Params);
	return Params;
}

TArray<FlilToonMmdMaterialAssets> CreatePmxMaterials(
	const FlilToonMmdPmxModel& Model,
	const TMap<int32, FlilToonMmdImportedTexture>& ImportedTextures,
	const FString& DestinationRoot,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets)
{
	TArray<FlilToonMmdMaterialAssets> MaterialAssets;
	MaterialAssets.SetNum(Model.Materials.Num());

	FString ParentError;
	UMaterial* UEStandardParent = lilToon::Editor::LoadUEStandardParentMaterial(ParentError);
	if (!UEStandardParent)
	{
		AddDiagnostic(Report, ElilToonMmdDiagnosticSeverity::Critical, TEXT("MissingUEStandardParent"), ParentError, FString());
		return {};
	}
	UMaterial* DefaultLitParent = lilToon::Editor::LoadDefaultLitParentMaterial(ParentError);
	if (!DefaultLitParent)
	{
		AddDiagnostic(Report, ElilToonMmdDiagnosticSeverity::Critical, TEXT("MissingDefaultLitParent"), ParentError, FString());
		return {};
	}

	TSet<FString> UsedMaterialAssetNames;
	for (int32 MaterialIndex = 0; MaterialIndex < Model.Materials.Num(); ++MaterialIndex)
	{
		const FlilToonMmdPmxMaterial& PmxMaterial = Model.Materials[MaterialIndex];
		const FString MaterialName = PmxMaterial.Name.IsEmpty()
			? FString::Printf(TEXT("Material_%02d"), MaterialIndex)
			: PmxMaterial.Name;
		const FString MaterialAssetName = MakeDuplicateSafeIndexedAssetName(MaterialName, TEXT("Material"), MaterialIndex, UsedMaterialAssetNames);

		FlilToonMmdMaterialSummary Summary;
		Summary.MaterialName = MaterialName;
		Summary.MaterialIndex = MaterialIndex;
		Summary.TexturePath = Model.Textures.IsValidIndex(PmxMaterial.TextureIndex) ? Model.Textures[PmxMaterial.TextureIndex] : FString();
		Summary.SphereTexturePath = Model.Textures.IsValidIndex(PmxMaterial.SphereTextureIndex) ? Model.Textures[PmxMaterial.SphereTextureIndex] : FString();

		FlilToonMaterialDefinition Params = BuildMaterialDefinition(PmxMaterial, ImportedTextures, MaterialIndex, Summary);
		if (PmxMaterial.SphereMode == 3)
		{
			AddUnsupportedFeature(Report, FString::Printf(TEXT("Material %s uses PMX sphere sub-texture mode."), *MaterialName));
		}

		const FString PackageName = MakeFixedGeneratedPackagePath(DestinationRoot, TEXT("Materials"), TEXT("MI_"), MaterialAssetName);
		bool bCreatedSource = false;
		UlilToonMaterialInstance* lilToonMaterial = LoadOrCreateAsset<UlilToonMaterialInstance>(PackageName, &bCreatedSource);
		if (bCreatedSource) lilToonMaterial->SetParentEditorOnly(DefaultLitParent);
		lilToonMaterial->SetMaterialDefinition(Params);
		lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(lilToonMaterial);
		FAssetRegistryModule::AssetCreated(lilToonMaterial);
		lilToonMaterial->GetOutermost()->MarkPackageDirty();
		AddGeneratedAsset(Report, CreatedAssets, TEXT("lilToonMaterialInstance"), MaterialName, lilToonMaterial);

		const FString UEStandardPackageName = MakeFixedGeneratedPackagePath(DestinationRoot, TEXT("Materials"), TEXT("MI_"), MaterialAssetName + TEXT("_UEStandard"));
		bool bCreatedUEStandard = false;
		UMaterialInstanceConstant* UEStandardMaterial = LoadOrCreateAsset<UMaterialInstanceConstant>(UEStandardPackageName, &bCreatedUEStandard);
		if (bCreatedUEStandard) UEStandardMaterial->SetParentEditorOnly(UEStandardParent);
		UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(UEStandardMaterial, Params);
		lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(UEStandardMaterial);
		FAssetRegistryModule::AssetCreated(UEStandardMaterial);
		UEStandardMaterial->GetOutermost()->MarkPackageDirty();
		AddGeneratedAsset(Report, CreatedAssets, TEXT("UEStandardMaterialInstance"), MaterialName, UEStandardMaterial);

		Summary.lilToonMaterialPath = FSoftObjectPath(lilToonMaterial);
		Summary.UEStandardMaterialPath = FSoftObjectPath(UEStandardMaterial);
		if (Report)
		{
			Report->MaterialSummaries.Add(MoveTemp(Summary));
		}

		MaterialAssets[MaterialIndex].lilToonMaterial = lilToonMaterial;
		MaterialAssets[MaterialIndex].UEStandardMaterial = UEStandardMaterial;
	}

	return MaterialAssets;
}

}
