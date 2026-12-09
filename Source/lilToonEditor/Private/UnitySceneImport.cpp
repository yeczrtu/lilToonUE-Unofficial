#include "UnitySceneImport.h"
#include "UnityModelMaterialDefaults.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUnitySceneRootComponent.h"

#include "UnityHierarchyState.h"
#include "UnitySceneLights.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabParser.h"
#include "UnitySerializedMesh.h"
#include "UnityYamlPrimitives.h"
#include "lilToonUnityPackageImporterPrefabInternal.h"
#include "Animation/AnimInstance.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Misc/Paths.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

namespace UE::lilToon::UnityPackage::Private
{
FTransform ConvertUnityPrefabTransformToUnreal(const FVector&, const FVector4&, const FVector&);
}
using namespace UE::lilToon::UnityPackage::Private;

void ParseUnityScene(FlilToonUnityPackageImportContext& Context, FUnityPackageFileEntry& Entry)
{
	const FString Text = BytesToString(Entry.AssetBytes);
	if (!Text.Contains(TEXT("--- !u!")))
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnitySceneFormatUnsupported"),
			TEXT("Scene skipped: only Unity text serialization is supported."), Entry.UnityGuid, Entry.UnityPath);
		return;
	}
	auto Scene = MakeShared<FUnitySceneData>(); Scene->Source = &Entry; Context.Scenes.Add(Scene);
	ParseUnityPrefab(Context, Entry);
	// Scene import captures authored drawing state, never a running particle system.
	Context.ParticleSystems.RemoveAll([&](const auto& P) { return P.Source == &Entry; });
	TMap<FString, int32> Unsupported;
	TArray<FString> Blocks; Text.ParseIntoArray(Blocks, TEXT("--- !u!"));
	const TSet<FString> Supported = {TEXT("GameObject"), TEXT("Transform"), TEXT("MeshFilter"), TEXT("MeshRenderer"),
		TEXT("SkinnedMeshRenderer"), TEXT("PrefabInstance"), TEXT("SceneRoots"), TEXT("Light")};
	for (const auto& Block : Blocks)
	{
		TArray<FString> Lines; Block.ParseIntoArrayLines(Lines);
		if (Lines.Num() < 2 || Lines[0].StartsWith(TEXT("%")) || !Lines[1].EndsWith(TEXT(":"))) { continue; }
		const FString Kind = Lines[1].LeftChop(1).TrimStartAndEnd();
		if (!Supported.Contains(Kind)) { ++Unsupported.FindOrAdd(Kind); }
	}
	TArray<FString> Kinds; Unsupported.GetKeys(Kinds); Kinds.Sort();
	TArray<FString> Summary;
	for (const auto& Kind : Kinds) { Summary.Add(FString::Printf(TEXT("%s=%d"), *Kind, Unsupported[Kind])); }
	if (!Summary.IsEmpty())
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("UnitySceneComponentsOmitted"),
			TEXT("Scene imports authored mesh and directional light state. Omitted runtime/environment components: ") + FString::Join(Summary, TEXT(", ")),
			Entry.UnityGuid, Entry.UnityPath);
	}
}

