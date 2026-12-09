#pragma once

#include "AssetTypeActions_Base.h"

class FlilToonMaterialInstanceAssetTypeActions final : public FAssetTypeActions_Base
{
public:
	explicit FlilToonMaterialInstanceAssetTypeActions(EAssetTypeCategories::Type InAssetCategory)
		: AssetCategory(InAssetCategory)
	{
	}

	virtual FText GetName() const override;
	virtual UClass* GetSupportedClass() const override;
	virtual FColor GetTypeColor() const override;
	virtual uint32 GetCategories() override;
	virtual const TArray<FText>& GetSubMenus() const override;
	virtual void GetActions(const TArray<UObject*>& InObjects, FMenuBuilder& MenuBuilder) override;
	virtual void OpenAssetEditor(
		const TArray<UObject*>& InObjects,
		TSharedPtr<class IToolkitHost> EditWithinLevelEditor = TSharedPtr<IToolkitHost>()) override;

private:
	void ExecuteCreateUEStandardMaterial(TArray<TWeakObjectPtr<class UlilToonMaterialInstance>> MaterialInstances) const;
	void ExecuteSyncFromUnityAliases(TArray<TWeakObjectPtr<class UlilToonMaterialInstance>> MaterialInstances) const;

	EAssetTypeCategories::Type AssetCategory;
};
