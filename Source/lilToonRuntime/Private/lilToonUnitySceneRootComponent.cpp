#include "lilToonUnitySceneRootComponent.h"
#include "Components/SkinnedMeshComponent.h"

void UlilToonUnitySceneRootComponent::OnRegister()
{
	Super::OnRegister();
	auto* Parent = Cast<USkinnedMeshComponent>(GetAttachParent());
	if (Parent && GetAttachSocketName().IsNone() && !ImportedAttachmentBone.IsNone() &&
		Parent->DoesSocketExist(ImportedAttachmentBone))
	{
		AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform, ImportedAttachmentBone);
	}
}
