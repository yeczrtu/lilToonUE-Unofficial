#include "UnitySecondaryMotionSchema.h"

#include "UnityYamlPrimitives.h"

namespace
{
struct FKnownScript
{
	const TCHAR* Guid;
	int64 FileId;
	EUnitySecondaryMotionComponent Type;
};

// VRChat SDK classes live in a DLL: fileID is MD4("s\0\0\0" + namespace + class).
// The other scripts are Asset Store sources whose .meta GUIDs are fixed (fileID 11500000).
// The PhysBone fileIDs match the ones in users' avatar packages; the DynamicBone GUIDs are those kept
// by the public compatibility stub VRLabs/Dynamic-Bones-Stub (MIT).
constexpr FKnownScript KnownScripts[] =
{
	{TEXT("2a2c05204084d904aa4945ccff20d8e5"), 1661641543, EUnitySecondaryMotionComponent::PhysBone},
	{TEXT("2a2c05204084d904aa4945ccff20d8e5"), -1631200402, EUnitySecondaryMotionComponent::PhysBoneCollider},
	{TEXT("f9ac8d30c6a0d9642a11e5be4c440740"), 11500000, EUnitySecondaryMotionComponent::DynamicBone},
	{TEXT("baedd976e12657241bf7ff2d1c685342"), 11500000, EUnitySecondaryMotionComponent::DynamicBoneCollider},
	{TEXT("4e535bdf3689369408cc4d078260ef6a"), 11500000, EUnitySecondaryMotionComponent::DynamicBonePlaneCollider},
};

/** Object identity fields that every MonoBehaviour serializes. */
const TCHAR* const IdentityFields[] =
{
	TEXT("m_ObjectHideFlags"), TEXT("m_CorrespondingSourceObject"), TEXT("m_PrefabInstance"), TEXT("m_PrefabAsset"),
	TEXT("m_GameObject"), TEXT("m_EditorHideFlags"), TEXT("m_Script"), TEXT("m_Name"), TEXT("m_EditorClassIdentifier"),
};

bool HasTopLevelField(const FString& Block, const TCHAR* Name)
{
	return Block.Contains(FString::Printf(TEXT("\n  %s:"), Name), ESearchCase::CaseSensitive);
}

/** Fallback for copies of the scripts with other GUIDs (re-imported or re-distributed sources). */
EUnitySecondaryMotionComponent IdentifyBySignature(const FString& Block)
{
	auto Has = [&Block](const TCHAR* Name) { return HasTopLevelField(Block, Name); };
	if (Has(TEXT("rootTransform")) && Has(TEXT("pull")) && Has(TEXT("integrationType"))) { return EUnitySecondaryMotionComponent::PhysBone; }
	if (Has(TEXT("shapeType")) && Has(TEXT("insideBounds"))) { return EUnitySecondaryMotionComponent::PhysBoneCollider; }
	if (Has(TEXT("m_Root")) && Has(TEXT("m_Elasticity"))) { return EUnitySecondaryMotionComponent::DynamicBone; }
	if (Has(TEXT("m_Bound")) && Has(TEXT("m_Direction")))
	{
		return Has(TEXT("m_Radius")) ? EUnitySecondaryMotionComponent::DynamicBoneCollider : EUnitySecondaryMotionComponent::DynamicBonePlaneCollider;
	}
	return EUnitySecondaryMotionComponent::None;
}

FUnityObjectRefLite ReadScript(const FString& Block)
{
	const int32 Start = Block.Find(TEXT("\n  m_Script:"), ESearchCase::CaseSensitive);
	if (Start == INDEX_NONE) { return {}; }
	int32 End = Block.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start + 1);
	FString Line = Block.Mid(Start + 1, End == INDEX_NONE ? MAX_int32 : End - Start - 1);
	// Long references wrap onto a continuation line.
	while (!Line.Contains(TEXT("}")) && End != INDEX_NONE)
	{
		const int32 Next = Block.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, End + 1);
		Line += TEXT(" ") + Block.Mid(End + 1, Next == INDEX_NONE ? MAX_int32 : Next - End - 1).TrimStartAndEnd();
		End = Next;
	}
	return ParseUnityObjectRef(Line);
}

