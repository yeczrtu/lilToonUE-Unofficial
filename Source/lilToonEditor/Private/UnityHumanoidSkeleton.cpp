#include "UnityHumanoidSkeleton.h"

#include "UnityPackageImportContext.h"
#include "Engine/SkeletalMesh.h"

namespace
{
const FUnityHumanoidLimb Limbs[] = {
	{TEXT("LeftArm"), TEXT("LeftUpperArm"), TEXT("LeftLowerArm"), TEXT("LeftHand"), TEXT("LeftHandIK"), true},
	{TEXT("RightArm"), TEXT("RightUpperArm"), TEXT("RightLowerArm"), TEXT("RightHand"), TEXT("RightHandIK"), true},
	{TEXT("LeftLeg"), TEXT("LeftUpperLeg"), TEXT("LeftLowerLeg"), TEXT("LeftFoot"), TEXT("LeftFootIK"), false},
	{TEXT("RightLeg"), TEXT("RightUpperLeg"), TEXT("RightLowerLeg"), TEXT("RightFoot"), TEXT("RightFootIK"), false}
};

bool IsBelow(const FReferenceSkeleton& Ref, int32 Child, int32 Parent)
{
	for (int32 Index = Ref.GetParentIndex(Child); Index != INDEX_NONE; Index = Ref.GetParentIndex(Index))
	{
		if (Index == Parent) { return true; }
	}
	return false;
}

TArray<FTransform> ToGlobal(const FReferenceSkeleton& Ref, const TArray<FTransform>& Local)
{
	TArray<FTransform> Global = Local;
	for (int32 Index = 0; Index < Global.Num(); ++Index)
	{
		const int32 Parent = Ref.GetParentIndex(Index);
		if (Parent != INDEX_NONE) { Global[Index] = Local[Index] * Global[Parent]; }
	}
	return Global;
}
}

TConstArrayView<FUnityHumanoidLimb> GetUnityHumanoidLimbs() { return MakeArrayView(Limbs); }

