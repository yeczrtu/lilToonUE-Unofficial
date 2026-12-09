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
#include "Animation/Skeleton.h"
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
#include "Materials/MaterialExpressionConstant.h"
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
struct FlilToonMmdTextureAlphaInfo
{
	bool bHasAlpha = false;
	bool bHasCutoutAlpha = false;
	bool bHasTranslucentAlpha = false;
};

bool IsDuplicatePmxMaterialName(const FlilToonMmdPmxModel& Model, int32 MaterialIndex)
{
	if (!Model.Materials.IsValidIndex(MaterialIndex))
	{
		return false;
	}

	const FString SlotName = MakeSafeObjectName(Model.Materials[MaterialIndex].Name);
	int32 MatchCount = 0;
	for (const FlilToonMmdPmxMaterial& Material : Model.Materials)
	{
		if (MakeSafeObjectName(Material.Name) == SlotName && ++MatchCount > 1)
		{
			return true;
		}
	}
	return false;
}

FString MakePmxTextureAssetName(int32 TextureIndex, const FString& TextureSourcePath)
{
	const FString TextureBaseName = FPaths::GetBaseFilename(TextureSourcePath);
	return FString::Printf(TEXT("%02d_%s"), TextureIndex, *MakeSafeObjectName(TextureBaseName));
}

FString ResolvePmxTexturePath(const FString& SourceDirectory, const FString& TexturePath)
{
	FString NormalizedTexturePath = TexturePath;
	NormalizedTexturePath.ReplaceInline(TEXT("\\"), TEXT("/"));
	NormalizedTexturePath.TrimStartAndEndInline();
	if (NormalizedTexturePath.IsEmpty())
	{
		return FString();
	}

	FString ResolvedPath = FPaths::IsRelative(NormalizedTexturePath)
		? FPaths::Combine(SourceDirectory, NormalizedTexturePath)
		: NormalizedTexturePath;
	FPaths::NormalizeFilename(ResolvedPath);
	return ResolvedPath;
}

FString GetPmxMaterialSlotName(const FlilToonMmdPmxModel& Model, int32 MaterialIndex)
{
	if (!Model.Materials.IsValidIndex(MaterialIndex))
	{
		return FString();
	}

	const FString& MaterialName = Model.Materials[MaterialIndex].Name;
	const FString SlotName = MakeSafeObjectName(MaterialName.IsEmpty()
		? FString::Printf(TEXT("Material_%02d"), MaterialIndex)
		: MaterialName);
	return IsDuplicatePmxMaterialName(Model, MaterialIndex)
		? FString::Printf(TEXT("%s_%02d"), *SlotName, MaterialIndex)
		: SlotName;
}

TMap<FName, int32> BuildPmxMaterialSlotNameMap(const FlilToonMmdPmxModel& Model)
{
	TMap<FName, int32> SlotNameToMaterialIndex;
	for (int32 MaterialIndex = 0; MaterialIndex < Model.Materials.Num(); ++MaterialIndex)
	{
		const FString SlotName = GetPmxMaterialSlotName(Model, MaterialIndex);
		if (!SlotName.IsEmpty())
		{
			SlotNameToMaterialIndex.Add(FName(*SlotName), MaterialIndex);
		}
	}
	return SlotNameToMaterialIndex;
}

int32 ResolvePmxMaterialIndexFromSlotName(
	FName SlotName,
	const TMap<FName, int32>& SlotNameToMaterialIndex)
{
	if (SlotName.IsNone())
	{
		return INDEX_NONE;
	}

	if (const int32* ExactMatch = SlotNameToMaterialIndex.Find(SlotName))
	{
		return *ExactMatch;
	}

	const FString SafeSlotName = MakeSafeObjectName(SlotName.ToString());
	if (const int32* SafeMatch = SlotNameToMaterialIndex.Find(FName(*SafeSlotName)))
	{
		return *SafeMatch;
	}

	return INDEX_NONE;
}

