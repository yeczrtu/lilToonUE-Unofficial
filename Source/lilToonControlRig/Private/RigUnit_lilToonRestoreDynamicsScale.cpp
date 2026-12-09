#include "RigUnit_lilToonRestoreDynamicsScale.h"

#include "Rigs/RigHierarchy.h"
#include "Units/RigUnitContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_lilToonRestoreDynamicsScale)

FRigUnit_lilToonRestoreDynamicsScale_Execute()
{
	URigHierarchy* Hierarchy = ExecuteContext.Hierarchy;
	if (!Hierarchy || Items.IsEmpty()) { return; }
	if (CachedItems.Num() != Items.Num())
	{
		CachedItems.Reset();
		CachedItems.SetNum(Items.Num());
	}
	TArray<int32, TInlineAllocator<32>> Indices;
	TArray<FTransform, TInlineAllocator<32>> Written;
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		CachedItems[Index].UpdateCache(Items[Index], Hierarchy);
		Indices.Add(CachedItems[Index].GetIndex());
		// Read every item before changing any: restoring a parent moves its descendants.
		Written.Add(Indices.Last() != INDEX_NONE ? Hierarchy->GetGlobalTransform(Indices.Last()) : FTransform::Identity);
	}
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		if (Indices[Index] == INDEX_NONE) { continue; }
		const int32 Parent = Hierarchy->GetFirstParent(Indices[Index]);
		const FVector ParentScale = Parent != INDEX_NONE ? Hierarchy->GetGlobalTransform(Parent).GetScale3D() : FVector::OneVector;
		FTransform Transform = Written[Index];
		Transform.SetScale3D(ParentScale * Hierarchy->GetInitialLocalTransform(Indices[Index]).GetScale3D());
		Hierarchy->SetGlobalTransform(Indices[Index], Transform, true);
	}
}
