#include "lilToonCorePass.h"

#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "EngineModule.h"
#include "Interfaces/IPluginManager.h"
#include "RendererInterface.h"
#include "ShaderCore.h"

class FlilToonRendererModule final : public IModuleInterface
{
	virtual void StartupModule() override
	{
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/lilToonUE"),
			FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("lilToonUE"))->GetBaseDir(), TEXT("Shaders")));
		PostEngineInit = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FlilToonRendererModule::Register);
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInit);
		ViewExtension.Reset();
		if (PostOpaque.IsValid())
		{
			if (IRendererModule* Renderer = FModuleManager::GetModulePtr<IRendererModule>(TEXT("Renderer"))) { Renderer->RemovePostOpaqueRenderDelegate(PostOpaque); }
		}
	}

	void Register()
	{
		ViewExtension = FSceneViewExtensions::NewExtension<lilToon::Core::FViewExtension>();
		PostOpaque = GetRendererModule().RegisterPostOpaqueRenderDelegate(FPostOpaqueRenderDelegate::CreateStatic(&lilToon::Core::RenderPostOpaque));
	}

	FDelegateHandle PostEngineInit;
	FDelegateHandle PostOpaque;
	TSharedPtr<lilToon::Core::FViewExtension, ESPMode::ThreadSafe> ViewExtension;
};

IMPLEMENT_MODULE(FlilToonRendererModule, lilToonRenderer)