int32 ResolvePmxMaterialIndexFromFbxSectionSlotName(FName SlotName, const FlilToonMmdPmxModel& Model)
{
	if (SlotName.IsNone())
	{
		return INDEX_NONE;
	}

	FString SlotNameString = SlotName.ToString();
	const FString IndexedPrefix = TEXT("MMDMat_");
	if (SlotNameString.StartsWith(IndexedPrefix))
	{
		const int32 IndexStart = IndexedPrefix.Len();
		const int32 IndexEnd = SlotNameString.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, IndexStart);
		if (IndexEnd > IndexStart)
		{
			const FString IndexText = SlotNameString.Mid(IndexStart, IndexEnd - IndexStart);
			if (IndexText.IsNumeric())
			{
				const int32 MaterialIndex = FCString::Atoi(*IndexText);
				return Model.Materials.IsValidIndex(MaterialIndex) ? MaterialIndex : INDEX_NONE;
			}
		}
	}

	int32 SeparatorIndex = INDEX_NONE;
	if (!SlotNameString.FindLastChar(TEXT('_'), SeparatorIndex) || SeparatorIndex == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	const FString IndexText = SlotNameString.Mid(SeparatorIndex + 1);
	if (IndexText.IsEmpty() || !IndexText.IsNumeric())
	{
		return INDEX_NONE;
	}

	const int32 MaterialIndex = FCString::Atoi(*IndexText);
	return Model.Materials.IsValidIndex(MaterialIndex) ? MaterialIndex : INDEX_NONE;
}

int32 ResolvePmxMaterialIndexForSkeletalSlot(
	const FSkeletalMaterial& SkeletalMaterial,
	int32 SlotIndex,
	const FlilToonMmdPmxModel& Model,
	const TMap<FName, int32>& SlotNameToMaterialIndex,
	const TArray<FlilToonMmdMaterialAssets>& MaterialAssets)
{
	if (const int32 MaterialIndex = ResolvePmxMaterialIndexFromSlotName(SkeletalMaterial.ImportedMaterialSlotName, SlotNameToMaterialIndex);
		MaterialAssets.IsValidIndex(MaterialIndex))
	{
		return MaterialIndex;
	}

	if (const int32 MaterialIndex = ResolvePmxMaterialIndexFromSlotName(SkeletalMaterial.MaterialSlotName, SlotNameToMaterialIndex);
		MaterialAssets.IsValidIndex(MaterialIndex))
	{
		return MaterialIndex;
	}

	if (const int32 MaterialIndex = ResolvePmxMaterialIndexFromFbxSectionSlotName(SkeletalMaterial.ImportedMaterialSlotName, Model);
		MaterialAssets.IsValidIndex(MaterialIndex))
	{
		return MaterialIndex;
	}

	if (const int32 MaterialIndex = ResolvePmxMaterialIndexFromFbxSectionSlotName(SkeletalMaterial.MaterialSlotName, Model);
		MaterialAssets.IsValidIndex(MaterialIndex))
	{
		return MaterialIndex;
	}

	return Model.Materials.IsValidIndex(SlotIndex) && MaterialAssets.IsValidIndex(SlotIndex)
		? SlotIndex
		: INDEX_NONE;
}

FlilToonMmdTextureAlphaInfo AnalyzeTextureFileAlpha(const FString& TextureFile)
{
	FlilToonMmdTextureAlphaInfo Result;
	FImage Image;
	if (!FImageUtils::LoadImage(*TextureFile, Image))
	{
		return Result;
	}

	if (!ERawImageFormat::HasAlphaChannel(Image.Format))
	{
		return Result;
	}

	constexpr float OpaqueAlphaThreshold = 254.5f / 255.0f;
	constexpr float TransparentAlphaThreshold = 0.5f / 255.0f;
	constexpr float CutoutAlphaThreshold = 0.5f;
	for (int32 Y = 0; Y < Image.SizeY; ++Y)
	{
		for (int32 X = 0; X < Image.SizeX; ++X)
		{
			const float Alpha = Image.GetOnePixelLinear(X, Y).A;
			if (Alpha < OpaqueAlphaThreshold)
			{
				Result.bHasAlpha = true;
			}
			if (Alpha < CutoutAlphaThreshold)
			{
				Result.bHasCutoutAlpha = true;
			}
			if (Alpha > TransparentAlphaThreshold && Alpha < OpaqueAlphaThreshold)
			{
				Result.bHasTranslucentAlpha = true;
			}
			if (Result.bHasAlpha && Result.bHasCutoutAlpha && Result.bHasTranslucentAlpha)
			{
				return Result;
			}
		}
	}
	return Result;
}

