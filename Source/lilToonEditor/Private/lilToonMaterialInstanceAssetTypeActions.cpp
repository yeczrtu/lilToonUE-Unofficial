#include "lilToonMaterialInstanceAssetTypeActions.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/MessageDialog.h"
#include "Styling/AppStyle.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonMaterialEditorOperations.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialInstanceEditorToolkit.h"

FText FlilToonMaterialInstanceAssetTypeActions::GetName() const
{
	return NSLOCTEXT("lilToonUE", "lilToonMaterialInstanceAssetName", "lilToon Material Instance");
}

UClass* FlilToonMaterialInstanceAssetTypeActions::GetSupportedClass() const
{
	return UlilToonMaterialInstance::StaticClass();
}

FColor FlilToonMaterialInstanceAssetTypeActions::GetTypeColor() const
{
	return FColor(74, 164, 255);
}

uint32 FlilToonMaterialInstanceAssetTypeActions::GetCategories()
{
	return AssetCategory;
}

const TArray<FText>& FlilToonMaterialInstanceAssetTypeActions::GetSubMenus() const
{
	static const TArray<FText> SubMenus
	{
		NSLOCTEXT("lilToonUE", "lilToonAssetSubMenu", "lilToon")
	};
	return SubMenus;
}

void FlilToonMaterialInstanceAssetTypeActions::GetActions(const TArray<UObject*>& InObjects, FMenuBuilder& MenuBuilder)
{
	const TArray<TWeakObjectPtr<UlilToonMaterialInstance>> MaterialInstances =
		GetTypedWeakObjectPtrs<UlilToonMaterialInstance>(InObjects);

	MenuBuilder.AddMenuEntry(
		NSLOCTEXT("lilToonUE", "lilToonMaterialInstanceCreateUEStandardMaterial", "Create / Reset UE Standard Material"),
		NSLOCTEXT(
			"lilToonUE",
			"lilToonMaterialInstanceCreateUEStandardMaterialTooltip",
			"Reapplies the current definition to this asset and its UE Standard copy, retaining their selected parents. A new UE Standard copy uses the Unlit parent."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceAssetTypeActions::ExecuteCreateUEStandardMaterial, MaterialInstances)));

	MenuBuilder.AddMenuEntry(
		NSLOCTEXT("lilToonUE", "lilToonMaterialInstanceSyncUnityAliases", "Sync From lilToon Shader Parameters"),
		NSLOCTEXT(
			"lilToonUE",
			"lilToonMaterialInstanceSyncUnityAliasesTooltip",
			"Copies common upstream lilToon shader parameters such as _MainTex, _Color, _Cutoff, and _TransparentMode into this lilToon Material Instance."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonMaterialInstanceAssetTypeActions::ExecuteSyncFromUnityAliases, MaterialInstances)));
}

void FlilToonMaterialInstanceAssetTypeActions::OpenAssetEditor(
	const TArray<UObject*>& InObjects,
	TSharedPtr<IToolkitHost> EditWithinLevelEditor)
{
	for (UObject* Object : InObjects)
	{
		if (UlilToonMaterialInstance* MaterialInstance = Cast<UlilToonMaterialInstance>(Object))
		{
			FlilToonMaterialInstanceEditorToolkit::OpenEditor(MaterialInstance, EditWithinLevelEditor);
		}
	}
}

void FlilToonMaterialInstanceAssetTypeActions::ExecuteCreateUEStandardMaterial(
	TArray<TWeakObjectPtr<UlilToonMaterialInstance>> MaterialInstances) const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	if (FMessageDialog::Open(
			EAppMsgType::YesNo,
			Localize(
				TEXT("Reapply current material parameters to the selected assets and their UE Standard copies, keeping each selected parent?"),
				TEXT("選択アセットと対応するUE Standardインスタンスの親を維持して、現在のマテリアル設定を再適用しますか？"))) != EAppReturnType::Yes)
	{
		return;
	}
	for (const TWeakObjectPtr<UlilToonMaterialInstance>& WeakMaterialInstance : MaterialInstances)
	{
		lilToon::Editor::MaterialEditorOperations::ResetUEStandardParent(WeakMaterialInstance.Get());
	}
}

void FlilToonMaterialInstanceAssetTypeActions::ExecuteSyncFromUnityAliases(
	TArray<TWeakObjectPtr<UlilToonMaterialInstance>> MaterialInstances) const
{
	using namespace lilToon::Editor::MaterialEditorLayout;
	if (FMessageDialog::Open(
			EAppMsgType::YesNo,
			Localize(
				TEXT("Overwrite matching canonical values from serialized Unity/lilToon aliases?"),
				TEXT("保存済みのUnity/lilToon aliasから一致する正規値を上書きしますか？"))) != EAppReturnType::Yes)
	{
		return;
	}
	for (const TWeakObjectPtr<UlilToonMaterialInstance>& WeakMaterialInstance : MaterialInstances)
	{
		bool bChanged = false;
		lilToon::Editor::MaterialEditorOperations::SyncFromUnityAliases(
			WeakMaterialInstance.Get(),
			bChanged);
	}
}
