#include "lilToonUnityStateComponent.h"

#include "Components/MeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "lilToonDynamicMaterial.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialInstanceParameters.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonUnityTransform.h"
#include "lilToonUnityStateValue.h"
#include "UObject/UnrealType.h"

namespace
{
bool CopyMaterialField(FlilToonMaterialDefinition& Target, const FlilToonMaterialDefinition& Source, const FString& Path, FString* CanonicalPath = nullptr)
{
	TArray<FString> Parts; Path.ParseIntoArray(Parts, TEXT("."));
	UStruct* Type = FlilToonMaterialDefinition::StaticStruct();
	void* TargetData = &Target; const void* SourceData = &Source;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		FProperty* Property = FindFProperty<FProperty>(Type, *Parts[Index]);
		if (!Property || Property->ArrayDim != 1) { return false; }
		Parts[Index] = Property->GetName();
		void* TargetValue = Property->ContainerPtrToValuePtr<void>(TargetData);
		const void* SourceValue = Property->ContainerPtrToValuePtr<void>(SourceData);
		if (Index + 1 == Parts.Num())
		{
			Property->CopyCompleteValue(TargetValue, SourceValue);
			if (CanonicalPath) { *CanonicalPath = FString::Join(Parts, TEXT(".")); }
			return true;
		}
		FStructProperty* Struct = CastField<FStructProperty>(Property);
		if (!Struct) { return false; }
		Type = Struct->Struct; TargetData = TargetValue; SourceData = SourceValue;
	}
	return false;
}

FTransform MergeTransform(const FTransform& Current, const FTransform& Value, uint8 PositionMask, uint8 RotationMask, uint8 ScaleMask)
{
	FVector P = Current.GetTranslation(), S = Current.GetScale3D(); FQuat Q = Current.GetRotation();
	const FVector NewP = Value.GetTranslation(), NewS = Value.GetScale3D(); const FQuat NewQ = Value.GetRotation();
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (PositionMask & (1 << Axis)) { P[Axis] = NewP[Axis]; }
		if (ScaleMask & (1 << Axis)) { S[Axis] = NewS[Axis]; }
	}
	if (RotationMask)
	{
		double* Components[] = {&Q.X, &Q.Y, &Q.Z, &Q.W};
		const double Values[] = {NewQ.X, NewQ.Y, NewQ.Z, NewQ.W};
		for (int32 Axis = 0; Axis < 4; ++Axis) { if (RotationMask & (1 << Axis)) { *Components[Axis] = Values[Axis]; } }
		if (Q.SizeSquared() <= UE_SMALL_NUMBER) { Q = Current.GetRotation(); }
		Q.Normalize();
	}
	return FTransform(Q, P, S);
}

