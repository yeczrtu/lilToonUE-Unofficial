#include "lilToonSkeletalMeshActor.h"

#include "lilToonSkeletalMeshComponent.h"

AlilToonSkeletalMeshActor::AlilToonSkeletalMeshActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	lilToonSkeletalMeshComponent = CreateDefaultSubobject<UlilToonSkeletalMeshComponent>(TEXT("lilToonSkeletalMesh"));
	SetRootComponent(lilToonSkeletalMeshComponent);
}
