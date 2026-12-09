#include "lilToonAdditionalMaterialComponentDetails.h"

#include "AssetRegistry/AssetData.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Framework/Commands/UIAction.h"
#include "IPropertyUtilities.h"
#include "Materials/MaterialInterface.h"
#include "PropertyCustomizationHelpers.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ScopedTransaction.h"
#include "StaticMeshResources.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "lilToonAdditionalMaterialDrawBinding.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"

#define LOCTEXT_NAMESPACE "lilToonAdditionalMaterialComponentDetails"

namespace
{
TArray<FlilToonAdditionalMaterialDrawBindingInfo> GetBindingInfos(
	const UObject* Component)
{
	if (const UlilToonStaticMeshComponent* Static =
		Cast<UlilToonStaticMeshComponent>(Component))
	{
		return Static->GetAdditionalMaterialDrawBindings();
	}
	if (const UlilToonSkeletalMeshComponent* Skeletal =
		Cast<UlilToonSkeletalMeshComponent>(Component))
	{
		return Skeletal->GetAdditionalMaterialDrawBindings();
	}
	return {};
}

const FlilToonAdditionalMaterialDrawBindingInfo* FindBindingInfo(
	const TArray<FlilToonAdditionalMaterialDrawBindingInfo>& Infos,
	const FName SlotName)
{
	return Infos.FindByPredicate(
		[SlotName](const FlilToonAdditionalMaterialDrawBindingInfo& Info)
		{
			return Info.TargetMaterialSlotName == SlotName;
		});
}

FText GetSourceText(const ElilToonAdditionalMaterialBindingSource Source)
{
	return Source == ElilToonAdditionalMaterialBindingSource::UnityImport
		? LOCTEXT("SourceUnityImport", "UnityImport")
		: LOCTEXT("SourceManual", "Manual");
}

FText GetStatusText(const ElilToonAdditionalMaterialBindingStatus Status)
{
	switch (Status)
	{
	case ElilToonAdditionalMaterialBindingStatus::Resolved:
		return LOCTEXT("StatusResolved", "Resolved");
	case ElilToonAdditionalMaterialBindingStatus::Ambiguous:
		return LOCTEXT("StatusAmbiguous", "Ambiguous (draw disabled)");
	case ElilToonAdditionalMaterialBindingStatus::Stale:
		return LOCTEXT("StatusStale", "Stale (draw disabled)");
	default:
		return LOCTEXT("StatusUnresolved", "Unresolved (draw disabled)");
	}
}

template <typename MaterialArrayType>
void AddUniqueUsedSlot(
	const MaterialArrayType& Materials,
	const int32 SlotIndex,
	TSet<FName>& AmbiguousNames,
	TArray<FName>& OutNames)
{
	if (!Materials.IsValidIndex(SlotIndex))
	{
		return;
	}
	const FName SlotName = Materials[SlotIndex].MaterialSlotName;
	if (SlotName.IsNone() || AmbiguousNames.Contains(SlotName))
	{
		return;
	}
	int32 NameCount = 0;
	for (const auto& Material : Materials)
	{
		NameCount += Material.MaterialSlotName == SlotName ? 1 : 0;
	}
	if (NameCount != 1)
	{
		AmbiguousNames.Add(SlotName);
		OutNames.Remove(SlotName);
		return;
	}
	OutNames.AddUnique(SlotName);
}
}

TSharedRef<IDetailCustomization>
FlilToonAdditionalMaterialComponentDetails::MakeInstance()
{
	return MakeShared<FlilToonAdditionalMaterialComponentDetails>();
}