bool ConvertUnityTransformWrite(const FlilToonUnityStateTarget& Target, const FlilToonUnityStateWrite& Write,
	const FTransform& Current, FTransform& Out, uint8& OutPositionMask, uint8& OutScaleMask)
{
	if (!Target.bHasTransformMapping) { return false; }
	const FVector Columns[] = {Target.PositionFromUnityX, Target.PositionFromUnityY, Target.PositionFromUnityZ};
	const FVector Delta = Current.GetTranslation() - Target.ComponentReferenceTransform.GetTranslation();
	FVector P = Target.UnityReferenceTransform.GetTranslation(), S = Target.UnityReferenceTransform.GetScale3D();
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Columns[Axis].SizeSquared() <= UE_SMALL_NUMBER) { return false; }
		P[Axis] += FVector::DotProduct(Delta, Columns[Axis]) / Columns[Axis].SizeSquared();
		const int32 Source = Target.ScaleComponentFromUnity[Axis];
		if (Source < 0 || Source > 2) { return false; }
		if (FMath::Abs(Target.ScaleFromUnity[Axis]) > UE_SMALL_NUMBER) { S[Source] = Current.GetScale3D()[Axis] / Target.ScaleFromUnity[Axis]; }
		else
		{
			if (FMath::Abs(Target.ComponentReferenceTransform.GetScale3D()[Axis]) <= UE_SMALL_NUMBER || FMath::Abs(S[Source]) <= UE_SMALL_NUMBER) { return false; }
			S[Source] *= Current.GetScale3D()[Axis] / Target.ComponentReferenceTransform.GetScale3D()[Axis];
		}
		if (Write.ScaleMask & (1 << Source)) { OutScaleMask |= 1 << Axis; }
		for (int32 Dest = 0; Dest < 3; ++Dest) { if ((Write.PositionMask & (1 << Axis)) && FMath::Abs(Columns[Axis][Dest]) > UE_SMALL_NUMBER) { OutPositionMask |= 1 << Dest; } }
	}
	const FQuat Basis = Target.RotationBasis;
	const FQuat Q = Basis.Inverse() * Current.GetRotation() * Target.ComponentReferenceTransform.GetRotation().Inverse() * Basis * Target.UnityReferenceTransform.GetRotation();
	FTransform Unity = MergeTransform(FTransform(Q.GetNormalized(), P, S), Write.LocalTransform, Write.PositionMask, Write.RotationMask, Write.ScaleMask);
	if (Write.EulerMask && !Write.RotationMask)
	{
		if (Write.RotationOrder < 0 || Write.RotationOrder > 5) { return false; }
		if (Write.EulerMask != 7 && !UE::lilToon::Unity::HasUniqueEulerDecomposition(Q, Write.RotationOrder)) { return false; }
		FVector Angles = UE::lilToon::Unity::EulerAnglesFromQuaternion(Q, Write.RotationOrder);
		for (int32 Axis = 0; Axis < 3; ++Axis) { if (Write.EulerMask & (1 << Axis)) { Angles[Axis] = Write.LocalEulerAngles[Axis]; } }
		Unity.SetRotation(UE::lilToon::Unity::QuaternionFromEulerAngles(Angles, Write.RotationOrder));
	}
	const FVector NewDelta = Unity.GetTranslation() - Target.UnityReferenceTransform.GetTranslation();
	P = Target.ComponentReferenceTransform.GetTranslation() + Columns[0] * NewDelta.X + Columns[1] * NewDelta.Y + Columns[2] * NewDelta.Z;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const int32 Source = Target.ScaleComponentFromUnity[Axis];
		S[Axis] = FMath::Abs(Target.ScaleFromUnity[Axis]) > UE_SMALL_NUMBER
			? Target.ScaleFromUnity[Axis] * Unity.GetScale3D()[Source]
			: Target.ComponentReferenceTransform.GetScale3D()[Axis] * Unity.GetScale3D()[Source] / Target.UnityReferenceTransform.GetScale3D()[Source];
	}
	const FQuat Rotation = Basis * Unity.GetRotation() * Target.UnityReferenceTransform.GetRotation().Inverse() * Basis.Inverse() * Target.ComponentReferenceTransform.GetRotation();
	Out = FTransform(Rotation.GetNormalized(), P, S);
	return !Out.ContainsNaN();
}
}

USceneComponent* UlilToonUnityStateComponent::ResolveComponent(FName Name) const
{
	if (!GetOwner()) { return nullptr; }
	TInlineComponentArray<USceneComponent*> Components(GetOwner());
	USceneComponent* Found = nullptr;
	for (USceneComponent* Component : Components)
	{
		if (Component->GetFName() != Name) { continue; }
		if (Found) { return nullptr; }
		Found = Component;
	}
	return Found;
}

FlilToonUnityStateRestore& UlilToonUnityStateComponent::Capture(USceneComponent* Component, int32 Slot)
{
	for (auto& Record : Restore) { if (Record.Component == Component && Record.MaterialSlot == Slot) { return Record; } }
	auto& Record = Restore.AddDefaulted_GetRef();
	Record.Component = Component; Record.MaterialSlot = Slot;
	Record.Transform = Component->GetRelativeTransform(); Record.bVisible = Component->IsVisible(); Record.bHiddenInGame = Component->bHiddenInGame;
	return Record;
}

