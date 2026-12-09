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
void AddModelUnsupportedFeatureDiagnostics(const FlilToonMmdPmxModel& Model, UlilToonMmdImportReport* Report)
{
	if (Model.Header.ExtraUvCount > 0)
	{
		AddDiagnostic(
			Report,
			ElilToonMmdDiagnosticSeverity::Warning,
			TEXT("ExtraUvIgnored"),
			FString::Printf(TEXT("PMX has %d extra UV channels. v1 imports UV0 only."), Model.Header.ExtraUvCount));
		AddUnsupportedFeature(Report, TEXT("Extra UV channels beyond UV0"));
	}

	int32 SdefVertexCount = 0;
	int32 QdefVertexCount = 0;
	for (const FlilToonMmdPmxVertex& Vertex : Model.Vertices)
	{
		if (Vertex.SkinningType == ElilToonMmdPmxSkinningType::SDEF)
		{
			++SdefVertexCount;
		}
		else if (Vertex.SkinningType == ElilToonMmdPmxSkinningType::QDEF)
		{
			++QdefVertexCount;
		}
	}
	if (SdefVertexCount > 0)
	{
		AddDiagnostic(
			Report,
			ElilToonMmdDiagnosticSeverity::Warning,
			TEXT("SdefApproximated"),
			FString::Printf(TEXT("%d SDEF vertices are approximated as BDEF2 in v1."), SdefVertexCount));
		AddUnsupportedFeature(Report, TEXT("Native SDEF skinning"));
	}
	if (QdefVertexCount > 0)
	{
		AddDiagnostic(
			Report,
			ElilToonMmdDiagnosticSeverity::Warning,
			TEXT("QdefImportedAsWeights"),
			FString::Printf(TEXT("%d QDEF vertices are imported as four bone weights without quaternion dual skinning."), QdefVertexCount));
		AddUnsupportedFeature(Report, TEXT("Native QDEF skinning"));
	}
	if (Model.RigidBodyCount > 0 || Model.JointCount > 0)
	{
		AddDiagnostic(
			Report,
			ElilToonMmdDiagnosticSeverity::Warning,
			TEXT("PhysicsNotConverted"),
			FString::Printf(TEXT("PMX physics are not converted in v1. Rigid bodies: %d, joints: %d."), Model.RigidBodyCount, Model.JointCount));
		AddUnsupportedFeature(Report, TEXT("PMX rigid body and joint physics"));
	}
	for (const FlilToonMmdPmxMorph& Morph : Model.Morphs)
	{
		if (Morph.Type == ElilToonMmdPmxMorphType::Material)
		{
			AddDiagnostic(
				Report,
				ElilToonMmdDiagnosticSeverity::Warning,
				TEXT("MaterialMorphNotConverted"),
				TEXT("PMX material morphs are recorded in the report but not converted in v1."));
			AddUnsupportedFeature(Report, TEXT("PMX material morphs"));
			break;
		}
	}
	AddUnsupportedFeature(Report, TEXT("VMD animation import"));
	AddUnsupportedFeature(Report, TEXT("MMD IK controller conversion"));
	AddUnsupportedFeature(Report, TEXT("PMX toon ramp reproduction"));
}

}
