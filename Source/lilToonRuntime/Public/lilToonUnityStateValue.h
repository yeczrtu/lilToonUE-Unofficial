#pragma once
#include "lilToonUnityStatePreset.h"

/** Split composite authored writes into independently blendable destination channels. */
LILTOONRUNTIME_API void SplitLilToonUnityStateWrite(const FlilToonUnityStateWrite& Write, TArray<FlilToonUnityStateWrite>& Out);
LILTOONRUNTIME_API FString LilToonUnityStateChannelKey(const FlilToonUnityStateWrite& Write);
LILTOONRUNTIME_API bool GetLilToonUnityStateScalar(const FlilToonUnityStateWrite& Write, float& Value);
LILTOONRUNTIME_API bool SetLilToonUnityStateScalar(FlilToonUnityStateWrite& Write, float Value);
/** Recombine quaternion/vector channels before applying a component transform once. */
LILTOONRUNTIME_API TArray<FlilToonUnityStateWrite> CombineLilToonUnityStateWrites(const TArray<FlilToonUnityStateWrite>& Writes);