void UlilToonUnityStateComponent::CaptureMaterialReference(FlilToonUnityStateRestore& Record, UMeshComponent* Mesh)
{
	if (Record.bMaterialReferenceTouched) { return; }
	Record.bMaterialReferenceTouched = true;
	Record.Material = Mesh->GetMaterial(Record.MaterialSlot);
	if (const auto* Skeletal = Cast<UlilToonSkeletalMeshComponent>(Mesh))
	{
		// Dedicated rendering must restore its authored source, not an editor preview
		// MID. UE Standard keeps its existing current-material restoration contract.
		if (Skeletal->GetRenderPath() == ElilToonRenderPath::DedicatedReference)
		{
			Record.Material = Skeletal->GetSourceMaterialForState(Record.MaterialSlot);
		}
		Record.ReferenceDynamicMaterial = Skeletal->GetDynamicMaterialOverride(Record.MaterialSlot);
	}
}

void UlilToonUnityStateComponent::UpdateVisibility(const FlilToonUnityStateTarget& Target, USceneComponent* Component)
{
	const FString RendererKey = Target.Path + TEXT(":") + LexToString(Target.ClassId);
	const bool* RendererValue = RendererOverrides.Find(RendererKey);
	if (!RendererValue && bControllerSession) { RendererValue = ControllerRendererOverrides.Find(RendererKey); }
	bool bVisible = RendererValue ? *RendererValue : Target.bInitiallyRendererEnabled;
	for (const auto& Node : Target.Hierarchy)
	{
		const bool* Active = ActiveOverrides.Find(Node.Path);
		if (!Active && bControllerSession) { Active = ControllerActiveOverrides.Find(Node.Path); }
		bVisible &= Active ? *Active : Node.bInitiallyActive;
	}
	bool bInitiallyVisible = Target.bInitiallyRendererEnabled;
	for (const auto& Node : Target.Hierarchy) { bInitiallyVisible &= Node.bInitiallyActive; }
	if (auto* Mesh = Cast<UMeshComponent>(Component); Mesh && bVisible && !bInitiallyVisible && Target.InitialVisibilityMaterial)
	{
		for (const auto& Pair : Target.VisibleMaterials)
		{
			if (Mesh->GetMaterial(Pair.Key) != Target.InitialVisibilityMaterial) { continue; }
			auto& Record = Capture(Component, Pair.Key);
			if (!Record.bMaterialReferenceTouched)
			{
				CaptureMaterialReference(Record, Mesh); Mesh->SetMaterial(Pair.Key, Pair.Value);
			}
		}
	}
	if (Target.VisibilityMaterialSlots.IsEmpty())
	{
		Capture(Component).bVisibilityTouched = true;
		Component->SetVisibility(bVisible, false); Component->SetHiddenInGame(!bVisible, false);
	}
	else if (auto* Mesh = Cast<USkinnedMeshComponent>(Component); Mesh && Mesh->GetSkinnedAsset())
	{
		auto* lilToonMesh = Cast<UlilToonSkeletalMeshComponent>(Mesh);
		for (int32 Slot : Target.VisibilityMaterialSlots)
		{
			auto& Record = Capture(Component, Slot);
			for (int32 Lod = 0; Lod < Mesh->GetSkinnedAsset()->GetLODNum(); ++Lod)
			{
				if (!Record.MaterialVisibilityByLod.Contains(Lod)) { Record.MaterialVisibilityByLod.Add(Lod, Mesh->IsMaterialSectionShown(Slot, Lod)); }
				Mesh->ShowMaterialSection(Slot, INDEX_NONE, bVisible, Lod);
			}
			// As in Unity, the Renderer's additional materials appear and disappear with it,
			// including those of a Renderer that was hidden when imported. While the Renderer has
			// its initial visibility they keep the imported or UE-set one, like the material swap
			// above: the import also hides a Renderer whose GameObject and Renderer are enabled
			// but which draws another mesh.
			if (lilToonMesh && lilToonMesh->HasAdditionalMaterialBindingForSlot(Slot))
			{
				if (!Record.bAdditionalMaterialVisibilityTouched)
				{
					Record.bAdditionalMaterialVisibilityTouched = true;
					Record.AdditionalMaterialVisibility = lilToonMesh->GetAdditionalMaterialStateVisibility(Slot);
				}
				lilToonMesh->SetAdditionalMaterialStateVisibility(
					Slot, bVisible != bInitiallyVisible ? TOptional<bool>(bVisible) : TOptional<bool>());
			}
		}
		// A combined component may initially be hidden because every owner was inactive.
		bool bAnyVisible = false;
		for (const auto& Other : Targets)
		{
			if (Other.ComponentName != Target.ComponentName || Other.ClassId == 4) { continue; }
			const bool* Enabled = RendererOverrides.Find(Other.Path + TEXT(":") + LexToString(Other.ClassId));
			if (!Enabled && bControllerSession) { Enabled = ControllerRendererOverrides.Find(Other.Path + TEXT(":") + LexToString(Other.ClassId)); }
			bool bOtherVisible = Enabled ? *Enabled : Other.bInitiallyRendererEnabled;
			for (const auto& Node : Other.Hierarchy)
			{
				const bool* Active = ActiveOverrides.Find(Node.Path);
				if (!Active && bControllerSession) { Active = ControllerActiveOverrides.Find(Node.Path); }
				bOtherVisible &= Active ? *Active : Node.bInitiallyActive;
			}
			bAnyVisible |= bOtherVisible;
		}
		Capture(Component).bVisibilityTouched = true;
		Component->SetVisibility(bAnyVisible, false); Component->SetHiddenInGame(!bAnyVisible, false);
	}
}

