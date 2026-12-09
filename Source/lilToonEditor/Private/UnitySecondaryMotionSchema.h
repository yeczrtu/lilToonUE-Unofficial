#pragma once

#include "lilToonSecondaryMotion.h"
#include "UnitySecondaryMotionTypes.h"

/**
 * Parses one serialized object block. bPresent is false for other MonoBehaviours and
 * for stripped stubs, whose state is inherited from the source object.
 */
FUnitySecondaryMotionComponentData ParseUnitySecondaryMotionComponent(const FString& Block, const FString& OwnerGuid);

/** Known script identity first; field names only for scripts outside the table. */
EUnitySecondaryMotionComponent IdentifyUnitySecondaryMotionScript(const FUnityObjectRefLite& Script);

/** Property roots retained from PrefabInstance m_Modifications for later composition. */
bool IsUnitySecondaryMotionPropertyPath(const FString& PropertyPath);

bool ApplyUnitySecondaryMotionOverride(FUnitySecondaryMotionComponentData& Data, const FUnitySecondaryMotionOverride& Override);

ElilToonSecondaryMotionSourceKind ToSecondaryMotionSourceKind(EUnitySecondaryMotionComponent Type);
const TCHAR* GetUnitySecondaryMotionComponentName(EUnitySecondaryMotionComponent Type);