const TSet<FString>& SecondaryMotionPropertyRoots()
{
	static const TSet<FString> Roots =
	{
		TEXT("m_Enabled"),
		// VRCPhysBone
		TEXT("version"), TEXT("integrationType"), TEXT("rootTransform"), TEXT("ignoreTransforms"), TEXT("ignoreOtherPhysBones"),
		TEXT("endpointPosition"), TEXT("multiChildType"), TEXT("pull"), TEXT("pullCurve"), TEXT("spring"), TEXT("springCurve"),
		TEXT("stiffness"), TEXT("stiffnessCurve"), TEXT("gravity"), TEXT("gravityCurve"), TEXT("gravityFalloff"),
		TEXT("gravityFalloffCurve"), TEXT("immobileType"), TEXT("immobile"), TEXT("immobileCurve"), TEXT("allowCollision"),
		TEXT("collisionFilter"), TEXT("radius"), TEXT("radiusCurve"), TEXT("colliders"), TEXT("limitType"), TEXT("maxAngleX"),
		TEXT("maxAngleXCurve"), TEXT("maxAngleZ"), TEXT("maxAngleZCurve"), TEXT("limitRotation"), TEXT("limitRotationXCurve"),
		TEXT("limitRotationYCurve"), TEXT("limitRotationZCurve"), TEXT("allowGrabbing"), TEXT("grabFilter"), TEXT("allowPosing"),
		TEXT("poseFilter"), TEXT("snapToHand"), TEXT("grabMovement"), TEXT("maxStretch"), TEXT("maxStretchCurve"), TEXT("maxSquish"),
		TEXT("maxSquishCurve"), TEXT("stretchMotion"), TEXT("stretchMotionCurve"), TEXT("isAnimated"), TEXT("resetWhenDisabled"),
		TEXT("parameter"),
		// VRCPhysBoneCollider
		TEXT("shapeType"), TEXT("insideBounds"), TEXT("height"), TEXT("position"), TEXT("rotation"), TEXT("bonesAsSpheres"),
		// DynamicBone and its colliders
		TEXT("m_Root"), TEXT("m_Roots"), TEXT("m_UpdateRate"), TEXT("m_UpdateMode"), TEXT("m_Damping"), TEXT("m_DampingDistrib"),
		TEXT("m_Elasticity"), TEXT("m_ElasticityDistrib"), TEXT("m_Stiffness"), TEXT("m_StiffnessDistrib"), TEXT("m_Inert"),
		TEXT("m_InertDistrib"), TEXT("m_Friction"), TEXT("m_FrictionDistrib"), TEXT("m_Radius"), TEXT("m_RadiusDistrib"),
		TEXT("m_EndLength"), TEXT("m_EndOffset"), TEXT("m_Gravity"), TEXT("m_Force"), TEXT("m_BlendWeight"), TEXT("m_Colliders"),
		TEXT("m_Exclusions"), TEXT("m_FreezeAxis"), TEXT("m_DistantDisable"), TEXT("m_ReferenceObject"), TEXT("m_DistanceToObject"),
		TEXT("m_Direction"), TEXT("m_Center"), TEXT("m_Bound"), TEXT("m_Height"), TEXT("m_Radius2"),
	};
	return Roots;
}
}

EUnitySecondaryMotionComponent IdentifyUnitySecondaryMotionScript(const FUnityObjectRefLite& Script)
{
	for (const FKnownScript& Known : KnownScripts)
	{
		if (Script.FileId == Known.FileId && Script.Guid.Equals(Known.Guid, ESearchCase::IgnoreCase)) { return Known.Type; }
	}
	return EUnitySecondaryMotionComponent::None;
}