bool UlilToonUnityStateComponent::ApplyStatePreset(const UlilToonUnityStatePreset* Preset)
{
	UnresolvedWrites.Reset();
	if (!Preset || !GetOwner()) { return false; }
	if (!Preset->TargetPrefabGuids.IsEmpty() && !Preset->TargetPrefabGuids.Contains(SourcePrefabGuid))
	{
		UnresolvedWrites.Add(TEXT("This preset's Animator owner does not match the receiving prefab.")); return false;
	}
	// Rebase controller restoration before a manual edit. On the next Animator
	// frame its managed values can be applied again without capturing its own output.
	RestoreControllerStateOnly();
	return ApplyWrites(Preset->Writes);
}

bool UlilToonUnityStateComponent::ApplyWrites(TConstArrayView<FlilToonUnityStateWrite> Writes, TArray<FlilToonUnityStateWrite>* OutFailedWrites)
{
	check(IsInGameThread());
	UnresolvedWrites.Reset();
	if (!GetOwner())
	{
		if (OutFailedWrites) { OutFailedWrites->Append(Writes.GetData(), Writes.Num()); }
		return false;
	}
	for (const auto& Write : Writes)
	{
		if (Write.ScriptFileId != 0 || !Write.ScriptGuid.IsEmpty())
		{
			UnresolvedWrites.Add(Write.Path + TEXT(": unsupported script binding"));
			if (OutFailedWrites) { OutFailedWrites->Add(Write); }
			continue;
		}
		// Any diagnostic for this write marks it failed, even when another target already changed.
		bool bApplied = false, bFailed = false;
		for (const auto& Target : Targets)
		{
			const bool bHierarchy = Write.Kind == ElilToonUnityStateWriteKind::GameObjectActive &&
				Target.Hierarchy.ContainsByPredicate([&](const auto& Node) { return Node.Path.Equals(Write.Path, ESearchCase::CaseSensitive); });
			if (!bHierarchy && (!Target.Path.Equals(Write.Path, ESearchCase::CaseSensitive) || Target.ClassId != Write.ClassId)) { continue; }
			USceneComponent* Component = ResolveComponent(Target.ComponentName);
			if (!Component) { UnresolvedWrites.AddUnique(Target.Path + TEXT(": receiving component is missing or ambiguous")); bFailed = true; continue; }
			switch (Write.Kind)
			{
			case ElilToonUnityStateWriteKind::GameObjectActive:
				ActiveOverrides.Add(Write.Path, Write.bEnabled); UpdateVisibility(Target, Component); bApplied = true; break;
			case ElilToonUnityStateWriteKind::RendererEnabled:
				RendererOverrides.Add(Target.Path + TEXT(":") + LexToString(Target.ClassId), Write.bEnabled);
				UpdateVisibility(Target, Component); bApplied = true; break;
			case ElilToonUnityStateWriteKind::LocalTransform:
			{
				uint8 PositionMask = Write.PositionMask, ScaleMask = Write.ScaleMask;
				FTransform Value = Write.LocalTransform;
				if (Write.bUnityLocalTransform)
				{
					PositionMask = ScaleMask = 0;
					if (!ConvertUnityTransformWrite(Target, Write, Component->GetRelativeTransform(), Value, PositionMask, ScaleMask)) { break; }
				}
				auto& Record = Capture(Component);
				const uint8 RotationMask = Write.RotationMask || Write.EulerMask ? 15 : 0;
				Record.PositionMask |= PositionMask; Record.RotationMask |= RotationMask; Record.ScaleMask |= ScaleMask;
				Component->SetRelativeTransform(MergeTransform(Component->GetRelativeTransform(), Value, PositionMask, RotationMask, ScaleMask));
				bApplied = true; break;
			}
			case ElilToonUnityStateWriteKind::MaterialReference:
			case ElilToonUnityStateWriteKind::MaterialParameters:
			{
				auto* Mesh = Cast<UMeshComponent>(Component);
				if (!Mesh) { break; }
				TArray<int32> Slots;
				if (Write.MaterialIndex == INDEX_NONE && Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters) { Slots = Target.MaterialSlots; }
				else if (Target.MaterialSlots.IsValidIndex(Write.MaterialIndex)) { Slots.Add(Target.MaterialSlots[Write.MaterialIndex]); }
				bool bAllApplied = !Slots.IsEmpty();
				for (int32 Slot : Slots)
				{
					if (Slot < 0 || Slot >= Mesh->GetNumMaterials()) { bAllApplied = false; continue; }
					if (Write.Kind == ElilToonUnityStateWriteKind::MaterialReference)
					{
						if (Write.bUnityNullMaterial && !Write.Material) { bAllApplied = false; continue; }
						auto& Record = Capture(Component, Slot);
						CaptureMaterialReference(Record, Mesh);
						Record.InstanceMaterial = nullptr; Record.RuntimeMaterial = nullptr;
						Mesh->SetMaterial(Slot, Write.Material); continue;
					}
					// Validate the complete field mask before creating or mutating an override.
					FlilToonMaterialDefinition Probe;
					bool bValid = !Write.MaterialFields.IsEmpty();
					TArray<FString> WrittenFields;
					for (const FString& Field : Write.MaterialFields)
					{
						FString CanonicalPath;
						if (!CopyMaterialField(Probe, Write.MaterialValues, Field, &CanonicalPath)) { bValid = false; break; }
						WrittenFields.Add(MoveTemp(CanonicalPath));
					}
					if (!bValid) { bAllApplied = false; continue; }
					auto& Record = Capture(Component, Slot);
					auto* Skeletal = Cast<UlilToonSkeletalMeshComponent>(Mesh);
					auto* Dynamic = Skeletal ? Skeletal->CreateDynamicMaterialOverride(Slot) : nullptr;
					if (!Dynamic && (!Record.InstanceMaterial || !Record.RuntimeMaterial))
					{
						// Keep the actor-owned definition in the parent chain for controller
						// defaults and dedicated static rendering. A MID publishes its standard
						// shader parameters in packaged builds as well as in the editor.
						UMaterialInterface* SourceMaterial = Mesh->GetMaterial(Slot);
						const auto* Parent = UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial);
						if (Parent)
						{
							auto* InstanceMaterial = UlilToonMaterialInstance::CreateUEStandardRuntimeInstance(this, SourceMaterial);
							if (InstanceMaterial)
							{
								if (auto* RuntimeMaterial = UMaterialInstanceDynamic::Create(InstanceMaterial, this))
								{
									RuntimeMaterial->SetFlags(RF_Transient);
									if (auto* SourceMID = Cast<UMaterialInstanceDynamic>(SourceMaterial))
									{
										RuntimeMaterial->CopyParameterOverrides(SourceMID);
									}
									InstanceMaterial->UEStandardRuntimeParameterOverrides = RuntimeMaterial;
									Record.InstanceMaterial = InstanceMaterial;
									Record.RuntimeMaterial = RuntimeMaterial;
								}
							}
						}
					}
					if (!Dynamic && (!Record.InstanceMaterial || !Record.RuntimeMaterial)) { bAllApplied = false; continue; }
					FlilToonMaterialDefinition Definition = Dynamic ? Dynamic->GetMaterialDefinition() : Record.InstanceMaterial->GetMaterialDefinition();
					const FlilToonMaterialDefinition PreviousDefinition = Definition;
					for (const FString& Field : WrittenFields) { CopyMaterialField(Definition, Write.MaterialValues, Field); }
					if (Dynamic)
					{
						auto* Parameters = Record.DynamicMaterials.FindByPredicate(
							[Dynamic](const auto& Saved) { return Saved.Material == Dynamic; });
						if (!Parameters)
						{
							Parameters = &Record.DynamicMaterials.AddDefaulted_GetRef();
							Parameters->Material = Dynamic; Parameters->Definition = PreviousDefinition;
						}
						for (const FString& Field : WrittenFields) { Parameters->Fields.AddUnique(Field); }
						Dynamic->SetMaterialDefinition(Definition);
					}
					else
					{
						// UE Standard playback still owns a temporary slot replacement.
						CaptureMaterialReference(Record, Mesh);
						Record.InstanceMaterial->SetMaterialDefinition(Definition);
						lilToon::UEStandardParameters::ApplyChanges(Record.RuntimeMaterial, PreviousDefinition,
							Record.InstanceMaterial->GetMaterialDefinitionRef(), WrittenFields);
						// Keep a direct skeletal source so switching back to dedicated rendering
						// remains eligible. Its preview MID copies the associated runtime overrides.
						// Reinstall either source so existing preview MIDs receive the latest values.
						if (Skeletal) { Mesh->SetMaterial(Slot, Record.InstanceMaterial); }
						else { Mesh->SetMaterial(Slot, Record.RuntimeMaterial); }
					}
				}
				bApplied |= bAllApplied;
				if (!bAllApplied) { UnresolvedWrites.AddUnique(Write.Path + TEXT(": material write was not applied to every target slot")); bFailed = true; }
				break;
			}
			}
		}
		if (!bApplied) { UnresolvedWrites.Add(Write.Path + TEXT(" [") + LexToString(Write.ClassId) + TEXT("] ") + Write.Property); bFailed = true; }
		if (bFailed && OutFailedWrites) { OutFailedWrites->Add(Write); }
	}
	return UnresolvedWrites.IsEmpty();
}

