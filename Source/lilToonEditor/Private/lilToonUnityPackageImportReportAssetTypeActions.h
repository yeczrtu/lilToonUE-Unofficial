#pragma once

#include "AssetTypeActions_Base.h"

class UlilToonUnityPackageImportReport;

class FlilToonUnityPackageImportReportAssetTypeActions final : public FAssetTypeActions_Base
{
public:
	explicit FlilToonUnityPackageImportReportAssetTypeActions(EAssetTypeCategories::Type InAssetCategory)
		: AssetCategory(InAssetCategory)
	{
	}

	virtual FText GetName() const override;
	virtual UClass* GetSupportedClass() const override;
	virtual FColor GetTypeColor() const override;
	virtual uint32 GetCategories() override;
	virtual const TArray<FText>& GetSubMenus() const override;
	virtual bool HasActions(const TArray<UObject*>& InObjects) const override { return true; }
	virtual void GetActions(const TArray<UObject*>& InObjects, FMenuBuilder& MenuBuilder) override;

private:
	void ExecuteUseForSharedReferences(TArray<TWeakObjectPtr<UlilToonUnityPackageImportReport>> Reports) const;
	void ExecuteResolveNow() const;

	EAssetTypeCategories::Type AssetCategory;
};
