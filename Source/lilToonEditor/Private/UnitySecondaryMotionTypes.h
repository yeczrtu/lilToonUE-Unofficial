#pragma once

#include "UnityMonoBehaviourFields.h"

/** Unity secondary motion ("揺れ物") components recognized by the importer. */
enum class EUnitySecondaryMotionComponent : uint8
{
	None,
	PhysBone,
	PhysBoneCollider,
	DynamicBone,
	DynamicBoneCollider,
	DynamicBonePlaneCollider
};

/** Serialized state of one secondary motion MonoBehaviour after Prefab composition. */
struct FUnitySecondaryMotionComponentData
{
	bool bPresent = false;
	EUnitySecondaryMotionComponent Type = EUnitySecondaryMotionComponent::None;
	FUnityObjectRefLite Script;
	/** True when Type came from field names because the script GUID is not in the known table. */
	bool bIdentifiedBySignature = false;
	/** Fields below MonoBehaviour except identity bookkeeping; m_Enabled is kept. */
	FUnitySerializedFieldMap Fields;
	TArray<FString> Unresolved;

	bool IsEnabled() const { return Fields.GetBool(TEXT("m_Enabled"), true); }
	bool Equals(const FUnitySecondaryMotionComponentData& Other) const
	{
		return bPresent == Other.bPresent && Type == Other.Type && Fields.Equals(Other.Fields);
	}
};

/** One PrefabInstance m_Modifications entry that may target a secondary motion component. */
struct FUnitySecondaryMotionOverride
{
	FUnityObjectRefLite Target;
	FString Property;
	FString Value;
	FUnityObjectRefLite Reference;
};
