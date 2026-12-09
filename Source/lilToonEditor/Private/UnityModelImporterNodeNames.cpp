#include "UnityModelImporterNodeNames.h"

#include "Algo/StableSort.h"
#include "Misc/Crc.h"

namespace
{
// Unity compares node names byte-for-byte; FString's default hashing ignores case.
struct FCaseSensitiveNameSetKeyFuncs : BaseKeyFuncs<FString, FString, false>
{
	static const FString& GetSetKey(const FString& Element) { return Element; }
	static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
	static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
};

template <typename ValueType>
struct TCaseSensitiveNameMapKeyFuncs : BaseKeyFuncs<TPair<FString, ValueType>, FString, false>
{
	static const FString& GetSetKey(const TPair<FString, ValueType>& Element) { return Element.Key; }
	static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
	static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
};

using FNameSet = TSet<FString, FCaseSensitiveNameSetKeyFuncs>;
template <typename ValueType>
using TNameMap = TMap<FString, ValueType, FDefaultSetAllocator, TCaseSensitiveNameMapKeyFuncs<ValueType>>;

/** Nodes reachable from the root, in breadth-first order. */
TArray<int32> GatherReachable(TConstArrayView<FUnityModelImporterNameNode> Nodes, int32 RootIndex)
{
	TArray<int32> Order;
	TBitArray<> Visited(false, Nodes.Num());
	if (!Nodes.IsValidIndex(RootIndex))
	{
		return Order;
	}
	Order.Add(RootIndex);
	Visited[RootIndex] = true;
	for (int32 Cursor = 0; Cursor < Order.Num(); ++Cursor)
	{
		for (const int32 Child : Nodes[Order[Cursor]].Children)
		{
			if (Nodes.IsValidIndex(Child) && !Visited[Child])
			{
				Visited[Child] = true;
				Order.Add(Child);
			}
		}
	}
	return Order;
}

/** True when Name is '<Base> <digits>' for a Base in Names. */
bool IsSuffixedName(const FString& Name, const FNameSet& Names)
{
	int32 Space = INDEX_NONE;
	if (!Name.FindLastChar(TEXT(' '), Space) || Space + 1 >= Name.Len())
	{
		return false;
	}
	for (int32 Index = Space + 1; Index < Name.Len(); ++Index)
	{
		if (!FChar::IsDigit(Name[Index]))
		{
			return false;
		}
	}
	return Names.Contains(Name.Left(Space));
}

/**
 * Siblings (1): within every child list, from the last child to the first, a
 * child whose name another sibling also has becomes '<name> <k>' with the
 * smallest k >= 1 that no sibling uses.
 */
void NameUniqueAmongSiblings(
	TConstArrayView<FUnityModelImporterNameNode> Nodes,
	TConstArrayView<int32> Reachable,
	TArray<TOptional<FString>>& Names)
{
	for (const int32 Parent : Reachable)
	{
		const FUnityModelImporterNameNode& Node = Nodes[Parent];
		TNameMap<int32> Counts;
		for (const int32 Child : Node.Children)
		{
			if (!Nodes[Child].Name.IsEmpty())
			{
				++Counts.FindOrAdd(Nodes[Child].Name);
			}
		}
		if (!Node.bChildOrderProven)
		{
			// Which duplicate keeps its name depends on the unproven order;
			// every other sibling keeps its unique name in any order.
			for (const int32 Child : Node.Children)
			{
				const FString& Name = Nodes[Child].Name;
				if (Name.IsEmpty() || Counts.FindRef(Name) < 2)
				{
					Names[Child] = Name;
				}
			}
			continue;
		}
		TArray<FString> Current;
		Current.Reserve(Node.Children.Num());
		for (const int32 Child : Node.Children)
		{
			Current.Add(Nodes[Child].Name);
		}
		// Names only ever gain owners here, so the next free suffix per base is monotonic.
		TNameMap<int32> NextSuffix;
		for (int32 Index = Current.Num() - 1; Index >= 0; --Index)
		{
			FString& Name = Current[Index];
			if (Name.IsEmpty() || Counts.FindRef(Name) < 2)
			{
				continue;
			}
			int32& Suffix = NextSuffix.FindOrAdd(Name, 1);
			FString Candidate = FString::Printf(TEXT("%s %d"), *Name, Suffix);
			while (Counts.Contains(Candidate))
			{
				Candidate = FString::Printf(TEXT("%s %d"), *Name, ++Suffix);
			}
			++Suffix;
			--Counts.FindChecked(Name);
			Counts.Add(Candidate, 1);
			Name = MoveTemp(Candidate);
		}
		for (int32 Index = 0; Index < Current.Num(); ++Index)
		{
			Names[Node.Children[Index]] = MoveTemp(Current[Index]);
		}
	}
}

/**
 * WholeHierarchy (0): breadth-first from the scene root. A node's children are
 * uniqued in Connections order against one name set for the file ('<name> <n>'
 * with a per-name counter, uniqued again if that is taken), then enter the
 * queue sorted by their authored names (byte order, ties in Connections order).
 */
void NameUniqueInHierarchy(
	TConstArrayView<FUnityModelImporterNameNode> Nodes,
	TConstArrayView<int32> Reachable,
	int32 RootIndex,
	TArray<TOptional<FString>>& Names)
{
	TNameMap<int32> Occurrences;
	for (const int32 Index : Reachable)
	{
		if (Index != RootIndex && !Nodes[Index].Name.IsEmpty())
		{
			++Occurrences.FindOrAdd(Nodes[Index].Name);
		}
	}
	// Names whose final spelling can depend on visiting order: duplicates, and
	// any authored '<name> <n>' a generated name could take first.
	// A suffixed name's base is shorter, so one pass in length order is enough.
	TArray<const TPair<FString, int32>*> ByLength;
	ByLength.Reserve(Occurrences.Num());
	for (const TPair<FString, int32>& Pair : Occurrences)
	{
		ByLength.Add(&Pair);
	}
	Algo::StableSortBy(ByLength, [](const TPair<FString, int32>* Pair) { return Pair->Key.Len(); });
	FNameSet OrderSensitive;
	for (const TPair<FString, int32>* Pair : ByLength)
	{
		if (Pair->Value > 1 || IsSuffixedName(Pair->Key, OrderSensitive))
		{
			OrderSensitive.Add(Pair->Key);
		}
	}
	bool bOrderUnproven = false;
	for (const int32 Parent : Reachable)
	{
		if (Nodes[Parent].bChildOrderProven)
		{
			continue;
		}
		int32 SensitiveChildren = 0;
		for (const int32 Child : Nodes[Parent].Children)
		{
			SensitiveChildren += OrderSensitive.Contains(Nodes[Child].Name) ? 1 : 0;
		}
		bOrderUnproven |= SensitiveChildren > 1;
	}
	if (bOrderUnproven)
	{
		for (const int32 Index : Reachable)
		{
			if (Index != RootIndex && !OrderSensitive.Contains(Nodes[Index].Name))
			{
				Names[Index] = Nodes[Index].Name;
			}
		}
		return;
	}

	TArray<TArray<ANSICHAR>> SortKeys;
	SortKeys.SetNum(Nodes.Num());
	for (const int32 Index : Reachable)
	{
		const FTCHARToUTF8 Utf8(*Nodes[Index].Name);
		SortKeys[Index].Append(Utf8.Get(), Utf8.Length());
	}
	FNameSet Used;
	TNameMap<int32> Counters;
	auto MakeUnique = [&Used, &Counters](FString Name)
	{
		while (Used.Contains(Name))
		{
			const int32 Counter = ++Counters.FindOrAdd(Name);
			Name = FString::Printf(TEXT("%s %d"), *Name, Counter);
		}
		Used.Add(Name);
		return Name;
	};
	TArray<int32> Queue{RootIndex};
	for (int32 Cursor = 0; Cursor < Queue.Num(); ++Cursor)
	{
		TArray<int32> Children = Nodes[Queue[Cursor]].Children;
		for (const int32 Child : Children)
		{
			Names[Child] = Nodes[Child].Name.IsEmpty() ? FString() : MakeUnique(Nodes[Child].Name);
		}
		Algo::StableSort(Children, [&SortKeys](int32 A, int32 B)
		{
			const TArray<ANSICHAR>& KeyA = SortKeys[A];
			const TArray<ANSICHAR>& KeyB = SortKeys[B];
			const int32 Compare = FMemory::Memcmp(KeyA.GetData(), KeyB.GetData(), FMath::Min(KeyA.Num(), KeyB.Num()));
			return Compare != 0 ? Compare < 0 : KeyA.Num() < KeyB.Num();
		});
		Queue.Append(Children);
	}
}
}

