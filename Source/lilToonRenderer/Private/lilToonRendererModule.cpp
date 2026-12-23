#include "Core/lilToonCorePass.h"
#include "lilToonSceneViewExtension.h"
#include "lilToonTonemapperViewExtension.h"
#include "lilToonPlatformSupport.h"

#include "Engine/Engine.h"
#include "DeferredShadingRenderer.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "RendererInterface.h"
#include "EngineModule.h"
#include "SceneViewExtension.h"
#include "lilToonCompiledMaterialRenderer.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonRayTracedAmbientOcclusion.h"
#include "lilToonRayTracedShadowPass.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonRenderer, Log, All);

namespace
{
#if RHI_RAYTRACING
bool ShouldRequestModulelilToonRayTracingSceneShadow(
	const FlilToonRendererSettingsSnapshot& Settings)
{
	return (Settings.RequestsInlineRayTracingSceneShadow() &&
			GRHISupportsInlineRayTracing &&
			GRHISupportsRayTracingShaders) ||
		(Settings.RequestsRayTracedSoftSceneShadow() &&
			GRHISupportsRayTracing &&
			GRHISupportsRayTracingShaders &&
			ArelilToonRayTracedShadowMaterialsEnabled());
}

// UE asks this only for views that the activation bridge marked, which for the ambient occlusion are the views of a
// family that has it (FlilToonSceneViewExtension::BeginRenderViewFamily).
bool ShouldRequestModulelilToonRayTracedAmbientOcclusion(
	const FlilToonRendererSettingsSnapshot& Settings)
{
	return Settings.RequestsRayTracedAmbientOcclusion() &&
		GRHISupportsRayTracing &&
		GRHISupportsRayTracingShaders &&
		ArelilToonRayTracedAmbientOcclusionMaterialsEnabled();
}
#endif
}

class FlilToonRendererModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		MaterialCompiler = MakeUnique<FlilToonRendererMaterialCompiler>();
		lilToon::CompiledMaterial::RegisterCompiler(MaterialCompiler.Get());

#if RHI_RAYTRACING
		RegisterlilToonRayTracedShadowDelegates();
		RegisterlilToonRayTracedAmbientOcclusionDelegates();
		AnyRayTracingPassEnabledHandle =
			FGlobalIlluminationPluginDelegates::AnyRayTracingPassEnabled().AddRaw(
				this,
				&FlilToonRendererModule::HandleAnyRayTracingPassEnabled);
#endif

		if (GEngine && GEngine->ViewExtensions.IsValid())
		{
			RegisterViewExtension();
		}
		else
		{
			PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FlilToonRendererModule::RegisterViewExtension);
			UE_LOG(LoglilToonRenderer, Display, TEXT("Deferring lilToon scene view extension registration until engine init."));
		}
	}

	virtual void ShutdownModule() override
	{
		ReleaseRendererResources();
	}

	virtual void PreUnloadCallback() override
	{
		// `Module Reload` abandons modules without reflected UObject types instead
		// of calling ShutdownModule. Release the compiler payload generation here
		// as well so Live Coding/reload never retains old renderer ABI objects.
		ReleaseRendererResources();
	}

private:
	void ReleaseRendererResources()
	{
		if (bRendererResourcesReleased)
		{
			return;
		}
		bRendererResourcesReleased = true;

		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}

		// Stop producing new callbacks, then let every renderer-owned extension
		// reference and RDG lambda finish while this module's code, delegates, and
		// material compiler are still alive. The GI delegates are ordinary (not
		// thread-safe) multicast delegates and are broadcast on the render thread.
		ViewExtension.Reset();
		TonemapperViewExtension.Reset();
	#if RHI_RAYTRACING
		RayTracingActivationRestoreViewExtension.Reset();
#endif
		check(IsInGameThread());
		FlushRenderingCommands();
		if (CorePostOpaqueHandle.IsValid())
		{
			GetRendererModule().RemovePostOpaqueRenderDelegate(CorePostOpaqueHandle);
			CorePostOpaqueHandle.Reset();
			CoreViewExtension.Reset();
		}
		if (PostOpaqueHandle.IsValid())
		{
			GetRendererModule().RemovePostOpaqueRenderDelegate(PostOpaqueHandle);
			PostOpaqueHandle.Reset();
		}

