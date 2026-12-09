#include "lilToonRendererSettingsCustomization.h"

#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "lilToonRendererSettings.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
/** Every setting the project config can store; these are the rows with a C++ default. */
bool IsConfigSetting(const FProperty& Property)
{
	return Property.HasAnyPropertyFlags(CPF_Config | CPF_GlobalConfig);
}

/** Whether any edited settings object holds a value other than the C++ default. */
bool DiffersFromNativeDefault(
	const TSharedPtr<IPropertyHandle>& PropertyHandle,
	const UlilToonRendererSettings& NativeDefaults)
{
	const FProperty* Property = PropertyHandle.IsValid() ? PropertyHandle->GetProperty() : nullptr;
	if (!Property)
	{
		return false;
	}
	TArray<UObject*> EditedObjects;
	PropertyHandle->GetOuterObjects(EditedObjects);
	for (const UObject* EditedObject : EditedObjects)
	{
		if (EditedObject && !Property->Identical_InContainer(EditedObject, &NativeDefaults))
		{
			return true;
		}
	}
	return false;
}
}

TSharedRef<IDetailCustomization> FlilToonRendererSettingsCustomization::MakeInstance()
{
	return MakeShared<FlilToonRendererSettingsCustomization>();
}

void FlilToonRendererSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// The settings object loads the project config over its C++ defaults, so the
	// engine's reset arrow would restore the config value. Keep a transient object
	// that holds only the C++ defaults and reset to it instead.
	if (!NativeDefaults.IsValid())
	{
		UlilToonRendererSettings* Defaults = NewObject<UlilToonRendererSettings>(
			GetTransientPackage(),
			NAME_None,
			RF_Transient);
		UlilToonRendererSettings::ApplyNativeDefaults(*Defaults);
		NativeDefaults.Reset(Defaults);
	}
	const TWeakObjectPtr<const UlilToonRendererSettings> WeakDefaults(NativeDefaults.Get());

	const UClass* SettingsClass = UlilToonRendererSettings::StaticClass();
	for (TFieldIterator<FProperty> It(SettingsClass); It; ++It)
	{
		const FProperty* Setting = *It;
		if (!IsConfigSetting(*Setting))
		{
			continue;
		}
		TSharedRef<IPropertyHandle> Handle = DetailBuilder.GetProperty(Setting->GetFName(), SettingsClass);
		IDetailPropertyRow* Row = Handle->IsValidHandle() ? DetailBuilder.EditDefaultProperty(Handle) : nullptr;
		if (!Row)
		{
			continue;
		}

		// Export without a delta object: a delta-based export writes nothing when the value
		// equals the type's zero value (false, enum entry 0, 0.0).
		FString NativeValue;
		Setting->ExportTextItem_InContainer(NativeValue, NativeDefaults.Get(), nullptr, nullptr, PPF_None);

		Row->OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateLambda([WeakDefaults](TSharedPtr<IPropertyHandle> PropertyHandle)
			{
				const UlilToonRendererSettings* Defaults = WeakDefaults.Get();
				return Defaults && DiffersFromNativeDefault(PropertyHandle, *Defaults);
			}),
			FResetToDefaultHandler::CreateLambda([NativeValue](TSharedPtr<IPropertyHandle> PropertyHandle)
			{
				if (PropertyHandle.IsValid())
				{
					PropertyHandle->SetValueFromFormattedString(NativeValue);
				}
			})));

		// Show the C++ default next to the setting's own description.
		const FText Description = Setting->GetToolTipText();
		const FText NativeText = FText::Format(
			NSLOCTEXT("lilToonUE", "RendererSettingNativeDefault", "C++ default: {0}"),
			FText::FromString(NativeValue));
		Handle->SetToolTipText(Description.IsEmptyOrWhitespace()
			? NativeText
			: FText::Format(INVTEXT("{0}\n\n{1}"), Description, NativeText));
	}
}
