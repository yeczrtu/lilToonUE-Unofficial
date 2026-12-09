#include "lilToonMaterialEditorOperations.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialShared.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"

#define LOCTEXT_NAMESPACE "lilToonMaterialEditorOperations"

namespace
{
UMaterialInstanceConstant* CreateOrResetUEStandardMaterialInstance(
	UlilToonMaterialInstance* SourceMaterialInstance)
{
	if (!SourceMaterialInstance)
	{
		return nullptr;
	}

	UPackage* SourcePackage = SourceMaterialInstance->GetOutermost();
	if (!SourcePackage)
	{
		return nullptr;
	}

	const FString PackagePath = FPackageName::GetLongPackagePath(SourcePackage->GetName());
	const FString StandardAssetName = SourceMaterialInstance->GetName() + TEXT("_UEStandard");
	const FString StandardPackageName = PackagePath / StandardAssetName;
	const FString StandardObjectPath = FString::Printf(TEXT("%s.%s"), *StandardPackageName, *StandardAssetName);

	UMaterialInstanceConstant* StandardMaterialInstance =
		LoadObject<UMaterialInstanceConstant>(nullptr, *StandardObjectPath);
	bool bCreated = false;
	if (!StandardMaterialInstance)
	{
		FString Error;
		UMaterial* UEStandardParent = lilToon::Editor::LoadUEStandardParentMaterial(Error);
		if (!UEStandardParent)
		{
			return nullptr;
		}
		UPackage* StandardPackage = CreatePackage(*StandardPackageName);
		if (!StandardPackage)
		{
			return nullptr;
		}

		StandardMaterialInstance = NewObject<UMaterialInstanceConstant>(
			StandardPackage,
			*StandardAssetName,
			RF_Public | RF_Standalone | RF_Transactional);
		bCreated = StandardMaterialInstance != nullptr;
		if (StandardMaterialInstance)
		{
			StandardMaterialInstance->SetParentEditorOnly(UEStandardParent);
		}
	}

	if (!StandardMaterialInstance)
	{
		return nullptr;
	}

	StandardMaterialInstance->Modify();
	// The mesh asset's UE material retains its independently selected parent.
	UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(
		StandardMaterialInstance,
		SourceMaterialInstance->GetMaterialDefinitionRef());
	lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(StandardMaterialInstance);
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(StandardMaterialInstance);
	}
	StandardMaterialInstance->MarkPackageDirty();
	return StandardMaterialInstance;
}
}

namespace lilToon::Editor::MaterialEditorOperations
{
bool SetMaterialParent(UlilToonMaterialInstance* MaterialInstance, UMaterialInterface* Parent, FText& OutError)
{
	OutError = FText::GetEmpty();
	if (!MaterialInstance)
	{
		return false;
	}
	if (Parent && !Parent->IsA<UMaterial>() && !Parent->IsA<UMaterialInstanceConstant>())
	{
		OutError = LOCTEXT("InvalidParentType", "A material instance parent must be a Material or Material Instance Constant.");
		return false;
	}
	const UMaterialInstance* ParentInstance = Cast<UMaterialInstance>(Parent);
	if (Parent == MaterialInstance || (ParentInstance && ParentInstance->IsChildOf(MaterialInstance)))
	{
		OutError = LOCTEXT("CyclicParent", "A material instance cannot use itself or one of its children as its parent.");
		return false;
	}
	if (MaterialInstance->Parent == Parent)
	{
		return true;
	}
	const FScopedTransaction Transaction(LOCTEXT("ChangeParentTransaction", "Change lilToon Material Parent"));
	FMaterialUpdateContext UpdateContext;
	UpdateContext.AddMaterialInstance(MaterialInstance);
	FProperty* ParentProperty = FindFProperty<FProperty>(UMaterialInstance::StaticClass(),
		GET_MEMBER_NAME_CHECKED(UMaterialInstance, Parent));
	MaterialInstance->Modify();
	MaterialInstance->PreEditChange(ParentProperty);
	MaterialInstance->SetParentEditorOnly(Parent);
	FPropertyChangedEvent ChangeEvent(ParentProperty, EPropertyChangeType::ValueSet);
	MaterialInstance->PostEditChangeProperty(ChangeEvent);
	MaterialInstance->MarkPackageDirty();
	return MaterialInstance->Parent == Parent;
}

bool ResetUEStandardParent(UlilToonMaterialInstance* MaterialInstance)
{
	if (!MaterialInstance)
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("ResetUEStandardParentTransaction", "Reapply lilToon Material Parameters"));
	if (!CreateOrResetUEStandardMaterialInstance(MaterialInstance))
	{
		return false;
	}

	MaterialInstance->Modify();
	MaterialInstance->ApplyUEStandardParameterOverrides();
	lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(MaterialInstance);
	MaterialInstance->MarkPackageDirty();
	return true;
}

bool SyncFromUnityAliases(UlilToonMaterialInstance* MaterialInstance, bool& bOutChanged)
{
	bOutChanged = false;
	if (!MaterialInstance)
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("SyncUnityAliasesTransaction", "Sync lilToon Unity Aliases"));
	bOutChanged = MaterialInstance->SynclilToonParametersFromUnityAliases();
	if (!bOutChanged)
	{
		Transaction.Cancel();
	}
	return true;
}
}

#undef LOCTEXT_NAMESPACE