void ConfigureImportedSkeletalMeshBuildSettings(USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh)
	{
		return;
	}

	FSkeletalMeshLODInfo* LODInfo = SkeletalMesh->GetLODInfo(0);
	if (!LODInfo)
	{
		return;
	}

	if (LODInfo->BuildSettings.bUseFullPrecisionUVs)
	{
		return;
	}

	SkeletalMesh->Modify();
	LODInfo->BuildSettings.bUseFullPrecisionUVs = true;
	SkeletalMesh->InvalidateDeriveDataCacheGUID();
	SkeletalMesh->Build();
	SkeletalMesh->MarkPackageDirty();
}

UlilToonMmdImportReport* CreateImportReportAsset(
	const FString& DestinationRoot,
	const FString& SourceFilename,
	const FlilToonMmdPmxModel& Model,
	TArray<UObject*>& CreatedAssets)
{
	const FString BaseName = FPaths::GetBaseFilename(SourceFilename);
	const FString PackageName = MakeFixedGeneratedPackagePath(DestinationRoot, TEXT("Import"), TEXT("DA_"), BaseName + TEXT("_MmdImportReport"));
	UlilToonMmdImportReport* Report = LoadOrCreateAsset<UlilToonMmdImportReport>(PackageName);
	if (!Report)
	{
		return nullptr;
	}

	Report->SourceFilePath = SourceFilename;
	const FMD5Hash SourceHash = FMD5Hash::HashFile(*SourceFilename);
	Report->SourceFileHash = SourceHash.IsValid() ? BytesToHex(SourceHash.GetBytes(), SourceHash.GetSize()) : FString();
	Report->DestinationRoot = DestinationRoot;
	Report->ModelName = Model.ModelName;
	Report->ModelEnglishName = Model.EnglishModelName;
	Report->PmxVersion = Model.Header.Version;
	Report->VertexCount = Model.Vertices.Num();
	Report->TriangleCount = Model.GetTriangleCount();
	Report->TextureCount = Model.Textures.Num();
	Report->MaterialCount = Model.Materials.Num();
	Report->BoneCount = Model.Bones.Num();
	Report->MorphCount = Model.Morphs.Num();
	Report->VertexMorphCount = 0;
	Report->GroupMorphCount = 0;
	Report->MaterialMorphCount = 0;
	Report->RigidBodyCount = Model.RigidBodyCount;
	Report->JointCount = Model.JointCount;
	Report->GeneratedAssets.Reset();
	Report->MaterialSummaries.Reset();
	Report->UnsupportedFeatures.Reset();
	Report->Diagnostics.Reset();

	for (const FlilToonMmdPmxMorph& Morph : Model.Morphs)
	{
		if (Morph.Type == ElilToonMmdPmxMorphType::Vertex)
		{
			++Report->VertexMorphCount;
		}
		else if (Morph.Type == ElilToonMmdPmxMorphType::Group)
		{
			++Report->GroupMorphCount;
		}
		else if (Morph.Type == ElilToonMmdPmxMorphType::Material)
		{
			++Report->MaterialMorphCount;
		}
	}

	FAssetRegistryModule::AssetCreated(Report);
	Report->GetOutermost()->MarkPackageDirty();
	AddGeneratedAsset(Report, CreatedAssets, TEXT("ImportReport"), SourceFilename, Report);
	return Report;
}