bool BuildUnityHumanoidSkeletonPlan(
	const FlilToonUnityPackageImportContext& Context, const FString& SourceGuid,
	const USkeletalMesh& Mesh, FUnityHumanoidSkeletonPlan& OutPlan, FString& OutReason)
{
	OutPlan = {};
	OutReason.Reset();
	auto Fail = [&](const FString& Reason) { OutReason = Reason; OutPlan = {}; return false; };
	const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(SourceGuid);
	if (!Settings || !Settings->bHasAnimationType || Settings->AnimationType != 3)
	{
		return Fail(TEXT("The model is not explicitly configured as Unity Humanoid."));
	}
	if (Settings->bInvalidHumanBoneMapping || Settings->HumanBoneNames.IsEmpty())
	{
		return Fail(TEXT("Humanoid assignments are missing, incomplete or duplicated in ModelImporter.humanDescription.human."));
	}
	const auto* SourceJoints = Context.ModelHumanoidSourceJointsByGuid.Find(SourceGuid);
	const auto* Identities = Context.ImportedBoneIdentityMapsBySkeletalMesh.Find(const_cast<USkeletalMesh*>(&Mesh));
	const FReferenceSkeleton& Ref = Mesh.GetRefSkeleton();
	if (!Mesh.GetSkeleton() || Ref.GetRawBoneNum() == 0 || !SourceJoints || !Identities ||
		!Identities->bGraphResolved || !Identities->SourceGuid.Equals(SourceGuid, ESearchCase::IgnoreCase))
	{
		return Fail(TEXT("The mesh has no exact source-joint to reference-skeleton mapping."));
	}
	for (int32 Index = 0; Index < Ref.GetRawBoneNum(); ++Index)
	{
		const int32 Parent = Ref.GetParentIndex(Index);
		if (Parent < INDEX_NONE || Parent >= Index)
		{ return Fail(TEXT("The reference skeleton is not an acyclic parent-first hierarchy.")); }
	}
	TSet<int32> UsedBones;
	TArray<FString> HumanNames;
	Settings->HumanBoneNames.GenerateKeyArray(HumanNames);
	HumanNames.Sort();
	for (const FString& Human : HumanNames)
	{
		const FString& SourceName = Settings->HumanBoneNames[Human];
		const FUnityHumanoidSourceJoint* Match = nullptr;
		int32 Matches = 0;
		for (const FUnityHumanoidSourceJoint& Joint : *SourceJoints)
		{
			if (Joint.Name.Equals(SourceName, ESearchCase::CaseSensitive)) { Match = &Joint; ++Matches; }
		}
		if (Matches != 1 || !Match || Match->ImportedJointUid.IsEmpty())
		{
			return Fail(FString::Printf(TEXT("%s: source bone '%s' is missing or ambiguous."), *Human, *SourceName));
		}
		const auto* Binding = Identities->BindingsByImportedNodeUid.Find(Match->ImportedJointUid);
		if (!Binding || Binding->BoneIndex < 0 || Binding->BoneIndex >= Ref.GetRawBoneNum() ||
			Ref.GetBoneName(Binding->BoneIndex) != Binding->BoneName || UsedBones.Contains(Binding->BoneIndex))
		{
			return Fail(FString::Printf(TEXT("%s: source identity has no unique bone in this mesh."), *Human));
		}
		UsedBones.Add(Binding->BoneIndex);
		OutPlan.BoneIndices.Add(Human, Binding->BoneIndex);
	}
	auto Bone = [&](const FString& Human) { const int32* Index = OutPlan.BoneIndices.Find(Human); return Index ? *Index : INDEX_NONE; };
	for (const TCHAR* Required : {TEXT("Hips"), TEXT("Spine"), TEXT("Head")})
	{
		if (Bone(Required) == INDEX_NONE) { return Fail(FString(Required) + TEXT(": required assignment is missing.")); }
	}
	for (const FUnityHumanoidLimb& Limb : Limbs)
	{
		for (const TCHAR* Required : {Limb.Upper, Limb.Lower, Limb.End})
		{
			if (Bone(Required) == INDEX_NONE) { return Fail(FString(Required) + TEXT(": required assignment is missing.")); }
		}
		if (!IsBelow(Ref, Bone(Limb.Lower), Bone(Limb.Upper)) || !IsBelow(Ref, Bone(Limb.End), Bone(Limb.Lower)) ||
			!IsBelow(Ref, Bone(Limb.Upper), Bone(Limb.bArm ? TEXT("Spine") : TEXT("Hips"))))
		{
			return Fail(FString(Limb.Chain) + TEXT(": invalid humanoid limb ancestry."));
		}
		OutPlan.Chains.Emplace(Limb.Chain, Ref.GetBoneName(Bone(Limb.Upper)), Ref.GetBoneName(Bone(Limb.End)), Limb.Goal);
	}
	for (const FUnityHumanoidLimb& A : Limbs)
	{
		for (const FUnityHumanoidLimb& B : Limbs)
		{
			if (&A != &B && IsBelow(Ref, Bone(A.Upper), Bone(B.Upper)))
			{ return Fail(TEXT("Humanoid limbs must be separate branches.")); }
		}
	}
	int32 LastTorso = Bone(TEXT("Hips"));
	int32 SpineEnd = Bone(TEXT("Spine"));
	for (const TCHAR* Human : {TEXT("Spine"), TEXT("Chest"), TEXT("UpperChest"), TEXT("Neck"), TEXT("Head")})
	{
		const int32 Index = Bone(Human);
		if (Index == INDEX_NONE) { continue; }
		if (!IsBelow(Ref, Index, LastTorso)) { return Fail(FString(Human) + TEXT(": invalid torso ancestry.")); }
		LastTorso = Index;
		if (FString(Human) == TEXT("Chest") || FString(Human) == TEXT("UpperChest")) { SpineEnd = Index; }
	}
	OutPlan.Chains.Emplace(TEXT("Spine"), Ref.GetBoneName(Bone(TEXT("Spine"))), Ref.GetBoneName(SpineEnd));
	OutPlan.Chains.Emplace(TEXT("Head"), Ref.GetBoneName(Bone(TEXT("Head"))), Ref.GetBoneName(Bone(TEXT("Head"))));
	if (Bone(TEXT("Neck")) != INDEX_NONE)
	{
		OutPlan.Chains.Emplace(TEXT("Neck"), Ref.GetBoneName(Bone(TEXT("Neck"))), Ref.GetBoneName(Bone(TEXT("Neck"))));
	}
	for (const FString Side : {FString(TEXT("Left")), FString(TEXT("Right"))})
	{
		const int32 Shoulder = Bone(Side + TEXT("Shoulder"));
		if (Shoulder != INDEX_NONE)
		{
			if (!IsBelow(Ref, Shoulder, SpineEnd) || !IsBelow(Ref, Bone(Side + TEXT("UpperArm")), Shoulder))
			{ return Fail(Side + TEXT("Shoulder: invalid clavicle ancestry.")); }
			OutPlan.Chains.Emplace(*(Side + TEXT("Clavicle")), Ref.GetBoneName(Shoulder), Ref.GetBoneName(Shoulder));
		}
		const int32 Toes = Bone(Side + TEXT("Toes"));
		if (Toes != INDEX_NONE)
		{
			if (!IsBelow(Ref, Toes, Bone(Side + TEXT("Foot")))) { return Fail(Side + TEXT("Toes: invalid foot ancestry.")); }
			OutPlan.Chains.Emplace(*(Side + TEXT("Foot")), Ref.GetBoneName(Toes), Ref.GetBoneName(Toes));
		}
		for (const FString Finger : {TEXT("Thumb"), TEXT("Index"), TEXT("Middle"), TEXT("Ring"), TEXT("Little")})
		{
			int32 Start = INDEX_NONE;
			int32 End = Bone(Side + TEXT("Hand"));
			for (const FString Segment : {TEXT("Proximal"), TEXT("Intermediate"), TEXT("Distal")})
			{
				// HumanTrait finger labels contain spaces; also accept the HumanBodyBones spelling.
				int32 Index = Bone(Side + TEXT(" ") + Finger + TEXT(" ") + Segment);
				if (Index == INDEX_NONE) { Index = Bone(Side + Finger + Segment); }
				if (Index == INDEX_NONE) { continue; }
				if (!IsBelow(Ref, Index, End)) { return Fail(Side + Finger + TEXT(": invalid finger ancestry.")); }
				if (Start == INDEX_NONE) { Start = Index; }
				End = Index;
			}
			if (Start != INDEX_NONE)
			{
				OutPlan.Chains.Emplace(*(Side + (Finger == TEXT("Little") ? TEXT("Pinky") : Finger)), Ref.GetBoneName(Start), Ref.GetBoneName(End));
			}
		}
	}
	OutPlan.LocalPose = Ref.GetRawRefBonePose();
	for (const FTransform& Transform : OutPlan.LocalPose)
	{
		const FVector Scale = Transform.GetScale3D();
		if (Transform.ContainsNaN() || !Transform.IsRotationNormalized() || Scale.GetMin() <= UE_SMALL_NUMBER ||
			!FMath::IsNearlyEqual(Scale.X, Scale.Y, 1.e-4) || !FMath::IsNearlyEqual(Scale.Y, Scale.Z, 1.e-4))
		{ return Fail(TEXT("Humanoid assets require finite reference transforms with positive uniform bone scales.")); }
	}
	OutPlan.GlobalPose = ToGlobal(Ref, OutPlan.LocalPose);
	const TArray<FTransform>& Global = OutPlan.GlobalPose;
	for (const FTransform& Transform : Global)
	{
		if (Transform.ContainsNaN() || !Transform.IsRotationNormalized() || Transform.GetScale3D().GetMin() <= UE_SMALL_NUMBER)
		{ return Fail(TEXT("The component-space reference pose is not finite and invertible.")); }
	}
	auto Position = [&](const FString& Human) { return Global[Bone(Human)].GetLocation(); };
	const FVector Up = (Position(TEXT("Head")) - Position(TEXT("Hips"))).GetSafeNormal();
	const FVector Across = Position(TEXT("RightUpperArm")) - Position(TEXT("LeftUpperArm"));
	const FVector Right = FVector::VectorPlaneProject(Across, Up).GetSafeNormal();
	const FVector Forward = FVector::CrossProduct(Right, Up).GetSafeNormal();
	OutPlan.Forward = Forward;
	if (Up.IsNearlyZero() || Right.IsNearlyZero() || Forward.IsNearlyZero()) { return Fail(TEXT("Humanoid body axes are degenerate.")); }
	for (const FUnityHumanoidLimb& Limb : Limbs)
	{
		const int32 Upper = Bone(Limb.Upper), Lower = Bone(Limb.Lower), End = Bone(Limb.End);
		const FVector Proximal = (Global[Lower].GetLocation() - Global[Upper].GetLocation()).GetSafeNormal();
		const FVector Distal = (Global[End].GetLocation() - Global[Lower].GetLocation()).GetSafeNormal();
		if (Proximal.IsNearlyZero() || Distal.IsNearlyZero()) { return Fail(FString(Limb.Chain) + TEXT(": zero-length limb.")); }
		FVector Axis = FVector::CrossProduct(Proximal, Distal).GetSafeNormal();
		if (Axis.IsNearlyZero())
		{
			const FVector Bend = Limb.bArm ? -Forward : Forward;
			Axis = FVector::CrossProduct(Distal, -Bend).GetSafeNormal();
		}
		if (Axis.IsNearlyZero()) { return Fail(FString(Limb.Chain) + TEXT(": cannot determine preferred bend direction.")); }
		const FVector LocalAxis = Global[Lower].GetRotation().UnrotateVector(Axis);
		const FRotator Preferred = FQuat(LocalAxis, FMath::DegreesToRadians(90.0)).Rotator();
		OutPlan.PreferredAngles.Add(Ref.GetBoneName(Lower), FVector(Preferred.Roll, Preferred.Pitch, Preferred.Yaw));
	}
	return true;
}
