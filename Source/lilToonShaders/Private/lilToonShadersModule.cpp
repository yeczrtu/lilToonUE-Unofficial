#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonShaders, Log, All);

namespace
{
void RegisterShaderDirectory()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("lilToonUE"));
	if (!Plugin.IsValid())
	{
		UE_LOG(LoglilToonShaders, Warning, TEXT("Unable to find lilToonUE plugin while registering shader directory."));
		return;
	}

	const FString ShaderDirectory = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
	const FString ThirdPartyDirectory = FPaths::Combine(Plugin->GetBaseDir(), TEXT("ThirdParty"));
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/lilToonUE"), ShaderDirectory);
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/lilToonUEThirdParty"), ThirdPartyDirectory);

	UE_LOG(LoglilToonShaders, Display, TEXT("Registered lilToonUE shader directory: %s"), *ShaderDirectory);
	UE_LOG(LoglilToonShaders, Display, TEXT("Registered lilToonUE third-party shader directory: %s"), *ThirdPartyDirectory);
}

class FlilToonShadersModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		RegisterShaderDirectory();
	}
};
}

IMPLEMENT_MODULE(FlilToonShadersModule, lilToonShaders)
