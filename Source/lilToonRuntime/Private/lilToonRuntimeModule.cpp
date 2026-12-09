#include "Modules/ModuleManager.h"

#if WITH_EDITOR
#include "Animation/AnimData/AnimDataModel.h"
#include "Features/IModularFeatures.h"
#include "lilToonUnityAnimationImportData.h"
#include "Animation/AnimSequence.h"

namespace
{
bool bConstructingImportedSequence = false;
// Sequencer's FK control names sanitize distinct Unicode curves to the same
// identifier. The raw model preserves their names and cooked AnimSequence data.
class FUnityAnimationDataModel final : public UE::Anim::DataModel::IAnimationDataModels
{
	virtual UClass* GetModelClass(UAnimSequenceBase* Asset) const override
	{
		if (!Asset || Asset->GetClass() != UAnimSequence::StaticClass()) { return nullptr; }
		if (bConstructingImportedSequence && !Asset->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass()))
		{
			Asset->AddAssetUserData(NewObject<UlilToonUnityAnimationImportData>(Asset, TEXT("UnityImportData")));
		}
		return Asset->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass()) ? UAnimDataModel::StaticClass() : nullptr;
	}
};
}
UAnimSequence* CreateLilToonUnityAnimationSequence(UObject* Outer, FName Name, EObjectFlags Flags)
{
	check(IsInGameThread());
	TGuardValue<bool> Guard(bConstructingImportedSequence, true);
	return NewObject<UAnimSequence>(Outer, Name, Flags);
}
#endif

class FlilToonRuntimeModule final : public IModuleInterface
{
#if WITH_EDITOR
	FUnityAnimationDataModel AnimationDataModel;
#endif
public:
	virtual void StartupModule() override
	{
#if WITH_EDITOR
		// PostConfigInit precedes AnimationData's PreDefault registration. UE 5.8
		// visits feature providers in reverse registration order and the last
		// non-null result wins. Only standard sequences with import provenance opt into this model.
		IModularFeatures::Get().RegisterModularFeature(UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName(), &AnimationDataModel);
#endif
	}
	virtual void ShutdownModule() override
	{
#if WITH_EDITOR
		IModularFeatures::Get().UnregisterModularFeature(UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName(), &AnimationDataModel);
#endif
	}
};
IMPLEMENT_MODULE(FlilToonRuntimeModule, lilToonRuntime)