TArray<FName>
FlilToonAdditionalMaterialComponentDetails::GatherUsedUniqueSlotNames() const
{
	TArray<FName> Result;
	TSet<FName> AmbiguousNames;
	if (const UlilToonStaticMeshComponent* Static =
		Cast<UlilToonStaticMeshComponent>(Component.Get()))
	{
		const UStaticMesh* Mesh = Static->GetStaticMesh();
		const FStaticMeshRenderData* RenderData =
			Mesh ? Mesh->GetRenderData() : nullptr;
		if (!Mesh || !RenderData)
		{
			return Result;
		}
		for (const FStaticMeshLODResources& LOD : RenderData->LODResources)
		{
			for (const FStaticMeshSection& Section : LOD.Sections)
			{
				if (Section.NumTriangles > 0)
				{
					AddUniqueUsedSlot(
						Mesh->GetStaticMaterials(),
						Section.MaterialIndex,
						AmbiguousNames,
						Result);
				}
			}
		}
	}
	else if (const UlilToonSkeletalMeshComponent* Skeletal =
		Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
	{
		const USkeletalMesh* Mesh = Skeletal->GetSkeletalMeshAsset();
		const FSkeletalMeshRenderData* RenderData =
			Mesh ? Mesh->GetResourceForRendering() : nullptr;
		if (!Mesh || !RenderData || !RenderData->IsLODDataReady())
		{
			return Result;
		}
		for (int32 LODIndex = 0;
			 LODIndex < RenderData->LODRenderData.Num();
			 ++LODIndex)
		{
			const FSkeletalMeshLODRenderData& LOD =
				RenderData->LODRenderData[LODIndex];
			const FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(LODIndex);
			for (int32 SectionIndex = 0;
				 SectionIndex < LOD.RenderSections.Num();
				 ++SectionIndex)
			{
				const FSkelMeshRenderSection& Section =
					LOD.RenderSections[SectionIndex];
				if (Section.bDisabled || Section.NumTriangles == 0)
				{
					continue;
				}
				int32 SlotIndex = Section.MaterialIndex;
				if (LODInfo &&
					LODInfo->LODMaterialMap.IsValidIndex(SectionIndex) &&
					Mesh->IsValidMaterialIndex(
						LODInfo->LODMaterialMap[SectionIndex]))
				{
					SlotIndex = LODInfo->LODMaterialMap[SectionIndex];
				}
				AddUniqueUsedSlot(
					Mesh->GetMaterials(),
					SlotIndex,
					AmbiguousNames,
					Result);
			}
		}
	}
	Result.Sort(FNameLexicalLess());
	return Result;
}

void FlilToonAdditionalMaterialComponentDetails::CustomizeDetails(
	IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	Component.Reset();
	if (Objects.Num() == 1 &&
		(Cast<UlilToonStaticMeshComponent>(Objects[0].Get()) ||
		 Cast<UlilToonSkeletalMeshComponent>(Objects[0].Get())))
	{
		Component = Objects[0];
	}
	PropertyUtilities = DetailBuilder.GetPropertyUtilities();

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(
		TEXT("lilToon|Additional Materials"),
		LOCTEXT("Category", "lilToon Additional Materials"));
	Category.AddCustomRow(LOCTEXT("DrawMethodSearch", "Draw Method"))
	.NameContent()[SNew(STextBlock).Text(LOCTEXT("DrawMethod", "Draw Method"))]
	.ValueContent()[
		SNew(STextBlock)
		.Text(LOCTEXT("CustomRepeatedDraw", "Custom Repeated Draw"))
		.ToolTipText(LOCTEXT(
			"CustomRepeatedDrawTooltip",
			"Component-local repeated section draws. UE Overlay Material is not read or modified."))];

	if (!Component.IsValid())
	{
		Category.AddCustomRow(LOCTEXT("SingleSelectionSearch", "Selection"))
		.WholeRowContent()[
			SNew(STextBlock)
			.Text(LOCTEXT(
				"SingleSelection",
				"Select one lilToon Static or Skeletal Mesh Component to edit additional materials."))];
		return;
	}

	const TArray<FName> UsedSlots = GatherUsedUniqueSlotNames();
	SlotOptions.Reset();
	for (const FName SlotName : UsedSlots)
	{
		SlotOptions.Add(MakeShared<FName>(SlotName));
	}
	if (!UsedSlots.Contains(SelectedSlot))
	{
		const TArray<FlilToonAdditionalMaterialDrawBindingInfo> Infos =
			GetBindingInfos(Component.Get());
		SelectedSlot = !Infos.IsEmpty() && UsedSlots.Contains(
			Infos[0].TargetMaterialSlotName)
			? Infos[0].TargetMaterialSlotName
			: (!UsedSlots.IsEmpty() ? UsedSlots[0] : NAME_None);
	}

	Category.AddCustomRow(LOCTEXT("TargetSlotSearch", "Target Slot"))
	.NameContent()[SNew(STextBlock).Text(LOCTEXT("TargetSlot", "Target Slot"))]
	.ValueContent()
	.MinDesiredWidth(280.0f)
	[
		SNew(SComboBox<TSharedPtr<FName>>)
		.OptionsSource(&SlotOptions)
		.OnSelectionChanged(
			this,
			&FlilToonAdditionalMaterialComponentDetails::OnSlotSelected)
		.OnGenerateWidget_Lambda([](const TSharedPtr<FName> Item)
		{
			return SNew(STextBlock).Text(Item.IsValid()
				? FText::FromName(*Item)
				: FText::GetEmpty());
		})
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return SelectedSlot.IsNone()
					? LOCTEXT("NoUsedSlots", "No unique used slots")
					: FText::FromName(SelectedSlot);
			})
		]
	];

	const TArray<FlilToonAdditionalMaterialDrawBindingInfo> Infos =
		GetBindingInfos(Component.Get());
	const FlilToonAdditionalMaterialDrawBindingInfo* Info =
		FindBindingInfo(Infos, SelectedSlot);
	const FText StateText = Info
		? FText::Format(
			LOCTEXT("StateFormat", "{0} | {1} | UE override: {2}"),
			GetSourceText(Info->Source),
			GetStatusText(Info->Status),
			Info->bHasUEOverride || Info->bHasVisibilityOverride ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No"))
		: LOCTEXT("NoBinding", "No binding (Add creates a Manual binding)");
	Category.AddCustomRow(LOCTEXT("StateSearch", "State"))
	.NameContent()[SNew(STextBlock).Text(LOCTEXT("State", "State"))]
	.ValueContent()[SNew(STextBlock).Text(StateText)];

	// Only a SkeletalMesh binding can follow a hidden Renderer of a combined Unity model.
	if (Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
	{
		Category.AddCustomRow(LOCTEXT("VisibleSearch", "Visible"))
		.NameContent()[SNew(STextBlock).Text(LOCTEXT("Visible", "Visible"))]
		.ValueContent()
		[
			SNew(SCheckBox)
			.IsEnabled(Info != nullptr)
			.ToolTipText(LOCTEXT(
				"VisibleTooltip",
				"Shows or hides this slot's additional materials. Imported bindings start from the Unity Renderer's visibility; Reset to Imported returns to it. A hidden material section hides its additional materials too."))
			.IsChecked(Info && Info->bVisible
				? ECheckBoxState::Checked
				: ECheckBoxState::Unchecked)
			.OnCheckStateChanged_Lambda([this](const ECheckBoxState State)
			{
				const FScopedTransaction Transaction(
					LOCTEXT("SetAdditionalMaterialsVisible", "Change Additional Material Visibility"));
				if (UlilToonSkeletalMeshComponent* Skeletal =
					Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
				{
					Skeletal->SetAdditionalMaterialsVisibleForSlot(
						SelectedSlot, State == ECheckBoxState::Checked);
				}
				RefreshDetails();
			})
		];
	}

	TSharedRef<SVerticalBox> MaterialList = SNew(SVerticalBox);
	const TArray<UMaterialInterface*> Materials = GetSelectedMaterials();
	for (int32 MaterialIndex = 0;
		 MaterialIndex < Materials.Num();
		 ++MaterialIndex)
	{
		const FString ObjectPath = Materials[MaterialIndex]
			? FSoftObjectPath(Materials[MaterialIndex]).ToString()
			: FString();
		MaterialList->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UMaterialInterface::StaticClass())
				.ObjectPath(ObjectPath)
				.OnObjectChanged_Lambda(
					[this, MaterialIndex](const FAssetData& AssetData)
					{
						OnMaterialSelected(AssetData, MaterialIndex);
					})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("MoveUp", "Up"))
				.IsEnabled(MaterialIndex > 0)
				.OnClicked_Lambda([this, MaterialIndex]()
				{
					const FScopedTransaction Transaction(
						LOCTEXT("MoveAdditionalMaterial", "Move Additional Material"));
					if (UlilToonStaticMeshComponent* Static =
						Cast<UlilToonStaticMeshComponent>(Component.Get()))
					{
						Static->MoveAdditionalMaterialBinding(
							SelectedSlot, MaterialIndex, MaterialIndex - 1);
					}
					else if (UlilToonSkeletalMeshComponent* Skeletal =
						Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
					{
						Skeletal->MoveAdditionalMaterialBinding(
							SelectedSlot, MaterialIndex, MaterialIndex - 1);
					}
					RefreshDetails();
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("MoveDown", "Down"))
				.IsEnabled(MaterialIndex + 1 < Materials.Num())
				.OnClicked_Lambda([this, MaterialIndex]()
				{
					const FScopedTransaction Transaction(
						LOCTEXT("MoveAdditionalMaterial", "Move Additional Material"));
					if (UlilToonStaticMeshComponent* Static =
						Cast<UlilToonStaticMeshComponent>(Component.Get()))
					{
						Static->MoveAdditionalMaterialBinding(
							SelectedSlot, MaterialIndex, MaterialIndex + 1);
					}
					else if (UlilToonSkeletalMeshComponent* Skeletal =
						Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
					{
						Skeletal->MoveAdditionalMaterialBinding(
							SelectedSlot, MaterialIndex, MaterialIndex + 1);
					}
					RefreshDetails();
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Remove", "Remove"))
				.OnClicked_Lambda([this, MaterialIndex]()
				{
					TArray<UMaterialInterface*> Updated = GetSelectedMaterials();
					if (Updated.IsValidIndex(MaterialIndex))
					{
						Updated.RemoveAt(MaterialIndex);
						const FScopedTransaction Transaction(
							LOCTEXT("RemoveAdditionalMaterial", "Remove Additional Material"));
						SetMaterials(Updated);
					}
					RefreshDetails();
					return FReply::Handled();
				})
			]
		];
	}
	Category.AddCustomRow(LOCTEXT("MaterialsSearch", "Additional Materials"))
	.NameContent()[SNew(STextBlock).Text(LOCTEXT("Materials", "Additional Materials"))]
	.ValueContent().MinDesiredWidth(520.0f)[MaterialList];

	Category.AddCustomRow(LOCTEXT("ActionsSearch", "Actions"))
	.WholeRowContent()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Add", "Add Material"))
			.IsEnabled(!SelectedSlot.IsNone())
			.OnClicked_Lambda([this]()
			{
				TArray<UMaterialInterface*> Updated = GetSelectedMaterials();
				Updated.Add(nullptr);
				const FScopedTransaction Transaction(
					LOCTEXT("AddAdditionalMaterial", "Add Additional Material"));
				SetMaterials(Updated);
				RefreshDetails();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Clear", "Remove All"))
			.IsEnabled(Info != nullptr)
			.OnClicked_Lambda([this]()
			{
				const FScopedTransaction Transaction(
					LOCTEXT("ClearAdditionalMaterials", "Remove All Additional Materials"));
				if (UlilToonStaticMeshComponent* Static =
					Cast<UlilToonStaticMeshComponent>(Component.Get()))
				{
					Static->ClearAdditionalMaterialsForSlot(SelectedSlot);
				}
				else if (UlilToonSkeletalMeshComponent* Skeletal =
					Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
				{
					Skeletal->ClearAdditionalMaterialsForSlot(SelectedSlot);
				}
				RefreshDetails();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Reset", "Reset to Imported"))
			.IsEnabled(Info && Info->Source ==
				ElilToonAdditionalMaterialBindingSource::UnityImport)
			.OnClicked_Lambda([this]()
			{
				const FScopedTransaction Transaction(
					LOCTEXT("ResetAdditionalMaterials", "Reset Additional Materials to Imported"));
				if (UlilToonStaticMeshComponent* Static =
					Cast<UlilToonStaticMeshComponent>(Component.Get()))
				{
					Static->ResetAdditionalMaterialsForSlotToImported(SelectedSlot);
				}
				else if (UlilToonSkeletalMeshComponent* Skeletal =
					Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
				{
					Skeletal->ResetAdditionalMaterialsForSlotToImported(SelectedSlot);
				}
				RefreshDetails();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Rebind", "Rebind"))
			.IsEnabled(Info != nullptr)
			.OnClicked_Lambda([this]()
			{
				const FScopedTransaction Transaction(
					LOCTEXT("RebindAdditionalMaterials", "Rebind Additional Material Slot"));
				if (UlilToonStaticMeshComponent* Static =
					Cast<UlilToonStaticMeshComponent>(Component.Get()))
				{
					Static->RebindAdditionalMaterialSlot(SelectedSlot);
				}
				else if (UlilToonSkeletalMeshComponent* Skeletal =
					Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
				{
					Skeletal->RebindAdditionalMaterialSlot(SelectedSlot);
				}
				RefreshDetails();
				return FReply::Handled();
			})
		]
	];

	Category.AddCustomRow(LOCTEXT("KeepOverrideSearch", "Keep UE Override"))
	.NameContent()[SNew(STextBlock).Text(LOCTEXT("KeepOverride", "Keep UE Override on Reimport"))]
	.ValueContent()
	[
		SNew(SCheckBox)
		.IsEnabled(Info && Info->Source ==
			ElilToonAdditionalMaterialBindingSource::UnityImport)
		.IsChecked(Info && Info->bKeepUEOverrideOnReimport
			? ECheckBoxState::Checked
			: ECheckBoxState::Unchecked)
		.OnCheckStateChanged_Lambda([this](const ECheckBoxState State)
		{
			const FScopedTransaction Transaction(
				LOCTEXT("KeepAdditionalOverride", "Change Additional Material Reimport Policy"));
			const bool bKeep = State == ECheckBoxState::Checked;
			if (UlilToonStaticMeshComponent* Static =
				Cast<UlilToonStaticMeshComponent>(Component.Get()))
			{
				Static->SetKeepUEOverrideOnReimport(SelectedSlot, bKeep);
			}
			else if (UlilToonSkeletalMeshComponent* Skeletal =
				Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
			{
				Skeletal->SetKeepUEOverrideOnReimport(SelectedSlot, bKeep);
			}
			RefreshDetails();
		})
	];
}

void FlilToonAdditionalMaterialComponentDetails::RefreshDetails() const
{
	if (const TSharedPtr<IPropertyUtilities> Utilities =
		PropertyUtilities.Pin())
	{
		Utilities->ForceRefresh();
	}
}

bool FlilToonAdditionalMaterialComponentDetails::SetMaterials(
	const TArray<UMaterialInterface*>& Materials) const
{
	if (SelectedSlot.IsNone())
	{
		return false;
	}
	if (UlilToonStaticMeshComponent* Static =
		Cast<UlilToonStaticMeshComponent>(Component.Get()))
	{
		return Static->SetAdditionalMaterialsForSlot(SelectedSlot, Materials);
	}
	if (UlilToonSkeletalMeshComponent* Skeletal =
		Cast<UlilToonSkeletalMeshComponent>(Component.Get()))
	{
		return Skeletal->SetAdditionalMaterialsForSlot(SelectedSlot, Materials);
	}
	return false;
}

TArray<UMaterialInterface*>
FlilToonAdditionalMaterialComponentDetails::GetSelectedMaterials() const
{
	TArray<UMaterialInterface*> Result;
	const TArray<FlilToonAdditionalMaterialDrawBindingInfo> Infos =
		GetBindingInfos(Component.Get());
	if (const FlilToonAdditionalMaterialDrawBindingInfo* Info =
		FindBindingInfo(Infos, SelectedSlot))
	{
		Result.Reserve(Info->EffectiveMaterials.Num());
		for (UMaterialInterface* Material : Info->EffectiveMaterials)
		{
			Result.Add(Material);
		}
	}
	return Result;
}

void FlilToonAdditionalMaterialComponentDetails::OnSlotSelected(
	const TSharedPtr<FName> Slot,
	ESelectInfo::Type SelectInfo)
{
	(void)SelectInfo;
	SelectedSlot = Slot.IsValid() ? *Slot : NAME_None;
	RefreshDetails();
}

void FlilToonAdditionalMaterialComponentDetails::OnMaterialSelected(
	const FAssetData& AssetData,
	const int32 MaterialIndex)
{
	TArray<UMaterialInterface*> Updated = GetSelectedMaterials();
	if (!Updated.IsValidIndex(MaterialIndex))
	{
		return;
	}
	Updated[MaterialIndex] = Cast<UMaterialInterface>(AssetData.GetAsset());
	const FScopedTransaction Transaction(
		LOCTEXT("SetAdditionalMaterial", "Set Additional Material"));
	SetMaterials(Updated);
	RefreshDetails();
}

#undef LOCTEXT_NAMESPACE
