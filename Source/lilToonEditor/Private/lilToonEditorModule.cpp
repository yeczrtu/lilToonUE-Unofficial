#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UnitySceneSaveCoordinator.h"
#include "lilToonAdditionalMaterialComponentDetails.h"
#include "lilToonAudioLinkSource.h"
#include "lilToonAudioLinkSourceDetails.h"
#include "lilToonMaterialInstanceAssetTypeActions.h"
#include "lilToonRendererSettings.h"
#include "lilToonRendererSettingsCustomization.h"
#include "lilToonSecondaryMotionAssetTypeActions.h"
#include "lilToonUnityPackageImportReportAssetTypeActions.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"
#include "lilToonVrm4uConversionMenus.h"
#include "ToolMenus.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonEditor, Log, All);

class FlilToonEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		RegisterAssetTypeActions();
		RegisterSettingsCustomizations();
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FlilToonEditorModule::RegisterMenus));
		UE_LOG(LoglilToonEditor, Display, TEXT("lilToon Editor module started."));
	}

	virtual void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		ShutdownUnitySceneSaveCoordinator();
		UnregisterSettingsCustomizations();
		UnregisterAssetTypeActions();
	}

private:
	void RegisterMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);
		lilToon::Vrm4u::RegisterConversionMenus();
	}

	void RegisterSettingsCustomizations()
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		PropertyEditorModule.RegisterCustomClassLayout(
			AlilToonAudioLinkSource::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FlilToonAudioLinkSourceDetails::MakeInstance));
		PropertyEditorModule.RegisterCustomClassLayout(
			UlilToonRendererSettings::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FlilToonRendererSettingsCustomization::MakeInstance));
		PropertyEditorModule.RegisterCustomClassLayout(
			UlilToonStaticMeshComponent::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(
				&FlilToonAdditionalMaterialComponentDetails::MakeInstance));
		PropertyEditorModule.RegisterCustomClassLayout(
			UlilToonSkeletalMeshComponent::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(
				&FlilToonAdditionalMaterialComponentDetails::MakeInstance));
		PropertyEditorModule.NotifyCustomizationModuleChanged();
	}

	void UnregisterSettingsCustomizations()
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
		{
			return;
		}

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		PropertyEditorModule.UnregisterCustomClassLayout(AlilToonAudioLinkSource::StaticClass()->GetFName());
		PropertyEditorModule.UnregisterCustomClassLayout(
			UlilToonSkeletalMeshComponent::StaticClass()->GetFName());
		PropertyEditorModule.UnregisterCustomClassLayout(
			UlilToonStaticMeshComponent::StaticClass()->GetFName());
		PropertyEditorModule.UnregisterCustomClassLayout(UlilToonRendererSettings::StaticClass()->GetFName());
		PropertyEditorModule.NotifyCustomizationModuleChanged();
	}

	void RegisterAssetTypeActions()
	{
		IAssetTools& AssetTools = IAssetTools::Get();
		const EAssetTypeCategories::Type lilToonCategory = AssetTools.RegisterAdvancedAssetCategory(
			TEXT("lilToon"),
			NSLOCTEXT("lilToonUE", "lilToonAssetCategory", "lilToon"));

		RegisterAssetAction(AssetTools, MakeShared<FlilToonMaterialInstanceAssetTypeActions>(lilToonCategory));
		RegisterAssetAction(AssetTools, MakeShared<FlilToonSecondaryMotionAssetTypeActions>(lilToonCategory));
		RegisterAssetAction(AssetTools, MakeShared<FlilToonUnityPackageImportReportAssetTypeActions>(lilToonCategory));
	}

	void RegisterAssetAction(IAssetTools& AssetTools, const TSharedRef<IAssetTypeActions>& AssetAction)
	{
		AssetTools.RegisterAssetTypeActions(AssetAction);
		RegisteredAssetTypeActions.Add(AssetAction);
	}

	void UnregisterAssetTypeActions()
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("AssetTools")))
		{
			RegisteredAssetTypeActions.Reset();
			return;
		}

		IAssetTools& AssetTools = IAssetTools::Get();
		for (const TSharedRef<IAssetTypeActions>& AssetAction : RegisteredAssetTypeActions)
		{
			AssetTools.UnregisterAssetTypeActions(AssetAction);
		}

		RegisteredAssetTypeActions.Reset();
	}

	TArray<TSharedRef<IAssetTypeActions>> RegisteredAssetTypeActions;
};

IMPLEMENT_MODULE(FlilToonEditorModule, lilToonEditor)
