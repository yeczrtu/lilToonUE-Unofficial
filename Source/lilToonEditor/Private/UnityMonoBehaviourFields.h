#pragma once

#include "CoreMinimal.h"
#include "lilToonUnityCurve.h"
#include "UnityImportReferenceTypes.h"

/**
 * Serialized MonoBehaviour fields keyed by Unity propertyPath, the same addressing
 * PrefabInstance.m_Modifications uses ("pull", "endpointPosition.x",
 * "ignoreTransforms.Array.data[0]", "pullCurve.m_Curve.Array.data[1].value",
 * "colliders.Array.size"). Prefab overrides therefore apply as key writes.
 */
struct FUnitySerializedFieldMap
{
	/** Scalar text for every non-reference leaf, including Array.size entries. */
	TMap<FString, FString> Values;
	/** Object references; local fileIDs are qualified with the owning asset GUID. */
	TMap<FString, FUnityObjectRefLite> References;

	bool IsEmpty() const { return Values.IsEmpty() && References.IsEmpty(); }
	bool Has(const FString& Path) const { return Values.Contains(Path) || References.Contains(Path); }
	const FString* FindValue(const FString& Path) const { return Values.Find(Path); }
	float GetFloat(const FString& Path, float Default = 0.f) const;
	int64 GetInt(const FString& Path, int64 Default = 0) const;
	bool GetBool(const FString& Path, bool Default = false) const { return GetInt(Path, Default ? 1 : 0) != 0; }
	/** Reads Path.x/.y/.z; missing components keep Default. */
	FVector GetVector(const FString& Path, const FVector& Default = FVector::ZeroVector) const;
	/** Reads Path.x/.y/.z/.w as a Unity quaternion. */
	FVector4 GetQuaternion(const FString& Path, const FVector4& Default = FVector4(0.0, 0.0, 0.0, 1.0)) const;
	FUnityObjectRefLite GetReference(const FString& Path) const;
	/** Array.size when serialized, otherwise one past the highest Array.data index. */
	int32 GetArraySize(const FString& Path) const;
	TArray<FUnityObjectRefLite> GetReferenceArray(const FString& Path) const;
	/** Reads an AnimationCurve at Path; false when absent or malformed. An empty key list is valid. */
	bool GetCurve(const FString& Path, FlilToonUnityCurve& OutCurve) const;
	/** Raw provenance: values as-is and references as "guid:fileID". */
	void ExportRaw(TMap<FString, FString>& OutValues, TMap<FString, FString>& OutReferences) const;
	void ForEachReference(TFunctionRef<void(FUnityObjectRefLite&)> Visitor);
	bool Equals(const FUnitySerializedFieldMap& Other) const;
};

/** Flattens the fields below "MonoBehaviour:" in one serialized object block. */
FUnitySerializedFieldMap FlattenUnityMonoBehaviourFields(const FString& Block, const FString& OwnerGuid);

/**
 * Applies one m_Modifications entry. Array.size shrinks drop elements; grows add
 * default (absent) elements, as Unity does when it loads the override
 * (measured in Unity 2022.3). Returns false for a malformed size.
 */
bool ApplyUnitySerializedFieldOverride(FUnitySerializedFieldMap& Fields, const FString& PropertyPath,
	const FString& Value, const FUnityObjectRefLite& Reference);
