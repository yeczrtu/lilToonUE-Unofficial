#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "lilToonSkeletalMeshActor.generated.h"

class UlilToonSkeletalMeshComponent;

UCLASS(Blueprintable, meta = (DisplayName = "lilToon Skeletal Mesh Actor"))
class LILTOONRUNTIME_API AlilToonSkeletalMeshActor : public AActor
{
	GENERATED_BODY()

public:
	AlilToonSkeletalMeshActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	UFUNCTION(BlueprintCallable, Category = "lilToon")
	UlilToonSkeletalMeshComponent* GetlilToonSkeletalMeshComponent() const
	{
		return lilToonSkeletalMeshComponent;
	}

private:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UlilToonSkeletalMeshComponent> lilToonSkeletalMeshComponent;
};