TMap<int32, FlilToonMmdImportedTexture> ImportPmxTextures(
	const FlilToonMmdPmxModel& Model,
	const FString& SourceFilename,
	const FString& DestinationRoot,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets)
{
	TMap<int32, FlilToonMmdImportedTexture> ImportedTextures;
	const FString SourceDirectory = FPaths::GetPath(SourceFilename);
	FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));

	for (int32 TextureIndex = 0; TextureIndex < Model.Textures.Num(); ++TextureIndex)
	{
		const FString TextureSourcePath = ResolvePmxTexturePath(SourceDirectory, Model.Textures[TextureIndex]);
		if (TextureSourcePath.IsEmpty())
		{
			continue;
		}

		if (!FPaths::FileExists(TextureSourcePath))
		{
			AddDiagnostic(
				Report,
				ElilToonMmdDiagnosticSeverity::Warning,
				TEXT("MissingTexture"),
				FString::Printf(TEXT("PMX texture does not exist: %s"), *Model.Textures[TextureIndex]),
				TextureSourcePath);
			continue;
		}

		UAssetImportTask* Task = NewObject<UAssetImportTask>();
		Task->Filename = TextureSourcePath;
		Task->DestinationPath = DestinationRoot / TEXT("Textures");
		Task->DestinationName = MakeSafeObjectName(TEXT("T_") + MakePmxTextureAssetName(TextureIndex, TextureSourcePath));
		Task->bAutomated = true;
		Task->bReplaceExisting = true;
		Task->bReplaceExistingSettings = false;
		Task->bSave = false;

		TArray<UAssetImportTask*> Tasks;
		Tasks.Add(Task);
		AssetToolsModule.Get().ImportAssetTasks(Tasks);

		for (UObject* Object : Task->GetObjects())
		{
			UTexture2D* Texture = Cast<UTexture2D>(Object);
			if (!Texture)
			{
				continue;
			}

			ClearGeneratedAssetImportSourceFiles(Texture);
			Texture->SRGB = true;
			Texture->CompressionSettings = TC_Default;
			Texture->MipGenSettings = TMGS_NoMipmaps;
			Texture->AddressX = TA_Wrap;
			Texture->AddressY = TA_Wrap;
			Texture->Filter = TF_Bilinear;
			Texture->PostEditChange();
			Texture->UpdateResource();
			Texture->MarkPackageDirty();

			FlilToonMmdImportedTexture& ImportedTexture = ImportedTextures.FindOrAdd(TextureIndex);
			ImportedTexture.Texture = Texture;
			ImportedTexture.SourcePath = TextureSourcePath;
			const FlilToonMmdTextureAlphaInfo AlphaInfo = AnalyzeTextureFileAlpha(TextureSourcePath);
			ImportedTexture.bHasAlpha = AlphaInfo.bHasAlpha;
			ImportedTexture.bHasCutoutAlpha = AlphaInfo.bHasCutoutAlpha;
			ImportedTexture.bHasTranslucentAlpha = AlphaInfo.bHasTranslucentAlpha;

			AddGeneratedAsset(Report, CreatedAssets, TEXT("Texture"), TextureSourcePath, Texture);
			break;
		}
	}

	return ImportedTextures;
}