void ResolveUnitySceneHierarchies(FlilToonUnityPackageImportContext& Context)
{
	for (const auto& Scene : Context.Scenes)
	{
		const FString Guid = Scene->Source->UnityGuid;
		TMap<FString, const FUnityPrefabObjectAliasData*> GameObjects;
		TMap<int64, const FUnityPrefabObjectAliasData*> Transforms;
		for (const auto& A : Context.PrefabObjectAliases)
		{
			if (A.AssetGuid != Guid || A.bAmbiguous || A.bRemoved) { continue; }
			if (A.Kind == EUnityPrefabObjectKind::GameObject)
			{
				GameObjects.Add(UnityHierarchyObjectKey(Guid, A.CanonicalGameObject, A.PrefabInstanceIdentity), &A);
			}
			if (A.Kind == EUnityPrefabObjectKind::Transform) { Transforms.Add(A.LocalFileId, &A); }
		}
		for (const auto& Pair : Transforms)
		{
			const auto& A = *Pair.Value;
			if (!A.bHasSourceLocalTransform || !A.bHasSerializedParentTransform) { continue; }
			auto& Node = Scene->Nodes.Add(Pair.Key);
			Node.TransformFileId = Pair.Key; Node.ParentFileId = A.SerializedParentTransformFileId;
			Node.Identity = UnityHierarchyObjectKey(Guid, A.CanonicalGameObject, A.PrefabInstanceIdentity);
			const auto* const* GO = GameObjects.Find(Node.Identity);
			Node.Name = GO ? (*GO)->Name : A.Name;
			FVector P = A.SourceLocalPosition, S = A.SourceLocalScale; FVector4 Q = A.SourceLocalRotation;
			for (int32 I = 0; I < 3; ++I)
			{
				if (A.TransformOverride.LocalPositionMask & (1 << I)) { P[I] = A.TransformOverride.LocalPosition[I]; }
				if (A.TransformOverride.LocalScaleMask & (1 << I)) { S[I] = A.TransformOverride.LocalScale[I]; }
			}
			for (int32 I = 0; I < 4; ++I) { if (A.TransformOverride.LocalRotationMask & (1 << I)) { Q[I] = A.TransformOverride.LocalRotation[I]; } }
			Node.LocalTransform = ConvertUnityPrefabTransformToUnreal(P, Q, S);
		}
		TMap<int64, uint8> Status;
		TFunction<bool(int64, int32)> Resolve = [&](int64 Id, int32 Depth)
		{
			auto* N = Scene->Nodes.Find(Id);
			if (!N || Depth > 512) { return false; }
			if (Status.Contains(Id)) { return Status[Id] == 2; }
			Status.Add(Id, 1);
			if (N->LocalTransform.ContainsNaN() || (N->ParentFileId && !Resolve(N->ParentFileId, Depth + 1))) { return false; }
			const FMatrix World = N->LocalTransform.ToMatrixWithScale() * (N->ParentFileId ? Scene->Nodes[N->ParentFileId].WorldTransform.ToMatrixWithScale() : FMatrix::Identity);
			N->WorldTransform = FTransform(World);
			if (N->WorldTransform.ContainsNaN() || !N->WorldTransform.ToMatrixWithScale().Equals(World, 0.01)) { return false; }
			N->bValid = true; Status[Id] = 2; return true;
		};
		for (const auto& Pair : Scene->Nodes) { Resolve(Pair.Key, 0); }
		for (auto& R : Context.PrefabRenderers)
		{
			if (R.Source != Scene->Source || !R.bSynthesizedFromModelPrefab) { continue; }
			// The combined FBX product is placed at its proven model root, not at
			// a guessed avatar root or at one of its renderer sections.
			int64 Root = 0; bool bAmbiguous = false;
			for (const auto& Pair : Transforms)
			{
				const auto& A = *Pair.Value;
				if (A.CanonicalGuid != R.Mesh.Guid || A.PrefabInstanceIdentity != R.PrefabInstanceIdentity) { continue; }
				const auto* const* Parent = Transforms.Find(A.SerializedParentTransformFileId);
				if (Parent && (*Parent)->CanonicalGuid == R.Mesh.Guid && (*Parent)->PrefabInstanceIdentity == R.PrefabInstanceIdentity) { continue; }
				if (Root) { bAmbiguous = true; break; } Root = Pair.Key;
			}
			R.TransformFileId = bAmbiguous ? 0 : Root;
		}
	}
}

void PrepareUnityHierarchyMaterialSlots(FlilToonUnityPackageImportContext& Context)
{
	TMap<FString, TArray<FUnityPrefabRendererData*>> Groups;
	for (auto& R : Context.PrefabRenderers) { if (R.Source) { Groups.FindOrAdd(R.Source->UnityGuid).Add(&R); } }
	TArray<FString> Keys; Groups.GetKeys(Keys); Keys.Sort();
	TArray<FUnitySkeletalPrefabMaterialSlotRequest> Requests;
	for (const auto& Key : Keys) { AppendPreviewSkeletalMaterialSlotRequests(Context, Groups[Key], Requests); }
	PrepareSkeletalMeshMaterialSlotsForPrefabs(Context, Requests);
	// Slot topology is final; scene-only and Blueprint-less imports need defaults too.
	AssignCanonicalSkeletalMeshAssetMaterials(Context);
}

namespace
{
struct FSceneMeshPlacement
{
	FUnityPrefabRendererData* Renderer = nullptr;
	USkeletalMesh* Skeletal = nullptr;
	UStaticMesh* Static = nullptr;
	TArray<FUnityPrefabRendererData*> Sections;
	bool bComplete = true;
};

}