#if RHI_RAYTRACING
		UnregisterlilToonRayTracedShadowDelegates();
		UnregisterlilToonRayTracedAmbientOcclusionDelegates();
		if (AnyRayTracingPassEnabledHandle.IsValid())
		{
			FGlobalIlluminationPluginDelegates::AnyRayTracingPassEnabled().Remove(AnyRayTracingPassEnabledHandle);
			AnyRayTracingPassEnabledHandle.Reset();
		}
#endif

		if (MaterialCompiler)
		{
			lilToon::CompiledMaterial::UnregisterCompiler(MaterialCompiler.Get());
			MaterialCompiler.Reset();
		}
	}

	void RegisterViewExtension()
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}

		if (ViewExtension.IsValid())
		{
			return;
		}

		if (!GEngine || !GEngine->ViewExtensions.IsValid())
		{
			UE_LOG(LoglilToonRenderer, Warning, TEXT("Unable to register lilToon scene view extension because GEngine view extensions are unavailable."));
			return;
		}

		// The module loads during PostConfigInit, before UObject class defaults are
		// safe to access. Capture settings only after engine initialization and then
		// refresh the same POD snapshot from BeginRenderViewFamily.
		QueuelilToonRendererSettingsSnapshotUpdate_GameThread(GMaxRHIShaderPlatform);
		if (lilToon::Platform::IsAndroid(GMaxRHIShaderPlatform))
		{
			UE_LOG(LoglilToonRenderer, Display,
				TEXT("Android profile: %s. Hardware RT, Fur and Tessellation are disabled. ScreenSpace shadows require an explicit selection on SM5."),
				lilToon::Platform::SupportsDedicatedRendering(GMaxRHIShaderPlatform)
					? TEXT("experimental dedicated SM5 with FXAA") : TEXT("mobile UE Standard subset"));
		}
#if RHI_RAYTRACING
		RayTracingActivationRestoreViewExtension =
			FSceneViewExtensions::NewExtension<FlilToonRayTracingActivationRestoreViewExtension>();
#endif
		ViewExtension = FSceneViewExtensions::NewExtension<FlilToonSceneViewExtension>();
		TonemapperViewExtension = FSceneViewExtensions::NewExtension<FlilToonTonemapperViewExtension>();
		FlushRenderingCommands();
		PostOpaqueHandle = GetRendererModule().RegisterPostOpaqueRenderDelegate(
			FPostOpaqueRenderDelegate::CreateSP(ViewExtension.ToSharedRef(), &FlilToonSceneViewExtension::PostOpaqueRender_RenderThread));
		CoreViewExtension = FSceneViewExtensions::NewExtension<lilToon::Core::FViewExtension>();
		CorePostOpaqueHandle = GetRendererModule().RegisterPostOpaqueRenderDelegate(
			FPostOpaqueRenderDelegate::CreateStatic(&lilToon::Core::RenderPostOpaque));
		UE_LOG(LoglilToonRenderer, Display, TEXT("Registered lilToon scene view extension."));
	}

	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle PostOpaqueHandle;
	FDelegateHandle CorePostOpaqueHandle;
	TSharedPtr<lilToon::Core::FViewExtension, ESPMode::ThreadSafe> CoreViewExtension;
	TUniquePtr<FlilToonRendererMaterialCompiler> MaterialCompiler;
	bool bRendererResourcesReleased = false;
#if RHI_RAYTRACING
	FDelegateHandle AnyRayTracingPassEnabledHandle;

	void HandleAnyRayTracingPassEnabled(bool& bAnyRayTracingPassEnabled)
	{
		// UE broadcasts this delegate while initializing the render-thread copy
		// of a family. Game-thread request atomics may already describe a newer
		// frame, so activation must use the queued render-thread snapshot.
		const FlilToonRendererSettingsSnapshot& Settings =
			GetlilToonRendererSettingsSnapshot_RenderThread();
		if (ShouldRequestModulelilToonRayTracingSceneShadow(Settings) ||
			ShouldRequestModulelilToonRayTracedAmbientOcclusion(Settings))
		{
			bAnyRayTracingPassEnabled = true;
		}
	}
#endif
	TSharedPtr<FlilToonSceneViewExtension, ESPMode::ThreadSafe> ViewExtension;
	TSharedPtr<FlilToonTonemapperViewExtension, ESPMode::ThreadSafe> TonemapperViewExtension;
#if RHI_RAYTRACING
	TSharedPtr<FlilToonRayTracingActivationRestoreViewExtension, ESPMode::ThreadSafe>
		RayTracingActivationRestoreViewExtension;
#endif
};

IMPLEMENT_MODULE(FlilToonRendererModule, lilToonRenderer)
