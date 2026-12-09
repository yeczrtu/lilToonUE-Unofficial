#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "lilToonAudioLinkMaterialBindings.generated.h"

class UMaterialInstanceDynamic;
class UTexture;

/** Runtime-only bindings. Neither authored materials nor their definitions hold live state. */
UCLASS()
class UlilToonAudioLinkMaterialBindings : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	static void Register(UObject* Owner, UMaterialInstanceDynamic* Material);
	static void Unregister(UObject* Owner, UMaterialInstanceDynamic* Material);
	static void UnregisterOwner(UObject* Owner);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }

protected:
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
	struct FBinding
	{
		TSet<TWeakObjectPtr<UObject>> Owners;
		TStrongObjectPtr<UTexture> PreviousTexture;
		TWeakObjectPtr<UTexture> AppliedTexture;
		float PreviousEnabled = 0.0f;
		bool bAppliedEnabled = false;
		bool bInitialized = false;
	};
	void Apply(UMaterialInstanceDynamic* Material, FBinding& Binding, bool bForce);
	void Restore(UMaterialInstanceDynamic* Material, const FBinding& Binding);
	TMap<TWeakObjectPtr<UMaterialInstanceDynamic>, FBinding> Materials;
};