TArray<UWorld*> CreateUnitySceneLevels(FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress Progress, float WorkBudget, bool& bCanceled)
{
	TArray<UWorld*> Worlds;
	for (const auto& Scene : Context.Scenes)
	{
		auto& Entry = *Scene->Source;
		if (!Progress(WorkBudget / FMath::Max(1, Context.Scenes.Num()), FText::FromString(TEXT("Creating Level: ") + Entry.UnityPath))) { bCanceled = true; break; }
		TArray<FUnityPrefabRendererData*> Renderers;
		for (auto& R : Context.PrefabRenderers) { if (R.Source == &Entry) { Renderers.Add(&R); } }
		const auto Identities = BuildPreviewRendererInstanceIdentities(Renderers, &Context);
		TSet<FString> Carriers;
		for (const auto* R : Renderers) { if (R->bSynthesizedFromModelPrefab) { Carriers.Add(Identities.FindRef(R)); } }
		TArray<FSceneMeshPlacement> Placements;
		TSet<FString> Products;
		for (auto* R : Renderers)
		{
			if (R->bModelPrefabRendererSection && !R->bSynthesizedFromModelPrefab && Carriers.Contains(Identities.FindRef(R))) { continue; }
			if (R->bRemoved) { continue; }
			const auto* Node = Scene->Nodes.Find(R->TransformFileId);
			if (!Node || !Node->bValid)
			{
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnitySceneTransformUnresolved"),
					TEXT("Renderer skipped: unresolved, cyclic or unsupported transform: ") + R->RendererPath, Entry.UnityGuid, Entry.UnityPath); continue;
			}
			const int32 Before = Placements.Num();
			if (IsPreviewSkeletalRenderer(*R))
			{
				for (auto* Mesh : GatherSkeletalMeshesForRenderer(Context, R))
				{
					const FString Key = Mesh->GetPathName() + TEXT("|") + Identities.FindRef(R);
					if (Products.Contains(Key)) { continue; } Products.Add(Key);
					auto& P = Placements.AddDefaulted_GetRef(); P.Renderer = R; P.Skeletal = Mesh;
					P.Sections = GatherPreviewSkeletalRenderersForInstance(Context, Renderers, Identities, R, Mesh, &P.bComplete);
				}
			}
			else if (auto* Mesh = FindBestStaticMesh(Context, R))
			{
				auto& P = Placements.AddDefaulted_GetRef(); P.Renderer = R; P.Static = Mesh; P.Sections.Add(R);
			}
			if (Placements.Num() == Before)
			{
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnitySceneMeshUnresolved"),
					FString::Printf(TEXT("Renderer %s skipped: mesh %s:%lld could not be resolved."), *R->RendererPath, *R->Mesh.Guid, R->Mesh.FileId), Entry.UnityGuid, Entry.UnityPath);
			}
		}
		if (Placements.IsEmpty())
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("UnitySceneEmpty"),
				TEXT("No Level generated: Scene has no supported mesh placements."), Entry.UnityGuid, Entry.UnityPath); continue;
		}
		const FString Path = MakeLongPackagePath(Context.DestinationRoot,
			TEXT("Scenes/") + MakeUnitySourceSubPath(Context, Entry, FString()), TEXT("L_"), FPaths::GetBaseFilename(Entry.UnityPath));
		UPackage* Package = CreatePackage(*Path);
		// Like UWorldFactory, create an inactive asset world. Inactive worlds own
		// their cleanup even when an import commandlet exits without opening them.
		UWorld* World = UWorld::CreateWorld(EWorldType::Inactive, false, FName(*GetPackageObjectName(Path)), Package, false);
		if (!World)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("UnitySceneLevelCreateFailed"), TEXT("Could not create Level."), Entry.UnityGuid, Entry.UnityPath); continue;
		}
		Context.TrackCreatedAsset(World);
		World->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		Package->SetPackageFlags(PKG_ContainsMap);
		TMap<int64, AActor*> Actors;
		TFunction<AActor*(int64)> EnsureActor = [&](int64 Id) -> AActor*
		{
			if (AActor** Found = Actors.Find(Id)) { return *Found; }
			const auto& N = Scene->Nodes.FindChecked(Id);
			AActor* Parent = N.ParentFileId ? EnsureActor(N.ParentFileId) : nullptr;
			FActorSpawnParameters Spawn; Spawn.OverrideLevel = World->PersistentLevel;
			Spawn.Name = FName(*FString::Printf(TEXT("Unity_%lld"), Id)); Spawn.ObjectFlags = RF_Transactional;
			AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Spawn);
			if (!Actor) { return nullptr; }
			Actor->SetActorLabel(N.Name.IsEmpty() ? Spawn.Name.ToString() : N.Name);
			Actor->Tags.Add(FName(*(TEXT("UnitySource:") + N.Identity)));
			auto* Root = NewObject<UlilToonUnitySceneRootComponent>(Actor, TEXT("UnityRoot"), RF_Transactional);
			Actor->AddInstanceComponent(Root); Actor->SetRootComponent(Root);
			Root->SetMobility(EComponentMobility::Movable);
			if (Parent) { Root->SetupAttachment(Parent->GetRootComponent()); }
			Root->SetRelativeTransform(Parent ? N.LocalTransform : N.WorldTransform);
			Root->RegisterComponent(); Actors.Add(Id, Actor); return Actor;
		};
		struct FBoundMesh { FUnityPrefabRendererData* Renderer; USkeletalMesh* Mesh; UlilToonSkeletalMeshComponent* Component; };
		TArray<FBoundMesh> BoundMeshes;
		int32 ComponentCount = 0;
		for (auto& P : Placements)
		{
			if (!Progress(0, FText::FromString(P.Renderer->RendererPath))) { bCanceled = true; break; }
			auto& R = *P.Renderer; AActor* Actor = EnsureActor(R.TransformFileId); if (!Actor) { continue; }
			const FName Name = MakeUniqueObjectName(Actor, UActorComponent::StaticClass(), FName(*FString::Printf(TEXT("Renderer_%lld"), R.UnityFileId)));
			const FString Label = Entry.UnityPath + TEXT("/") + R.RendererPath;
			USceneComponent* Component = nullptr;
			if (P.Skeletal)
			{
				auto* C = NewObject<UlilToonSkeletalMeshComponent>(Actor, Name, RF_Transactional);
				Actor->AddInstanceComponent(C); C->SetupAttachment(Actor->GetRootComponent());
				const auto Materials = ResolveSkeletalMeshMaterialsForPrefab(Context, P.Sections, P.Skeletal, P.bComplete);
				FUnityComponentInitialState InitialState;
				ConfigurePreviewComponent(Context, C, P.Skeletal, Materials,
					IsAnyPreviewSkeletalRendererVisible(Context, P.Sections, P.Skeletal, &R, P.bComplete), Label, InitialState.BonePoses, &R, false, nullptr);
				FlilToonUnityPackageImporterPrefabComponentAccessor::SetImportedAdditionalMaterialDrawBindings(C,
					ResolveSkeletalMeshAdditionalMaterialDrawBindingsForPrefab(Context, P.Sections, P.Skeletal, P.bComplete));
				InitialState.MorphWeights = ResolveInitialMorphDefaults(Context, P.Skeletal, P.Sections, &R, Label);
				AssignUnityInitialStateAnimation(Context, C, InitialState,
					FPaths::GetBaseFilename(Entry.UnityPath) + TEXT("_") + P.Skeletal->GetName(), Entry.UnityGuid, Entry.UnityPath, Entry.AssetHash);
				BoundMeshes.Add({&R, P.Skeletal, C}); Component = C;
			}
			else
			{
				auto* C = NewObject<UlilToonStaticMeshComponent>(Actor, Name, RF_Transactional);
				Actor->AddInstanceComponent(C); C->SetupAttachment(Actor->GetRootComponent());
				ConfigurePreviewStaticComponent(Context, C, P.Static, ResolveSceneStaticMeshMaterials(Context, R, P.Static), R.IsVisible(), Label, &R, false, nullptr, false);
				FlilToonUnityPackageImporterPrefabComponentAccessor::SetImportedAdditionalMaterialDrawBindings(C,
					ResolveStaticMeshAdditionalMaterialDrawBindingsForPrefab(Context, Renderers, &R, P.Static));
				Component = C;
			}
			// Actor hierarchy owns placement. Mesh components only own renderer-local state.
			Component->SetRelativeTransform(FTransform::Identity);
			Component->ComponentTags.Add(FName(*(TEXT("UnitySource:") + Scene->Nodes[R.TransformFileId].Identity + TEXT(":") + LexToString(R.UnityFileId))));
			Component->RegisterComponent(); ++ComponentCount;
			// UE evaluates an AnimBP on registration in editor worlds only, and this asset
			// world is inactive. The bone attachments below read the posed sockets.
			if (auto* Skinned = Cast<USkeletalMeshComponent>(Component); Skinned && Skinned->AnimClass)
			{
				Skinned->TickAnimation(0.f, false);
				Skinned->RefreshBoneTransforms();
				if (!Skinned->GetAnimInstance())
				{
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnitySceneInitialStateNotEvaluated"),
						TEXT("The initial-state AnimBP could not be evaluated during import; bone attachments below this renderer use the mesh's reference pose: ") + R.RendererPath,
						Entry.UnityGuid, Entry.UnityPath, Skinned->AnimClass.Get());
				}
			}
		}
		if (bCanceled) { break; }
		// Bind accessories through exact Transform identities. Several YAML skins
		// may share a joint; accept them only when they prove the same joint pose.
		for (const auto& P : Placements)
		{
			const auto& R = *P.Renderer;
			AActor* Actor = Actors.FindRef(R.TransformFileId); if (!Actor) { continue; }
			const FBoundMesh* Target = nullptr; FName Bone; bool bAmbiguous = false;
			int64 TargetTransform = 0;
			int64 ParentId = Scene->Nodes[R.TransformFileId].ParentFileId;
			while (ParentId && !Target)
			{
				for (const auto& B : BoundMeshes)
				{
					if (B.Renderer == &R || B.Renderer->TransformFileId == R.TransformFileId) { continue; }
					const auto* Names = Scene->SerializedBoneNames.Find(B.Mesh);
					const FName* Candidate = Names ? Names->Find(ParentId) : nullptr;
					if (!Candidate) { continue; }
					// An ancestor above the renderer is placement, not a skin joint.
					int64 SkinParent = Scene->Nodes[B.Renderer->TransformFileId].ParentFileId;
					bool bPlacementAncestor = ParentId == B.Renderer->TransformFileId;
					while (SkinParent && !bPlacementAncestor)
					{
						bPlacementAncestor = SkinParent == ParentId;
						SkinParent = Scene->Nodes[SkinParent].ParentFileId;
					}
					if (bPlacementAncestor) { continue; }
					if (Target && !Target->Component->GetSocketTransform(Bone).Equals(B.Component->GetSocketTransform(*Candidate), 0.01)) { bAmbiguous = true; }
					if (!Target) { Target = &B; Bone = *Candidate; TargetTransform = ParentId; }
				}
				ParentId = Scene->Nodes[ParentId].ParentFileId;
			}
			for (const auto& B : BoundMeshes)
			{
				if (TargetTransform || !R.bHasPrefabAttachmentTransform) { break; }
				if (B.Renderer == &R) { continue; }
				const FName Candidate = ResolveUnityRendererAttachmentBoneNameExact(Context, B.Mesh, B.Renderer, R);
				if (Candidate.IsNone()) { continue; }
				if (Target) { bAmbiguous = true; break; } Target = &B; Bone = Candidate;
			}
			if (Target && !bAmbiguous)
			{
				Actor->AttachToComponent(Target->Component, FAttachmentTransformRules::KeepWorldTransform, Bone);
				CastChecked<UlilToonUnitySceneRootComponent>(Actor->GetRootComponent())->ImportedAttachmentBone = Bone;
			}
			else if (bAmbiguous || R.bHasPrefabAttachmentTransform) { AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnitySceneBoneAttachmentUnresolved"),
				TEXT("Bone attachment could not be resolved uniquely; initial placement retained: ") + R.RendererPath, Entry.UnityGuid, Entry.UnityPath); }
		}
		if (!ComponentCount) { World->DestroyWorld(false); Context.DiscardIncompleteAsset(World); continue; }
		const int32 LightCount = CreateUnitySceneLights(Context, *Scene, EnsureActor, Progress, bCanceled);
		if (bCanceled) { break; }
		FAssetRegistryModule::AssetCreated(World); Package->MarkPackageDirty();
		Context.RecordGeneratedAsset(TEXT("SceneLevel"), Entry.UnityGuid, Entry.UnityPath, World);
		Worlds.Add(World);
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("UnitySceneLevelCreated"),
			FString::Printf(TEXT("Level created with %d mesh components, %d directional lights and %d hierarchy actors."), ComponentCount, LightCount, Actors.Num()), Entry.UnityGuid, Entry.UnityPath, World);
	}
	return Worlds;
}
