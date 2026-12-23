#include "lilToonUnityPackageImporterInternal.h"
#include "lilToonCharacterShadowComponent.h"
#include "UnityFbxAssetImporter.h"
#include "UnityImportedReferencePose.h"
#include "UnityInitialStateAnimationBuilder.h"
#include "UnityMaterialSlotResolver.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityPrefabParser.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonSkeletalMeshActor.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"
#include "lilToonUnityPackageImportData.h"

#include "lilToonUnityPackageImporterPrefabInternal.h"

namespace UE::lilToon::UnityPackage::Private
{
template <typename MeshType>
bool IsPreviewMeshInstanceRegistered(
	const TMap<MeshType*, TSet<FString>>& AddedMeshInstances,
	MeshType* Mesh,
	const FPreviewRendererInstanceIdentityMap& InstanceIdentitiesByRenderer,
	const FUnityPrefabRendererData* Renderer)
{
	if (!Mesh)
	{
		return false;
	}

	const TSet<FString>* InstanceIdentities = AddedMeshInstances.Find(Mesh);
	const FString InstanceIdentity = InstanceIdentitiesByRenderer.FindRef(Renderer);
	return InstanceIdentities && InstanceIdentities->Contains(InstanceIdentity);
}

template <typename MeshType>
void RegisterPreviewMeshInstance(
	TMap<MeshType*, TSet<FString>>& AddedMeshInstances,
	MeshType* Mesh,
	const FPreviewRendererInstanceIdentityMap& InstanceIdentitiesByRenderer,
	const FUnityPrefabRendererData* Renderer)
{
	if (Mesh)
	{
		AddedMeshInstances.FindOrAdd(Mesh).Add(InstanceIdentitiesByRenderer.FindRef(Renderer));
	}
}

UBlueprint* CreatePreviewBlueprintForPrefab(FlilToonUnityPackageImportContext& Context, TArray<FUnityPrefabRendererData*>& Renderers)
{
	if (!Context.Options.bCreatePreviewBlueprint)
	{
		return nullptr;
	}

	const FPreviewRendererInstanceIdentityMap RendererInstanceIdentities =
		BuildPreviewRendererInstanceIdentities(Renderers, &Context);
	TSet<const FUnityPrefabRendererData*> EligiblePrimaryRenderers;
	TSet<FString> CombinedModelCarrierIdentities;
	for (const TPair<const FUnityPrefabRendererData*, FString>& Pair :
		 RendererInstanceIdentities)
	{
		if (Pair.Key && IsPreviewSkeletalRenderer(*Pair.Key))
		{
			EligiblePrimaryRenderers.Add(Pair.Key);
		}
		if (Pair.Key && Pair.Key->bSynthesizedFromModelPrefab &&
			!Pair.Value.IsEmpty())
		{
			CombinedModelCarrierIdentities.Add(Pair.Value);
		}
	}
	FUnityPrefabRendererData* PrimaryRenderer = FindPrimaryRendererForPrefab(
		Context,
		Renderers,
		&EligiblePrimaryRenderers);
	const TArray<USkeletalMesh*> PrimaryRendererMeshes =
		GatherSkeletalMeshesForRenderer(Context, PrimaryRenderer);
	USkeletalMesh* PrimarySkeletalMesh = PrimaryRenderer
		? FindBestSkeletalMesh(Context, PrimaryRenderer)
		: nullptr;
	if (!PrimaryRendererMeshes.Contains(PrimarySkeletalMesh) &&
		!PrimaryRendererMeshes.IsEmpty())
	{
		// The carrier itself has no Unity mesh fileID. Its legacy name/material
		// selector may therefore prefer a same-GUID import product that does not
		// belong to this FBX placement. The primary component must be one of the
		// products admitted by the same exact inventory used for all later
		// components; otherwise the unrelated product remains visible in addition
		// to every proven product below.
		PrimarySkeletalMesh = PrimaryRendererMeshes[0];
	}
	if (!PrimaryRenderer || PrimaryRendererMeshes.IsEmpty())
	{
		// A Prefab of MeshRenderers only is as much a Unity Prefab as one with a
		// SkinnedMeshRenderer: its Blueprint holds the static components below and
		// leaves the actor's own SkeletalMeshComponent empty.
		PrimaryRenderer = nullptr;
		PrimarySkeletalMesh = nullptr;
		const bool bHasStaticComponent = Renderers.ContainsByPredicate(
			[&Context](const FUnityPrefabRendererData* Renderer)
			{
				return Renderer && !Renderer->bSkinned && FindBestStaticMesh(Context, Renderer) != nullptr;
			});
		if (!bHasStaticComponent)
		{
			TArray<FString> MissingMeshes;
			for (const FUnityPrefabRendererData* Renderer : Renderers)
			{
				if (Renderer) { MissingMeshes.AddUnique(FString::Printf(TEXT("%s:%lld"), *Renderer->Mesh.Guid, Renderer->Mesh.FileId)); }
			}
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("NoMeshForBlueprint"),
				TEXT("Preview Blueprint skipped: no SkeletalMesh or StaticMesh could be resolved for any Renderer. Mesh references: ") + FString::Join(MissingMeshes, TEXT(", ")),
				Renderers.Num() && Renderers[0]->Source ? Renderers[0]->Source->UnityGuid : FString(), GetPrefabUnityPath(Renderers));
			return nullptr;
		}
	}
	const FString AvatarName = GetPrefabDisplayName(Renderers);
	const FString BlueprintSubPath = MakeUnitySourceSubPath(Context, GetPrefabUnityPath(Renderers), FString());
	const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, BlueprintSubPath, TEXT("BP_"), AvatarName);
	UPackage* Package = CreatePackage(*PackageName);
	const FName BlueprintName(*GetPackageObjectName(PackageName));

	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
		AlilToonSkeletalMeshActor::StaticClass(),
		Package,
		BlueprintName,
		BPTYPE_Normal,
		UBlueprint::StaticClass(),
		UBlueprintGeneratedClass::StaticClass());

	if (!Blueprint)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("BlueprintCreateFailed"), TEXT("Preview Blueprint の生成に失敗しました。"));
		return nullptr;
	}

	// What each skinned component shows before any animation runs. Their AnimBPs are built
	// once every component exists, just before the Blueprint's only compile.
	struct FPendingInitialState
	{
		UlilToonSkeletalMeshComponent* Component = nullptr;
		FUnityComponentInitialState State;
	};
	TArray<FPendingInitialState> PendingInitialStates;

	UlilToonSkeletalMeshComponent* PrimaryComponentTemplate = nullptr;
	// CreateBlueprint compiled the new Blueprint, so its CDO exists. The compile after
	// every component is added below propagates the CDO edits made here.
	if (PrimarySkeletalMesh && Blueprint->GeneratedClass)
	{
		AlilToonSkeletalMeshActor* CDO = Cast<AlilToonSkeletalMeshActor>(Blueprint->GeneratedClass->GetDefaultObject());
		if (CDO && CDO->GetlilToonSkeletalMeshComponent())
		{
			UlilToonSkeletalMeshComponent* Component = CDO->GetlilToonSkeletalMeshComponent();
			PrimaryComponentTemplate = Component;
			bool bHasCompleteDirectRendererInventory = true;
			const TArray<FUnityPrefabRendererData*> PrimaryInstanceRenderers =
				GatherPreviewSkeletalRenderersForInstance(
					Context,
					Renderers,
					RendererInstanceIdentities,
					PrimaryRenderer,
					PrimarySkeletalMesh,
					&bHasCompleteDirectRendererInventory);
			const TArray<UMaterialInterface*> Materials = ResolveSkeletalMeshMaterialsForPrefab(
				Context,
				PrimaryInstanceRenderers,
				PrimarySkeletalMesh,
				bHasCompleteDirectRendererInventory);
			TArray<FlilToonAdditionalMaterialDrawBinding> AdditionalBindings =
				ResolveSkeletalMeshAdditionalMaterialDrawBindingsForPrefab(
					Context,
					PrimaryInstanceRenderers,
					PrimarySkeletalMesh,
					bHasCompleteDirectRendererInventory);
			FPendingInitialState& InitialState = PendingInitialStates.AddDefaulted_GetRef();
			InitialState.Component = Component;
			ConfigurePreviewComponent(
				Context,
				Component,
				PrimarySkeletalMesh,
				Materials,
				IsAnyPreviewSkeletalRendererVisible(
					Context,
					PrimaryInstanceRenderers,
					PrimarySkeletalMesh,
					PrimaryRenderer,
					bHasCompleteDirectRendererInventory),
				AvatarName + TEXT("/Primary"),
				InitialState.State.BonePoses,
				PrimaryRenderer,
				HasSourceTypedStaticMeshProduct(
					Context,
					PrimaryRenderer->Mesh.Guid));
			::FlilToonUnityPackageImporterPrefabComponentAccessor::
				SetImportedAdditionalMaterialDrawBindings(
					Component,
					MoveTemp(AdditionalBindings));
			InitialState.State.MorphWeights = ResolveInitialMorphDefaults(
				Context,
				PrimarySkeletalMesh,
				PrimaryInstanceRenderers,
				PrimaryRenderer,
				AvatarName + TEXT("/Primary"));
		}
	}

	struct FPreviewSkeletalAttachmentTarget
	{
		USCS_Node* Node = nullptr;
		UlilToonSkeletalMeshComponent* Component = nullptr;
		USkeletalMesh* SkeletalMesh = nullptr;
		FUnityPrefabRendererData* Renderer = nullptr;
	};
	auto MakeAttachmentTargetKey = [](const FString& ModelGuid, const FString& Identity)
	{
		return ModelGuid.IsEmpty() || Identity.IsEmpty()
			? FString()
			: ModelGuid.ToLower() + TEXT("|") + Identity;
	};
	TMap<FString, TArray<FPreviewSkeletalAttachmentTarget>> AttachmentTargetsByModelAndInstance;
	auto RegisterAttachmentTarget = [
		&AttachmentTargetsByModelAndInstance,
		&MakeAttachmentTargetKey](
		FUnityPrefabRendererData* Renderer,
		USkeletalMesh* SkeletalMesh,
		UlilToonSkeletalMeshComponent* Component,
		USCS_Node* Node,
		const TArray<FUnityPrefabRendererData*>& InstanceRenderers)
	{
		if (!Renderer || !SkeletalMesh || !Component)
		{
			return;
		}
		const FPreviewSkeletalAttachmentTarget Target{Node, Component, SkeletalMesh, Renderer};
		auto RegisterIdentity = [
			&AttachmentTargetsByModelAndInstance,
			&MakeAttachmentTargetKey,
			&Target,
			Renderer](const FString& Identity)
		{
			const FString Key = MakeAttachmentTargetKey(Renderer->Mesh.Guid, Identity);
			if (!Key.IsEmpty())
			{
				TArray<FPreviewSkeletalAttachmentTarget>& Targets =
					AttachmentTargetsByModelAndInstance.FindOrAdd(Key);
				if (!Targets.ContainsByPredicate(
					[&Target](const FPreviewSkeletalAttachmentTarget& Existing)
					{
						return Existing.Component == Target.Component;
					}))
				{
					Targets.Add(Target);
				}
			}
		};
		RegisterIdentity(Renderer->PrefabInstanceIdentity);
		for (const FUnityPrefabRendererData* InstanceRenderer : InstanceRenderers)
		{
			if (InstanceRenderer)
			{
				RegisterIdentity(InstanceRenderer->PrefabInstanceIdentity);
			}
		}
	};
	if (PrimaryComponentTemplate && PrimaryRenderer)
	{
		RegisterAttachmentTarget(
			PrimaryRenderer,
			PrimarySkeletalMesh,
			PrimaryComponentTemplate,
			nullptr,
			GatherPreviewSkeletalRenderersForInstance(
				Context,
				Renderers,
				RendererInstanceIdentities,
				PrimaryRenderer,
				PrimarySkeletalMesh));
	}

	struct FPendingPreviewRendererAttachment
	{
		USCS_Node* Node = nullptr;
		USceneComponent* Component = nullptr;
		FUnityPrefabRendererData* Renderer = nullptr;
		UObject* RenderAsset = nullptr;
		bool bStaticMesh = false;
		bool bSingleRenderer = false;
	};
	TArray<FPendingPreviewRendererAttachment> PendingRendererAttachments;

	TMap<USkeletalMesh*, TSet<FString>> AddedSkeletalMeshInstances;
	RegisterPreviewMeshInstance(
		AddedSkeletalMeshInstances,
		PrimarySkeletalMesh,
		RendererInstanceIdentities,
		PrimaryRenderer);
	TMap<UStaticMesh*, TSet<FString>> AddedStaticMeshInstances;
	if (Blueprint->SimpleConstructionScript)
	{
		for (FUnityPrefabRendererData* Renderer : Renderers)
		{
			if (!Renderer || !IsPreviewSkeletalRenderer(*Renderer) ||
				!HasSkeletalMeshSelectionIdentity(*Renderer) ||
				!RendererInstanceIdentities.Contains(Renderer))
			{
				continue;
			}
			if (!Renderer->bSynthesizedFromModelPrefab &&
				Renderer->bModelPrefabRendererSection &&
				CombinedModelCarrierIdentities.Contains(
					RendererInstanceIdentities.FindChecked(Renderer)))
			{
				// Canonical ModelPrefab Renderer rows carry per-node material,
				// visibility and morph state. The whole-placement carrier owns every
				// SkeletalMesh component and its Transform. Creating another component
				// from a section row can select a same-GUID product outside the carrier
				// inventory and apply the internal node Transform to the whole mesh.
				continue;
			}
			const TArray<USkeletalMesh*> RendererSkeletalMeshes =
				GatherSkeletalMeshesForRenderer(Context, Renderer);
			if (RendererSkeletalMeshes.IsEmpty())
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("RendererMeshMissing"),
					FString::Printf(TEXT("%s の mesh を UE SkeletalMesh に解決できませんでした。"), *Renderer->RendererPath),
					Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer->Source ? Renderer->Source->UnityPath : FString());
				continue;
			}

			for (USkeletalMesh* RendererSkeletalMesh : RendererSkeletalMeshes)
			{
				if (IsPreviewMeshInstanceRegistered(
						AddedSkeletalMeshInstances,
						RendererSkeletalMesh,
						RendererInstanceIdentities,
						Renderer))
				{
					continue;
				}

				const FString RendererLabel = Renderer->RendererPath.IsEmpty()
					? Renderer->Name
					: Renderer->RendererPath;
				const FString ComponentNameString = MakeSafeObjectName(
					TEXT("lilToon_") + RendererLabel + TEXT("_") +
					RendererSkeletalMesh->GetName());
				const FName ComponentName = MakeUniqueObjectName(
					Blueprint,
					UlilToonSkeletalMeshComponent::StaticClass(),
					*ComponentNameString);
				USCS_Node* Node = Blueprint->SimpleConstructionScript->CreateNode(
					UlilToonSkeletalMeshComponent::StaticClass(),
					ComponentName);
				if (!Node)
				{
					continue;
				}

				UlilToonSkeletalMeshComponent* ComponentTemplate =
					Cast<UlilToonSkeletalMeshComponent>(Node->ComponentTemplate);
				if (!ComponentTemplate)
				{
					continue;
				}

				bool bHasCompleteDirectRendererInventory = true;
				const TArray<FUnityPrefabRendererData*> InstanceRenderers =
					GatherPreviewSkeletalRenderersForInstance(
						Context,
						Renderers,
						RendererInstanceIdentities,
						Renderer,
						RendererSkeletalMesh,
						&bHasCompleteDirectRendererInventory);
				const TArray<UMaterialInterface*> Materials =
					ResolveSkeletalMeshMaterialsForPrefab(
						Context,
						InstanceRenderers,
						RendererSkeletalMesh,
						bHasCompleteDirectRendererInventory);
				TArray<FlilToonAdditionalMaterialDrawBinding> AdditionalBindings =
					ResolveSkeletalMeshAdditionalMaterialDrawBindingsForPrefab(
						Context,
						InstanceRenderers,
						RendererSkeletalMesh,
						bHasCompleteDirectRendererInventory);
				const FString ComponentReportLabel = AvatarName + TEXT("/") +
					RendererLabel + TEXT("/") + RendererSkeletalMesh->GetName();
				FPendingInitialState& InitialState = PendingInitialStates.AddDefaulted_GetRef();
				InitialState.Component = ComponentTemplate;
				ConfigurePreviewComponent(
					Context,
					ComponentTemplate,
					RendererSkeletalMesh,
					Materials,
					IsAnyPreviewSkeletalRendererVisible(
						Context,
						InstanceRenderers,
						RendererSkeletalMesh,
						Renderer,
						bHasCompleteDirectRendererInventory),
					ComponentReportLabel,
					InitialState.State.BonePoses,
					Renderer,
					true,
					PrimaryRenderer);
				::FlilToonUnityPackageImporterPrefabComponentAccessor::
					SetImportedAdditionalMaterialDrawBindings(
						ComponentTemplate,
						MoveTemp(AdditionalBindings));
				InitialState.State.MorphWeights = ResolveInitialMorphDefaults(
					Context,
					RendererSkeletalMesh,
					InstanceRenderers,
					Renderer,
					ComponentReportLabel);
				RegisterAttachmentTarget(
					Renderer,
					RendererSkeletalMesh,
					ComponentTemplate,
					Node,
					InstanceRenderers);
				if (Renderer->bHasPrefabAttachmentTransform)
				{
					PendingRendererAttachments.Add(
						{Node, ComponentTemplate, Renderer, RendererSkeletalMesh, false, InstanceRenderers.Num() == 1});
				}
				Blueprint->SimpleConstructionScript->AddNode(Node);
				RegisterPreviewMeshInstance(
					AddedSkeletalMeshInstances,
					RendererSkeletalMesh,
					RendererInstanceIdentities,
					Renderer);
			}
		}

		for (FUnityPrefabRendererData* Renderer : Renderers)
		{
			if (!Renderer || Renderer->bSkinned)
			{
				continue;
			}

			UStaticMesh* RendererStaticMesh = FindBestStaticMesh(Context, Renderer);
			if (!RendererStaticMesh)
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("StaticRendererMeshMissing"),
					FString::Printf(TEXT("%s の mesh を UE StaticMesh に解決できませんでした。"), *Renderer->RendererPath),
					Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer->Source ? Renderer->Source->UnityPath : FString());
				continue;
			}

			if (IsPreviewMeshInstanceRegistered(
					AddedStaticMeshInstances,
					RendererStaticMesh,
					RendererInstanceIdentities,
					Renderer))
			{
				continue;
			}

			const FString ComponentNameString = MakeSafeObjectName(TEXT("lilToonStatic_") + (Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath));
			const FName ComponentName = MakeUniqueObjectName(Blueprint, UlilToonStaticMeshComponent::StaticClass(), *ComponentNameString);
			USCS_Node* Node = Blueprint->SimpleConstructionScript->CreateNode(UlilToonStaticMeshComponent::StaticClass(), ComponentName);
			if (!Node)
			{
				continue;
			}

			UlilToonStaticMeshComponent* ComponentTemplate = Cast<UlilToonStaticMeshComponent>(Node->ComponentTemplate);
			if (!ComponentTemplate)
			{
				continue;
			}

			const TArray<FUnityPrefabRendererData*> InstanceRenderers =
				GatherPreviewRenderersForInstance(Renderers, RendererInstanceIdentities, Renderer);
			const TArray<UMaterialInterface*> Materials = ResolveStaticMeshMaterials(Context, Renderer, RendererStaticMesh);
			TArray<FlilToonAdditionalMaterialDrawBinding> AdditionalBindings =
				ResolveStaticMeshAdditionalMaterialDrawBindingsForPrefab(
					Context,
					InstanceRenderers,
					Renderer,
					RendererStaticMesh);
			ConfigurePreviewStaticComponent(
				Context,
				ComponentTemplate,
				RendererStaticMesh,
				Materials,
				IsAnyPreviewStaticRendererVisible(
					Context,
					InstanceRenderers,
					RendererStaticMesh,
					Renderer),
				AvatarName + TEXT("/") + Renderer->RendererPath,
				Renderer,
				true,
				PrimaryRenderer);
			::FlilToonUnityPackageImporterPrefabComponentAccessor::
				SetImportedAdditionalMaterialDrawBindings(
					ComponentTemplate,
					MoveTemp(AdditionalBindings));
			if (Renderer->bHasPrefabAttachmentTransform)
			{
				PendingRendererAttachments.Add(
					{Node, ComponentTemplate, Renderer, RendererStaticMesh, true, InstanceRenderers.Num() == 1});
			}
			Blueprint->SimpleConstructionScript->AddNode(Node);
			RegisterPreviewMeshInstance(
				AddedStaticMeshInstances,
				RendererStaticMesh,
				RendererInstanceIdentities,
				Renderer);
		}

		for (const FPendingPreviewRendererAttachment& Pending : PendingRendererAttachments)
		{
			if (!Pending.Node || !Pending.Component || !Pending.Renderer)
			{
				continue;
			}

			const FString AttachmentTargetKey = MakeAttachmentTargetKey(
				Pending.Renderer->PrefabAttachmentSourceObject.Guid,
				Pending.Renderer->PrefabAttachmentInstanceIdentity);
			const TArray<FPreviewSkeletalAttachmentTarget>* CandidateTargets =
				AttachmentTargetsByModelAndInstance.Find(AttachmentTargetKey);
			const FPreviewSkeletalAttachmentTarget* Target = nullptr;
			FName AttachBoneName = NAME_None;
			bool bSkeletalTargetAmbiguous = false;
			if (CandidateTargets)
			{
				for (const FPreviewSkeletalAttachmentTarget& CandidateTarget :
					*CandidateTargets)
				{
					if (!CandidateTarget.Component ||
						CandidateTarget.Component == Pending.Component)
					{
						continue;
					}
					const FName CandidateBoneName = Pending.bStaticMesh
						? ResolveUnityRendererAttachmentBoneNameLegacy(
							Context,
							CandidateTarget.SkeletalMesh,
							CandidateTarget.Renderer,
							*Pending.Renderer)
						: ResolveUnityRendererAttachmentBoneNameExact(
							Context,
							CandidateTarget.SkeletalMesh,
							CandidateTarget.Renderer,
							*Pending.Renderer);
					if (CandidateBoneName != NAME_None)
					{
						if (!Pending.bStaticMesh && Target &&
							(Target->Component != CandidateTarget.Component ||
							 AttachBoneName != CandidateBoneName))
						{
							// One serialized model placement may produce several UE
							// SkeletalMeshes. Never make traversal order choose which
							// component owns an exact source bone.
							Target = nullptr;
							AttachBoneName = NAME_None;
							bSkeletalTargetAmbiguous = true;
							break;
						}
						Target = &CandidateTarget;
						AttachBoneName = CandidateBoneName;
						if (Pending.bStaticMesh)
						{
							// Preserve the pre-existing StaticMesh attachment path.
							break;
						}
					}
				}
			}
			FTransform SkeletalAttachmentTransform;
			FString SkeletalAttachmentFailureReason;
			bool bCanAttach = Target &&
				Target->Component &&
				Target->Component != Pending.Component &&
				AttachBoneName != NAME_None;
			if (bCanAttach && !Pending.bStaticMesh)
			{
				bCanAttach = TryBuildUnityPrefabSkeletalAttachmentTransform(
					Context,
					*Pending.Renderer,
					SkeletalAttachmentTransform,
					SkeletalAttachmentFailureReason);
			}
			if (bCanAttach)
			{
				if (Target->Node)
				{
					Pending.Node->SetParent(Target->Node);
				}
				else
				{
					Pending.Node->SetParent(Target->Component);
				}
				// SCS instancing reads the socket/bone from the node. SetupAttachment
				// alone changes only the transient component template.
				Pending.Node->AttachToName = AttachBoneName;
				Pending.Component->SetupAttachment(Target->Component, AttachBoneName);
				if (Pending.bStaticMesh)
				{
					ApplyUnityPrefabAttachmentTransformToPreviewComponent(
						Context,
						Pending.Component,
						Pending.Renderer,
						AttachBoneName);
				}
				else
				{
					Pending.Component->SetRelativeTransform(
						SkeletalAttachmentTransform);
				}
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Info,
					Pending.bStaticMesh
						? TEXT("StaticRendererPlacedOnUnityModelBone")
						: TEXT("RendererPlacedOnUnityModelBone"),
					FString::Printf(
						TEXT("Placed %srenderer '%s' on imported-model placement '%s', bone '%s', using its Unity bone-local transform."),
						Pending.bStaticMesh ? TEXT("static ") : TEXT(""),
						*Pending.Renderer->RendererPath,
						*Pending.Renderer->PrefabAttachmentInstanceIdentity,
						*AttachBoneName.ToString()),
					Pending.Renderer->Source ? Pending.Renderer->Source->UnityGuid : FString(),
					Pending.Renderer->Source ? Pending.Renderer->Source->UnityPath : FString(),
					Pending.RenderAsset);
			}
			else
			{
				if (!Pending.bStaticMesh &&
					SkeletalAttachmentFailureReason.IsEmpty())
				{
					SkeletalAttachmentFailureReason = bSkeletalTargetAmbiguous
						? TEXT("more than one exact SkeletalMesh component owns the source bone")
						: TEXT("no exact SkeletalMesh component and imported bone identity were found");
				}
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					Pending.bStaticMesh
						? TEXT("StaticRendererUnityModelBoneUnresolved")
						: TEXT("RendererUnityModelBoneUnresolved"),
					Pending.bStaticMesh
						? FString::Printf(
							TEXT("Static Renderer '%s' targets imported-model placement '%s', object %s:%lld, but no unique matching component and bone were found; actor-root placement was retained."),
							*Pending.Renderer->RendererPath,
							*Pending.Renderer->PrefabAttachmentInstanceIdentity,
							*Pending.Renderer->PrefabAttachmentSourceObject.Guid,
							Pending.Renderer->PrefabAttachmentSourceObject.FileId)
						: FString::Printf(
							TEXT("Renderer '%s' targets imported-model placement '%s', object %s:%lld, but the exact SkeletalMesh attachment was skipped: %s. Actor-root placement was retained."),
							*Pending.Renderer->RendererPath,
							*Pending.Renderer->PrefabAttachmentInstanceIdentity,
							*Pending.Renderer->PrefabAttachmentSourceObject.Guid,
							Pending.Renderer->PrefabAttachmentSourceObject.FileId,
							*SkeletalAttachmentFailureReason),
					Pending.Renderer->Source ? Pending.Renderer->Source->UnityGuid : FString(),
					Pending.Renderer->Source ? Pending.Renderer->Source->UnityPath : FString(),
					Pending.RenderAsset);
			}
		}

	}

	// Each skinned component plays its Prefab pose and blend shapes from an ordinary AnimBP.
	for (const FPendingInitialState& InitialState : PendingInitialStates)
	{
		if (const USkeletalMesh* Mesh = InitialState.Component->GetSkeletalMeshAsset())
		{
			AssignUnityInitialStateAnimation(
				Context, InitialState.Component, InitialState.State, AvatarName + TEXT("_") + Mesh->GetName(),
				GetPrefabUnityGuid(Renderers), GetPrefabUnityPath(Renderers), GetPrefabAssetHash(Renderers));
		}
	}
	// The editor collects garbage after the import; one collection per Blueprint only adds time.
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
	if (Blueprint->Status == BS_Error)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("BlueprintCompileFailed"),
			TEXT("Preview Blueprint compilation failed; other completed assets are retained."), GetPrefabUnityGuid(Renderers), GetPrefabUnityPath(Renderers));
		Context.DiscardIncompleteAsset(Blueprint);
		return nullptr;
	}
	FAssetRegistryModule::AssetCreated(Blueprint);
	Package->MarkPackageDirty();

	const FString UnityGuid = GetPrefabUnityGuid(Renderers);
	const FString UnityPath = GetPrefabUnityPath(Renderers);
	AddGeneratedAsset(Context, TEXT("PreviewBlueprint"), UnityGuid, UnityPath, Blueprint);
	if (!UnityGuid.IsEmpty())
	{
		AddGuidMapping(Context, UnityGuid, UnityPath, GetPrefabAssetHash(Renderers), Blueprint);
	}
	return Blueprint;
}

