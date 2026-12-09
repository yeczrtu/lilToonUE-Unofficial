#include "lilToonCharacterShadowComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"

namespace
{
FCriticalSection lilToonCharacterShadowLock;
struct FlilToonCharacterShadowRecord
{
	const UlilToonCharacterShadowComponent* Owner;
	uint32 OwnerId;
	FlilToonCharacterShadowEntry Entry;
};
TMap<const FSceneInterface*, TArray<FlilToonCharacterShadowRecord>> lilToonCharacterShadowRecords;

void GatherlilToonCharacterMembers(const AActor* Root, bool bIncludeAttached, TArray<FPrimitiveComponentId>& Out)
{
	TArray<const AActor*, TInlineAllocator<4>> Pending = {Root};
	TArray<AActor*> Children;
	TArray<UPrimitiveComponent*> Primitives;
	while (!Pending.IsEmpty())
	{
		const AActor* Actor = Pending.Pop(EAllowShrinking::No);
		Actor->GetComponents(Primitives);
		for (const UPrimitiveComponent* Primitive : Primitives)
			if (Primitive && Primitive->IsRegistered() && Primitive->GetPrimitiveSceneId().IsValid())
				Out.AddUnique(Primitive->GetPrimitiveSceneId());
		if (!bIncludeAttached) continue;
		Actor->GetAttachedActors(Children, true, false);
		for (const AActor* Child : Children)
			if (Child && !Child->FindComponentByClass<UlilToonCharacterShadowComponent>()) Pending.Add(Child);
	}
	Out.Sort([](FPrimitiveComponentId A, FPrimitiveComponentId B) { return A.PrimIDValue < B.PrimIDValue; });
}
}

UlilToonCharacterShadowComponent::UlilToonCharacterShadowComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// Skinned and attached members have moved by now; membership is what the render thread reads.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	bTickInEditor = true;
}

void UlilToonCharacterShadowComponent::RefreshCharacter()
{
	const FSceneInterface* Scene = GetWorld() ? GetWorld()->Scene : nullptr;
	if (PublishedScene != Scene) Unpublish();
	const AActor* Actor = GetOwner();
	if (!Scene || !Actor || !bEnabled || !IsRegistered())
	{
		Unpublish();
		return;
	}
	FlilToonCharacterShadowEntry Entry;
	Entry.Key = Actor->GetUniqueID();
	auto Clamp = [](float Value, float Min, float Max, float Default) { return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Default; };
	Entry.Priority = Clamp(Priority, 0, 100, 1);
	Entry.BoundsScale = Clamp(BoundsScale, 1, 4, 1);
	Entry.NormalBias = Clamp(NormalBias, -1, 4, -1);
	Entry.DepthBias = Clamp(DepthBias, -1, 10, -1);
	GatherlilToonCharacterMembers(Actor, bIncludeAttachedActors, Entry.Members);
	FScopeLock Lock(&lilToonCharacterShadowLock);
	auto& Records = lilToonCharacterShadowRecords.FindOrAdd(Scene);
	Records.RemoveAll([this](const FlilToonCharacterShadowRecord& R) { return R.Owner == this; });
	if (!Entry.Members.IsEmpty()) Records.Add({this, GetUniqueID(), MoveTemp(Entry)});
	else if (Records.IsEmpty()) lilToonCharacterShadowRecords.Remove(Scene);
	PublishedScene = Scene;
}

void UlilToonCharacterShadowComponent::Unpublish()
{
	if (!PublishedScene) return;
	FScopeLock Lock(&lilToonCharacterShadowLock);
	if (auto* Records = lilToonCharacterShadowRecords.Find(PublishedScene))
	{
		Records->RemoveAll([this](const FlilToonCharacterShadowRecord& R) { return R.Owner == this; });
		if (Records->IsEmpty()) lilToonCharacterShadowRecords.Remove(PublishedScene);
	}
	PublishedScene = nullptr;
}

void UlilToonCharacterShadowComponent::OnRegister() { Super::OnRegister(); RefreshCharacter(); }
void UlilToonCharacterShadowComponent::OnUnregister() { Unpublish(); Super::OnUnregister(); }
void UlilToonCharacterShadowComponent::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Fn)
{ Super::TickComponent(Dt, Type, Fn); RefreshCharacter(); }
#if WITH_EDITOR
void UlilToonCharacterShadowComponent::PostEditChangeProperty(FPropertyChangedEvent& E)
{ Super::PostEditChangeProperty(E); RefreshCharacter(); }
#endif

TArray<FlilToonCharacterShadowEntry> UlilToonCharacterShadowComponent::GetSceneCharacters(const FSceneInterface* Scene)
{
	TArray<FlilToonCharacterShadowRecord> Records;
	{
		FScopeLock Lock(&lilToonCharacterShadowLock);
		if (const auto* Found = lilToonCharacterShadowRecords.Find(Scene)) Records = *Found;
	}
	// Two components on one actor share a key; the older component wins, independent of tick order.
	Records.Sort([](const FlilToonCharacterShadowRecord& A, const FlilToonCharacterShadowRecord& B)
	{ return A.Entry.Key != B.Entry.Key ? A.Entry.Key < B.Entry.Key : A.OwnerId < B.OwnerId; });
	TArray<FlilToonCharacterShadowEntry> Result;
	TSet<FPrimitiveComponentId> Claimed;
	TOptional<uint32> LastKey;
	for (auto& Record : Records)
	{
		if (LastKey == Record.Entry.Key) continue;
		LastKey = Record.Entry.Key;
		Record.Entry.Members.RemoveAll([&Claimed](FPrimitiveComponentId Id)
		{
			bool bAlreadyClaimed = false;
			Claimed.Add(Id, &bAlreadyClaimed);
			return bAlreadyClaimed;
		});
		if (!Record.Entry.Members.IsEmpty()) Result.Add(MoveTemp(Record.Entry));
	}
	return Result;
}