FUnitySecondaryMotionComponentData ParseUnitySecondaryMotionComponent(const FString& Block, const FString& OwnerGuid)
{
	FUnitySecondaryMotionComponentData Result;
	int32 HeaderEnd = INDEX_NONE;
	if (Block.FindChar(TEXT('\n'), HeaderEnd) && Block.Left(HeaderEnd).Contains(TEXT("stripped"))) { return Result; }
	const FUnityObjectRefLite Script = ReadScript(Block);
	EUnitySecondaryMotionComponent Type = IdentifyUnitySecondaryMotionScript(Script);
	if (Type == EUnitySecondaryMotionComponent::None)
	{
		Type = IdentifyBySignature(Block);
		Result.bIdentifiedBySignature = Type != EUnitySecondaryMotionComponent::None;
	}
	if (Type == EUnitySecondaryMotionComponent::None) { return Result; }
	Result.bPresent = true;
	Result.Type = Type;
	Result.Script = Script;
	Result.Fields = FlattenUnityMonoBehaviourFields(Block, OwnerGuid);
	for (const TCHAR* Field : IdentityFields)
	{
		Result.Fields.Values.Remove(Field);
		Result.Fields.References.Remove(Field);
	}
	return Result;
}

bool IsUnitySecondaryMotionPropertyPath(const FString& PropertyPath)
{
	int32 Dot = INDEX_NONE;
	const FString Root = PropertyPath.FindChar(TEXT('.'), Dot) ? PropertyPath.Left(Dot) : PropertyPath;
	return SecondaryMotionPropertyRoots().Contains(Root);
}

bool ApplyUnitySecondaryMotionOverride(FUnitySecondaryMotionComponentData& Data, const FUnitySecondaryMotionOverride& Override)
{
	if (!Data.bPresent) { return false; }
	if (!ApplyUnitySerializedFieldOverride(Data.Fields, Override.Property, Override.Value, Override.Reference))
	{
		Data.Unresolved.AddUnique(TEXT("Invalid secondary motion modification: ") + Override.Property);
		return false;
	}
	return true;
}

ElilToonSecondaryMotionSourceKind ToSecondaryMotionSourceKind(EUnitySecondaryMotionComponent Type)
{
	switch (Type)
	{
	case EUnitySecondaryMotionComponent::PhysBone: return ElilToonSecondaryMotionSourceKind::VRChatPhysBone;
	case EUnitySecondaryMotionComponent::PhysBoneCollider: return ElilToonSecondaryMotionSourceKind::VRChatPhysBoneCollider;
	case EUnitySecondaryMotionComponent::DynamicBone: return ElilToonSecondaryMotionSourceKind::DynamicBone;
	case EUnitySecondaryMotionComponent::DynamicBoneCollider: return ElilToonSecondaryMotionSourceKind::DynamicBoneCollider;
	case EUnitySecondaryMotionComponent::DynamicBonePlaneCollider: return ElilToonSecondaryMotionSourceKind::DynamicBonePlaneCollider;
	default: return ElilToonSecondaryMotionSourceKind::Unknown;
	}
}

const TCHAR* GetUnitySecondaryMotionComponentName(EUnitySecondaryMotionComponent Type)
{
	switch (Type)
	{
	case EUnitySecondaryMotionComponent::PhysBone: return TEXT("VRCPhysBone");
	case EUnitySecondaryMotionComponent::PhysBoneCollider: return TEXT("VRCPhysBoneCollider");
	case EUnitySecondaryMotionComponent::DynamicBone: return TEXT("DynamicBone");
	case EUnitySecondaryMotionComponent::DynamicBoneCollider: return TEXT("DynamicBoneCollider");
	case EUnitySecondaryMotionComponent::DynamicBonePlaneCollider: return TEXT("DynamicBonePlaneCollider");
	default: return TEXT("None");
	}
}