TArray<UBlueprint*> CreatePreviewBlueprints(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget,
	bool& bOutOperationCanceled)
{
	TArray<UBlueprint*> Blueprints;
	if (!Context.Options.bCreatePreviewBlueprint)
	{
		EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportSkipBlueprints", "Skipping preview Blueprint creation"));
		return Blueprints;
	}

	if (Context.PrefabRenderers.Num() == 0)
	{
		if (!EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoPrefabBlueprints", "No Unity prefab renderers to convert")))
		{
			bOutOperationCanceled = true;
			return Blueprints;
		}
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityPrefabRendererMissing"),
			TEXT("Unity prefab assets were found, but no MeshRenderer or SkinnedMeshRenderer data could be resolved for preview Blueprint creation."));
		return Blueprints;
	}

	TMap<FString, TArray<int32>> RendererIndicesByPrefabGuid;
	for (int32 RendererIndex = 0; RendererIndex < Context.PrefabRenderers.Num(); ++RendererIndex)
	{
		const FUnityPrefabRendererData& Renderer = Context.PrefabRenderers[RendererIndex];
		if (Renderer.Source && Renderer.Source->Extension != TEXT("unity"))
		{
			RendererIndicesByPrefabGuid.FindOrAdd(Renderer.Source->UnityGuid).Add(RendererIndex);
		}
	}

	TArray<FString> PrefabGuids;
	RendererIndicesByPrefabGuid.GenerateKeyArray(PrefabGuids);
	PrefabGuids.Sort([&Context, &RendererIndicesByPrefabGuid](const FString& A, const FString& B)
	{
		const TArray<int32>& AIndices = RendererIndicesByPrefabGuid[A];
		const TArray<int32>& BIndices = RendererIndicesByPrefabGuid[B];
		auto ScorePrefab = [&Context](const TArray<int32>& Indices)
		{
			int32 Score = 0;
			for (int32 Index : Indices)
			{
				if (Context.PrefabRenderers.IsValidIndex(Index))
				{
					const FUnityPrefabRendererData& Renderer = Context.PrefabRenderers[Index];
					Score = FMath::Max(Score, Renderer.Score);
					if (Renderer.bPrefabHasAvatarDescriptor)
					{
						Score += 1000;
					}
				}
			}
			return Score;
		};
		return ScorePrefab(AIndices) > ScorePrefab(BIndices);
	});


	for (const FString& PrefabGuid : PrefabGuids)
	{
		const int32 PrefabIndex = PrefabGuids.IndexOfByKey(PrefabGuid);
		const float WorkPerBlueprint = WorkBudget / static_cast<float>(FMath::Max(PrefabGuids.Num(), 1));
		if (!EnterProgress(
			WorkPerBlueprint,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportBlueprintItem", "Creating preview Blueprint {0}/{1}"),
				FText::AsNumber(PrefabIndex + 1),
				FText::AsNumber(PrefabGuids.Num()))))
		{
			bOutOperationCanceled = true;
			return Blueprints;
		}

		TArray<FUnityPrefabRendererData*> Renderers;
		for (int32 RendererIndex : RendererIndicesByPrefabGuid[PrefabGuid])
		{
			if (Context.PrefabRenderers.IsValidIndex(RendererIndex))
			{
				Renderers.Add(&Context.PrefabRenderers[RendererIndex]);
			}
		}

		if (UBlueprint* Blueprint = CreatePreviewBlueprintForPrefab(Context, Renderers))
		{
			Blueprints.Add(Blueprint);
		}
	}

	return Blueprints;
}

void FinalizeDescriptor(FlilToonUnityPackageImportContext& Context)
{
	if (!Context.AvatarDescriptor)
	{
		return;
	}

	if (FUnityPrefabRendererData* Renderer = FindBestRenderer(Context))
	{
		if (Renderer->Source)
		{
			Context.AvatarDescriptor->SourcePrefabGuid = Renderer->Source->UnityGuid;
			Context.AvatarDescriptor->SourcePrefabPath = Renderer->Source->UnityPath;
		}
	}

	AddGeneratedAsset(Context, TEXT("VrcAvatarDescriptorData"), Context.AvatarDescriptor->SourcePrefabGuid, Context.AvatarDescriptor->SourcePrefabPath, Context.AvatarDescriptor);
}

}