void UlilToonUnityStateComponent::ResetAppliedState()
{
	if (!bControllerSession) { RestoreControllerStateOnly(); }
	for (auto& Record : Restore)
	{
		USceneComponent* Component = Record.Component;
		if (!IsValid(Component)) { continue; }
		if (Record.PositionMask || Record.RotationMask || Record.ScaleMask)
		{
			Component->SetRelativeTransform(MergeTransform(Component->GetRelativeTransform(), Record.Transform,
				Record.PositionMask, Record.RotationMask ? 15 : 0, Record.ScaleMask));
		}
		if (Record.bVisibilityTouched) { Component->SetVisibility(Record.bVisible, false); Component->SetHiddenInGame(Record.bHiddenInGame, false); }
		for (const auto& Parameters : Record.DynamicMaterials)
		{
			if (!IsValid(Parameters.Material)) { continue; }
			// Restore this exact object, including when a later reference write detached
			// it. An externally installed replacement must never receive these fields.
			FlilToonMaterialDefinition Definition = Parameters.Material->GetMaterialDefinition();
			for (const FString& Field : Parameters.Fields) { CopyMaterialField(Definition, Parameters.Definition, Field); }
			Parameters.Material->SetMaterialDefinition(Definition);
		}
		if (auto* Mesh = Cast<UMeshComponent>(Component); Mesh && Record.bMaterialReferenceTouched)
		{
			Mesh->SetMaterial(Record.MaterialSlot, Record.Material);
			if (auto* Skeletal = Cast<UlilToonSkeletalMeshComponent>(Mesh))
			{
				// SetMaterial cleared the replacement override. Reattach the original
				// object if there was one; its unrelated fields remain live.
				Skeletal->RestoreDynamicMaterialOverride(Record.MaterialSlot, Record.ReferenceDynamicMaterial);
			}
		}
		if (auto* Mesh = Cast<USkinnedMeshComponent>(Component))
		{
			for (const auto& Pair : Record.MaterialVisibilityByLod) { Mesh->ShowMaterialSection(Record.MaterialSlot, INDEX_NONE, Pair.Value, Pair.Key); }
		}
		if (auto* lilToonMesh = Cast<UlilToonSkeletalMeshComponent>(Component); lilToonMesh && Record.bAdditionalMaterialVisibilityTouched)
		{
			lilToonMesh->SetAdditionalMaterialStateVisibility(Record.MaterialSlot, Record.AdditionalMaterialVisibility);
		}
	}
	Restore.Reset(); ActiveOverrides.Reset(); RendererOverrides.Reset(); UnresolvedWrites.Reset();
}

