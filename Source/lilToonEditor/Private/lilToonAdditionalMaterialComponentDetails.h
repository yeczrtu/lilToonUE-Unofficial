#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "Types/SlateEnums.h"
#include "UObject/WeakObjectPtr.h"

class IDetailLayoutBuilder;
class IPropertyUtilities;
class UMaterialInterface;
struct FAssetData;

class FlilToonAdditionalMaterialComponentDetails final
	: public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	TArray<FName> GatherUsedUniqueSlotNames() const;
	void RefreshDetails() const;
	bool SetMaterials(const TArray<UMaterialInterface*>& Materials) const;
	TArray<UMaterialInterface*> GetSelectedMaterials() const;
	void OnSlotSelected(TSharedPtr<FName> Slot, ESelectInfo::Type SelectInfo);
	void OnMaterialSelected(const FAssetData& AssetData, int32 MaterialIndex);

	TWeakObjectPtr<UObject> Component;
	TWeakPtr<IPropertyUtilities> PropertyUtilities;
	FName SelectedSlot = NAME_None;
	TArray<TSharedPtr<FName>> SlotOptions;
};