TArray<TOptional<FString>> MakeUnityModelImporterNodeNames(
	TConstArrayView<FUnityModelImporterNameNode> Nodes,
	int32 RootIndex,
	EUnityNodeNameCollisionStrategy Strategy)
{
	const TArray<int32> Reachable = GatherReachable(Nodes, RootIndex);
	auto Run = [&](EUnityNodeNameCollisionStrategy Rule)
	{
		TArray<TOptional<FString>> Names;
		Names.SetNum(Nodes.Num());
		if (Rule == EUnityNodeNameCollisionStrategy::WholeHierarchy)
		{
			NameUniqueInHierarchy(Nodes, Reachable, RootIndex, Names);
		}
		else
		{
			NameUniqueAmongSiblings(Nodes, Reachable, Names);
		}
		if (Nodes.IsValidIndex(RootIndex))
		{
			Names[RootIndex] = Nodes[RootIndex].Name;
		}
		return Names;
	};
	if (Strategy != EUnityNodeNameCollisionStrategy::Unknown)
	{
		return Run(Strategy);
	}
	TArray<TOptional<FString>> Names = Run(EUnityNodeNameCollisionStrategy::WholeHierarchy);
	const TArray<TOptional<FString>> SiblingNames = Run(EUnityNodeNameCollisionStrategy::Siblings);
	for (int32 Index = 0; Index < Names.Num(); ++Index)
	{
		if (Names[Index].IsSet() &&
			(!SiblingNames[Index].IsSet() ||
			 !Names[Index].GetValue().Equals(SiblingNames[Index].GetValue(), ESearchCase::CaseSensitive)))
		{
			Names[Index].Reset();
		}
	}
	return Names;
}