void UlilToonUnityStateComponent::SwapControllerSession()
{
	Swap(Restore, ControllerRestore); Swap(ActiveOverrides, ControllerActiveOverrides);
	Swap(RendererOverrides, ControllerRendererOverrides); Swap(UnresolvedWrites, ControllerUnresolvedWrites);
}

bool UlilToonUnityStateComponent::ApplyControllerState(const TArray<FlilToonUnityStateWrite>& Writes, UObject* Owner)
{
	check(IsInGameThread());
	if (!Owner) { Owner = this; }
	ControllerChannels.RemoveAll([&](const auto& C) { return !C.Owner.IsValid() || C.Owner.Get() == Owner; });
	auto& Channel = ControllerChannels.AddDefaulted_GetRef(); Channel.Owner = Owner; Channel.Writes = Writes;
	TArray<FlilToonUnityStateWrite> Combined;
	for (const auto& C : ControllerChannels) { Combined.Append(C.Writes); }
	return ApplyCombinedControllerState(CombineLilToonUnityStateWrites(Combined));
}

bool UlilToonUnityStateComponent::ApplyCombinedControllerState(const TArray<FlilToonUnityStateWrite>& Writes)
{
	check(IsInGameThread());
	// Removed channels must release their fields (for example a layer weight
	// becoming zero). Restore the shared baseline before applying surviving channels.
	TArray<FlilToonUnityStateWrite> CurrentChannels, PreviousChannels;
	for (const auto& W : Writes) { SplitLilToonUnityStateWrite(W, CurrentChannels); }
	for (const auto& W : LastControllerWrites) { SplitLilToonUnityStateWrite(W, PreviousChannels); }
	const bool bRemoved = PreviousChannels.ContainsByPredicate([&](const auto& Old)
	{
		const FString Key = LilToonUnityStateChannelKey(Old);
		return !CurrentChannels.ContainsByPredicate([&](const auto& Current) { return LilToonUnityStateChannelKey(Current).Equals(Key, ESearchCase::CaseSensitive); });
	});
	if (bRemoved) { RestoreControllerStateOnly(); }
	TArray<FlilToonUnityStateWrite> Changed;
	for (const auto& Write : Writes)
	{
		auto SameWrite = [&](const auto& Other)
		{
			return Other.Path.Equals(Write.Path, ESearchCase::CaseSensitive) && Other.ClassId == Write.ClassId &&
				Other.Property.Equals(Write.Property, ESearchCase::CaseSensitive) && Other.Kind == Write.Kind &&
				Other.MaterialIndex == Write.MaterialIndex && Other.ScriptFileId == Write.ScriptFileId && Other.ScriptGuid == Write.ScriptGuid;
		};
		const auto* Previous = LastControllerWrites.FindByPredicate(SameWrite);
		// A write that failed last time is attempted again even when its value is unchanged.
		if (!Previous || !FlilToonUnityStateWrite::StaticStruct()->CompareScriptStruct(Previous, &Write, 0) ||
			FailedControllerWrites.ContainsByPredicate(SameWrite)) { Changed.Add(Write); }
	}
	if (Changed.IsEmpty()) { return true; }
	const bool bMaterialMayHaveChanged = Changed.ContainsByPredicate([](const auto& W)
	{
		return W.Kind == ElilToonUnityStateWriteKind::MaterialReference || W.Kind == ElilToonUnityStateWriteKind::GameObjectActive || W.Kind == ElilToonUnityStateWriteKind::RendererEnabled;
	});
	if (bMaterialMayHaveChanged)
	{
		// A reference replacement or removal of an initial visibility overlay also
		// requires the current parameter writes, even when their numeric values stayed constant.
		Changed.RemoveAll([](const auto& W) { return W.Kind == ElilToonUnityStateWriteKind::MaterialReference || W.Kind == ElilToonUnityStateWriteKind::MaterialParameters; });
		for (const auto& W : Writes) { if (W.Kind == ElilToonUnityStateWriteKind::MaterialReference || W.Kind == ElilToonUnityStateWriteKind::MaterialParameters) { Changed.Add(W); } }
	}
	TGuardValue<bool> Guard(bControllerSession, true);
	TArray<FlilToonUnityStateWrite> Failed;
	SwapControllerSession(); const bool bApplied = ApplyWrites(Changed, &Failed); SwapControllerSession();
	// A partial failure has already changed components. Cache the attempted writes so a channel
	// removed later still restores the baseline, and keep the failures pending for a retry.
	LastControllerWrites = Writes; FailedControllerWrites = MoveTemp(Failed);
	return bApplied;
}

void UlilToonUnityStateComponent::RestoreControllerStateOnly()
{
	check(IsInGameThread());
	if (bControllerSession) { return; }
	TGuardValue<bool> Guard(bControllerSession, true);
	SwapControllerSession(); ResetAppliedState(); SwapControllerSession(); LastControllerWrites.Reset(); FailedControllerWrites.Reset();
}

void UlilToonUnityStateComponent::ResetControllerState(UObject* Owner)
{
	check(IsInGameThread()); RestoreControllerStateOnly();
	if (!Owner) { ControllerChannels.Reset(); return; }
	ControllerChannels.RemoveAll([&](const auto& C) { return !C.Owner.IsValid() || C.Owner.Get() == Owner; });
	TArray<FlilToonUnityStateWrite> Combined; for (const auto& C : ControllerChannels) { Combined.Append(C.Writes); }
	ApplyCombinedControllerState(CombineLilToonUnityStateWrites(Combined));
}