USkeletalMesh* ImportTemporaryFbxAsSkeletalMesh(
	const FString& FbxFilename,
	const FString& SourceFilename,
	const FString& DestinationRoot,
	const FString& AssetBaseName,
	const FlilToonMmdPmxImportOptions& Options,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets)
{
	UFbxImportUI* ImportUI = NewObject<UFbxImportUI>();
	ImportUI->bAutomatedImportShouldDetectType = false;
	ImportUI->MeshTypeToImport = FBXIT_SkeletalMesh;
	ImportUI->bImportAsSkeletal = true;
	ImportUI->bImportMesh = true;
	ImportUI->bImportAnimations = false;
	ImportUI->bImportMaterials = false;
	ImportUI->bImportTextures = false;
	ImportUI->bCreatePhysicsAsset = false;

	if (ImportUI->SkeletalMeshImportData)
	{
		ImportUI->SkeletalMeshImportData->NormalImportMethod = EFBXNormalImportMethod::FBXNIM_ImportNormals;
		ImportUI->SkeletalMeshImportData->NormalGenerationMethod = EFBXNormalGenerationMethod::MikkTSpace;
		ImportUI->SkeletalMeshImportData->VertexColorImportOption = EVertexColorImportOption::Replace;
		ImportUI->SkeletalMeshImportData->bPreserveSmoothingGroups = true;
		ImportUI->SkeletalMeshImportData->bKeepSectionsSeparate = true;
		ImportUI->SkeletalMeshImportData->bImportMeshesInBoneHierarchy = true;
		ImportUI->SkeletalMeshImportData->bImportVertexAttributes = true;
		ImportUI->SkeletalMeshImportData->bImportMorphTargets = Options.bImportMorphTargets;
		ImportUI->SkeletalMeshImportData->bConvertScene = false;
		ImportUI->SkeletalMeshImportData->bForceFrontXAxis = false;
		ImportUI->SkeletalMeshImportData->bConvertSceneUnit = false;
		ImportUI->SkeletalMeshImportData->ImportTranslation = FVector::ZeroVector;
		ImportUI->SkeletalMeshImportData->ImportRotation = FRotator::ZeroRotator;
		ImportUI->SkeletalMeshImportData->ImportUniformScale = 1.0f;
	}

	UAssetImportTask* Task = NewObject<UAssetImportTask>();
	Task->Filename = FbxFilename;
	Task->DestinationPath = DestinationRoot / TEXT("Meshes");
	Task->DestinationName = MakeSafeObjectName(TEXT("SK_") + AssetBaseName);
	Task->bAutomated = true;
	Task->bReplaceExisting = true;
	Task->bReplaceExistingSettings = false;
	Task->bSave = false;
	Task->Options = ImportUI;

	FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
	TArray<UAssetImportTask*> Tasks;
	Tasks.Add(Task);
	AssetToolsModule.Get().ImportAssetTasks(Tasks);

	for (UObject* Object : Task->GetObjects())
	{
		USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Object);
		if (!SkeletalMesh)
		{
			continue;
		}

		ClearGeneratedAssetImportSourceFiles(SkeletalMesh);
		ConfigureImportedSkeletalMeshBuildSettings(SkeletalMesh);
		RegisterImportedMorphTargetCurves(SkeletalMesh);
		AddGeneratedAsset(Report, CreatedAssets, TEXT("Skeleton"), SourceFilename, SkeletalMesh->GetSkeleton());
		AddGeneratedAsset(Report, CreatedAssets, TEXT("SkeletalMesh"), SourceFilename, SkeletalMesh);
		return SkeletalMesh;
	}

	AddDiagnostic(
		Report,
		ElilToonMmdDiagnosticSeverity::Critical,
		TEXT("SkeletalMeshImportFailed"),
		TEXT("Temporary FBX import did not produce a SkeletalMesh."),
		FbxFilename);
	return nullptr;
}

void AssignMaterialsToSkeletalMesh(
	USkeletalMesh* SkeletalMesh,
	const FlilToonMmdPmxModel& Model,
	const TArray<FlilToonMmdMaterialAssets>& MaterialAssets)
{
	if (!SkeletalMesh)
	{
		return;
	}

	TArray<FSkeletalMaterial> SkeletalMaterials = SkeletalMesh->GetMaterials();
	const TMap<FName, int32> SlotNameToMaterialIndex = BuildPmxMaterialSlotNameMap(Model);
	for (int32 SlotIndex = 0; SlotIndex < SkeletalMaterials.Num(); ++SlotIndex)
	{
		const int32 MaterialIndex = ResolvePmxMaterialIndexForSkeletalSlot(
			SkeletalMaterials[SlotIndex],
			SlotIndex,
			Model,
			SlotNameToMaterialIndex,
			MaterialAssets);
		if (MaterialIndex == INDEX_NONE)
		{
			continue;
		}

		UMaterialInterface* Material = MaterialAssets[MaterialIndex].UEStandardMaterial;
		if (!Material)
		{
			continue;
		}

		const FString SlotName = GetPmxMaterialSlotName(Model, MaterialIndex);
		SkeletalMaterials[SlotIndex].MaterialInterface = Material;
		SkeletalMaterials[SlotIndex].MaterialSlotName = FName(*SlotName);
		SkeletalMaterials[SlotIndex].ImportedMaterialSlotName = SkeletalMaterials[SlotIndex].MaterialSlotName;
	}

	SkeletalMesh->Modify();
	SkeletalMesh->SetMaterials(SkeletalMaterials);
	SkeletalMesh->PostEditChange();
	SkeletalMesh->MarkPackageDirty();
}

