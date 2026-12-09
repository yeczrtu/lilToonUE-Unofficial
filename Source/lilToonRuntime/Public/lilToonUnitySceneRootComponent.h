#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "lilToonUnitySceneRootComponent.generated.h"

/** Authored hierarchy node that also survives the editor's component harvest. */
UCLASS(ClassGroup = (Rendering), meta = (BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonUnitySceneRootComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	/** Harvest Components can omit an Actor root's socket when creating an SCS node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "lilToon|Unity Reference", AdvancedDisplay)
	FName ImportedAttachmentBone = NAME_None;

protected:
	virtual void OnRegister() override;
};
