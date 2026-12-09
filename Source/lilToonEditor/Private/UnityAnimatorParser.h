#pragma once

#include "lilToonUnityAnimatorTypes.h"

struct FlilToonUnityPackageImportContext;

/** One package-wide source inventory, including external .blendtree and .mask assets. */
struct FUnityAnimatorSourceInventory
{
	TArray<FlilToonAnimatorDefinition> Controllers;
	TMap<FString, FlilToonAnimatorState> States;
	TMap<FString, FlilToonAnimatorMachine> Machines;
	TMap<FString, FlilToonAnimatorTransition> Transitions;
	TMap<FString, FlilToonUnityBlendTree> Trees;
	TMap<FString, FlilToonAnimatorMask> Masks;
	TMap<FString, TArray<FString>> Diagnostics;
	/** Resolved once per import, including each Override Controller's replacement environment. */
	TMap<FString, FlilToonAnimatorDefinition> ResolvedControllers;
};

/** Controller diagnostic prefixes, followed by the state key / layer name. Clip summaries report their own IK use. */
inline const TCHAR* const UnityFootIKDiagnostic = TEXT("Foot IK is not executed: ");
inline const TCHAR* const UnityIKPassDiagnostic = TEXT("Animator IK pass is not executed: ");

FUnityAnimatorSourceInventory ParseUnityAnimatorSources(const FlilToonUnityPackageImportContext& Context);
FlilToonAnimatorDefinition ResolveUnityAnimatorDefinition(const FUnityAnimatorSourceInventory& Inventory, const FlilToonAnimatorDefinition& Source);
