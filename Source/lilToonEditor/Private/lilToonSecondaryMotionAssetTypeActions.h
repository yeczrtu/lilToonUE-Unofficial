#pragma once

#include "AssetTypeActions_Base.h"

class UlilToonSecondaryMotionAsset;
enum class ElilToonSecondaryMotionConverter : uint8;

class FlilToonSecondaryMotionAssetTypeActions final : public FAssetTypeActions_Base
{
public:
	explicit FlilToonSecondaryMotionAssetTypeActions(EAssetTypeCategories::Type InAssetCategory)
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
	void ExecuteConvert(TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets) const;
	void ExecuteConvertToKawaiiPhysics(TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets) const;
	void ExecuteAssign(TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets, ElilToonSecondaryMotionConverter Converter) const;

	EAssetTypeCategories::Type AssetCategory;
};
