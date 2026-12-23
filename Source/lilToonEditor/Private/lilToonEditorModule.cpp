#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "lilToonAudioLinkSource.h"
#include "lilToonAudioLinkSourceDetails.h"
#include "lilToonRendererSettings.h"
#include "lilToonUnityPackageImportReportAssetTypeActions.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonEditor, Log, All);

class FlilToonEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		RegisterAssetTypeActions();
		UE_LOG(LoglilToonEditor, Display, TEXT("lilToon Editor module started."));
	}

	virtual void ShutdownModule() override
	{
		UnregisterAssetTypeActions();
	}

private:

	void RegisterAssetTypeActions()
	{
		IAssetTools& AssetTools = IAssetTools::Get();
		const EAssetTypeCategories::Type lilToonCategory = AssetTools.RegisterAdvancedAssetCategory(
			TEXT("lilToon"),
			NSLOCTEXT("lilToonUE", "lilToonAssetCategory", "lilToon"));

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
