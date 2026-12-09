#pragma once

#include "UnityPrefabTypes.h"

FUnityAnimatorDescriptorData ParseUnityAnimatorDescriptor(const FString& Block, const FString& Guid);
bool IsUnityAnimatorDescriptorProperty(const FString& Property);
bool ApplyUnityAnimatorDescriptorOverride(FUnityAnimatorDescriptorData& Data, const FUnityAnimatorDescriptorOverride& Override);