UBlueprint* CreatePreviewBlueprint(
	const FString& SourceFilename,
	const FString& DestinationRoot,
	const FString& AssetBaseName,
	USkeletalMesh* SkeletalMesh,
	const FlilToonMmdPmxModel& Model,
	const TArray<FlilToonMmdMaterialAssets>& MaterialAssets,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets)
{
	if (!SkeletalMesh)
	{
		return nullptr;
	}

	const FString PackageName = MakeFixedGeneratedPackagePath(DestinationRoot, FString(), TEXT("BP_"), AssetBaseName);
	UBlueprint* Blueprint = Cast<UBlueprint>(StaticLoadObject(UBlueprint::StaticClass(), nullptr, *MakeAssetObjectPath(PackageName), nullptr, LOAD_NoWarn));
	const bool bCreatedBlueprint = Blueprint == nullptr;
	if (!Blueprint)
	{
		UPackage* Package = CreatePackage(*PackageName);
		Blueprint = FKismetEditorUtilities::CreateBlueprint(
			AlilToonSkeletalMeshActor::StaticClass(),
			Package,
			*GetPackageObjectName(PackageName),
			BPTYPE_Normal,
			UBlueprint::StaticClass(),
			UBlueprintGeneratedClass::StaticClass());
	}
	else
	{
		Blueprint->Modify();
	}
	if (!Blueprint)
	{
		AddDiagnostic(Report, ElilToonMmdDiagnosticSeverity::Critical, TEXT("BlueprintCreateFailed"), TEXT("Failed to create PMX preview Blueprint."), SourceFilename);
		return nullptr;
	}

	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	if (Blueprint->GeneratedClass)
	{
		AlilToonSkeletalMeshActor* CDO = Cast<AlilToonSkeletalMeshActor>(Blueprint->GeneratedClass->GetDefaultObject());
		if (CDO && CDO->GetlilToonSkeletalMeshComponent())
		{
			UlilToonSkeletalMeshComponent* Component = CDO->GetlilToonSkeletalMeshComponent();
			Component->SetSkeletalMesh(SkeletalMesh, false);
			Component->EmptyOverrideMaterials();
			Component->SetRenderPath(ElilToonRenderPath::DedicatedReference);
			Component->ShowAllMaterialSections(0);
			const TArray<FSkeletalMaterial>& SkeletalMaterials = SkeletalMesh->GetMaterials();
			const TMap<FName, int32> SlotNameToMaterialIndex = BuildPmxMaterialSlotNameMap(Model);
			for (int32 SlotIndex = 0; SlotIndex < SkeletalMaterials.Num(); ++SlotIndex)
			{
				const int32 MaterialIndex = ResolvePmxMaterialIndexForSkeletalSlot(
					SkeletalMaterials[SlotIndex],
					SlotIndex,
					Model,
					SlotNameToMaterialIndex,
					MaterialAssets);
				if (MaterialAssets.IsValidIndex(MaterialIndex) && MaterialAssets[MaterialIndex].lilToonMaterial)
				{
					Component->SetMaterial(SlotIndex, MaterialAssets[MaterialIndex].lilToonMaterial);
				}
			}

			if (const FSkeletalMeshRenderData* RenderData = SkeletalMesh->GetResourceForRendering())
			{
				if (RenderData->LODRenderData.IsValidIndex(0))
				{
					const FSkeletalMeshLODRenderData& LODRenderData = RenderData->LODRenderData[0];
					for (int32 SectionIndex = 0; SectionIndex < LODRenderData.RenderSections.Num(); ++SectionIndex)
					{
						const FSkelMeshRenderSection& Section = LODRenderData.RenderSections[SectionIndex];
						if (!SkeletalMaterials.IsValidIndex(Section.MaterialIndex))
						{
							continue;
						}

						const int32 MaterialIndex = ResolvePmxMaterialIndexForSkeletalSlot(
							SkeletalMaterials[Section.MaterialIndex],
							Section.MaterialIndex,
							Model,
							SlotNameToMaterialIndex,
							MaterialAssets);
						if (Model.Materials.IsValidIndex(MaterialIndex) && IsDefaultInvisiblePmxMaterial(Model.Materials[MaterialIndex]))
						{
							Component->ShowMaterialSection(Section.MaterialIndex, SectionIndex, false, 0);
						}
					}
				}
			}
		}
	}

	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	if (bCreatedBlueprint)
	{
		FAssetRegistryModule::AssetCreated(Blueprint);
	}
	Blueprint->GetOutermost()->MarkPackageDirty();
	AddGeneratedAsset(Report, CreatedAssets, TEXT("PreviewBlueprint"), SourceFilename, Blueprint);
	return Blueprint;
}

}
