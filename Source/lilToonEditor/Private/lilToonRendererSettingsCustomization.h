#pragma once

#include "IDetailCustomization.h"
#include "UObject/StrongObjectPtr.h"
#include "lilToonRendererSettings.h"

/** Project Settings rows of lilToonUE: the reset arrow restores the C++ default, not the config value. */
class FlilToonRendererSettingsCustomization final : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	/** Transient settings object holding only the C++ defaults. */
	TStrongObjectPtr<UlilToonRendererSettings> NativeDefaults;
};
