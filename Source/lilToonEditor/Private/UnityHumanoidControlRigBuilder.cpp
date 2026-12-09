#include "UnityHumanoidControlRigBuilder.h"
#include "UnityHumanoidSkeleton.h"
#include "UnityHumanoidControlRigGraph.h"
#include "UnityHumanoidControlRigLayout.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ControlRig.h"
#include "ControlRigAssetFactory.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigGizmoLibrary.h"
#include "ControlRigRuntimeAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "HAL/PlatformTime.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Math/RotationMatrix.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "UObject/Package.h"

namespace
{
DEFINE_LOG_CATEGORY_STATIC(LoglilToonHumanoidRig, Log, All);
bool bSaveDuringBuildWait = false;

FRigElementKey BoneKey(const FReferenceSkeleton& Ref, int32 Index)
{
	return FRigElementKey(Ref.GetBoneName(Index), ERigElementType::Bone);
}

/**
 * Fits a library shape into a box of half extents Extent around Center, in a frame rotated by
 * Rotation from the control. Planar shapes are first turned so that their normal is Z.
 */
bool ShapeTransform(const UControlRigShapeLibrary& Library, FName Name, const FVector& Extent,
	const FVector& Center, const FQuat& Rotation, FTransform& Out, bool bDepth = false)
{
	const FControlRigShapeDefinition* Definition = Library.GetShapeByName(Name);
	const UStaticMesh* Mesh = Definition ? Definition->GetShapeProxy<UStaticMesh>() : nullptr;
	if (!Mesh) { return false; }
	const FBox Bounds = Mesh->GetBoundingBox().TransformBy(Definition->Transform);
	const FVector NativeExtent = Bounds.GetExtent();
	FQuat Canonical = FQuat::Identity;
	int32 ThinAxis = 0;
	for (int32 Axis = 1; Axis < 3; ++Axis) { if (NativeExtent[Axis] < NativeExtent[ThinAxis]) { ThinAxis = Axis; } }
	const bool bPlanar = NativeExtent[ThinAxis] < NativeExtent.GetMax() * 0.1;
	if (bPlanar)
	{
		FVector Normal = FVector::ZeroVector; Normal[ThinAxis] = 1;
		Canonical = FQuat::FindBetweenNormals(Normal, FVector::ZAxisVector);
	}
	// The library's single arrows point along -Y; controls aim along X.
	if (Name == TEXT("Arrow_Thick") || Name == TEXT("Arrow_Thin") || Name == TEXT("Arrow_Solid")) { Canonical = FQuat(FVector::ZAxisVector, HALF_PI) * Canonical; }
	const FVector Desired = Canonical.UnrotateVector(Extent).GetAbs();
	FVector Scale;
	for (int32 Axis = 0; Axis < 3; ++Axis) { Scale[Axis] = NativeExtent[Axis] > UE_SMALL_NUMBER ? Desired[Axis] / NativeExtent[Axis] : 1.0; }
	// Fit a planar outline without inflating its thin tube into a solid, hard-to-select shape,
	// unless the caller asks for depth: then it becomes a slab that still reads edge-on.
	if (bPlanar && !bDepth) { Scale[ThinAxis] = FMath::Min(Scale[(ThinAxis + 1) % 3], Scale[(ThinAxis + 2) % 3]); }
	Out = FTransform(Rotation * Canonical, FVector::ZeroVector, Scale);
	Out.SetTranslation(Center - Out.TransformVector(Bounds.GetCenter()));
	return true;
}

FRigControlSettings MakeControlSettings(ERigControlType Type, const FString& Label, FName ShapeName,
	const FLinearColor& Color, bool bVisible)
{
	FRigControlSettings Settings;
	Settings.ControlType = Type;
	Settings.DisplayName = FName(*Label);
	Settings.ShapeName = ShapeName;
	Settings.ShapeColor = Color;
	Settings.bShapeVisible = bVisible;
	// Visibility is switched by the rig's channels, never by selection.
	Settings.ShapeVisibility = ERigControlVisibility::UserDefined;
	Settings.bRestrictSpaceSwitching = true;
	return Settings;
}

/**
 * All transform channels live on the control itself, without limits: unit-scale limits would
 * destroy scale restored by Backward Solve.
 */
FRigElementKey AddControl(URigHierarchyController* HC, const UControlRigShapeLibrary& Library,
	FName Name, FRigElementKey Parent, const FTransform& Offset, const FRigControlSettings& Settings,
	const FVector& Extent, const FVector& Center, const FQuat& Rotation, bool bDepth = false)
{
	FTransform Shape;
	if (!ShapeTransform(Library, Settings.ShapeName, Extent, Center, Rotation, Shape, bDepth)) { return {}; }
	return HC->AddControl(Name, Parent, Settings, Settings.GetIdentityValue(), Offset, Shape, false, false);
}

FRigElementKey AddChannel(URigHierarchyController* HC, FName Name, const FString& Label,
	FRigElementKey Parent, bool bDefault = false)
{
	FRigControlSettings Settings;
	Settings.AnimationType = ERigControlAnimationType::AnimationChannel;
	Settings.ControlType = ERigControlType::Bool;
	Settings.DisplayName = FName(*Label);
	Settings.bShapeVisible = false; Settings.bGroupWithParentControl = true;
	return HC->AddControl(Name, Parent, Settings,
		FRigControlValue::Make<bool>(bDefault),
		FTransform::Identity, FTransform::Identity, false, false);
}

FString ControlName(FString Role, FName Bone)
{
	Role.ReplaceInline(TEXT(" "), TEXT(""));
	const FString Side = Role.StartsWith(TEXT("Left")) ? TEXT("l") : TEXT("r");
	if (Role.StartsWith(TEXT("Left"))) { Role.RightChopInline(4); }
	else if (Role.StartsWith(TEXT("Right"))) { Role.RightChopInline(5); }
	static const TMap<FString, FString> Center = {
		{TEXT("Hips"), TEXT("hips_ctrl")}, {TEXT("Spine"), TEXT("spine_01_ctrl")},
		{TEXT("Chest"), TEXT("spine_02_ctrl")}, {TEXT("UpperChest"), TEXT("spine_03_ctrl")},
		{TEXT("Neck"), TEXT("neck_01_ctrl")}, {TEXT("Head"), TEXT("head_ctrl")}, {TEXT("Jaw"), TEXT("jaw_ctrl")}};
	if (const FString* Name = Center.Find(Role)) { return *Name; }
	static const TMap<FString, FString> Limbs = {
		{TEXT("Shoulder"), TEXT("clavicle")}, {TEXT("UpperArm"), TEXT("upperarm")},
		{TEXT("LowerArm"), TEXT("lowerarm")}, {TEXT("Hand"), TEXT("hand")},
		{TEXT("UpperLeg"), TEXT("thigh")}, {TEXT("LowerLeg"), TEXT("calf")},
		{TEXT("Foot"), TEXT("foot")}, {TEXT("Toes"), TEXT("ball")}, {TEXT("Eye"), TEXT("eye")}};
	if (const FString* Name = Limbs.Find(Role))
	{
		return *Name + TEXT("_") + Side + (Role == TEXT("Shoulder") || Role == TEXT("Eye") ? TEXT("_ctrl") : TEXT("_fk_ctrl"));
	}
	for (const TCHAR* Finger : {TEXT("Thumb"), TEXT("Index"), TEXT("Middle"), TEXT("Ring"), TEXT("Little")})
	{
		if (!Role.StartsWith(Finger)) { continue; }
		const int32 Joint = Role.EndsWith(TEXT("Proximal")) ? 1 : Role.EndsWith(TEXT("Intermediate")) ? 2 : 3;
		return FString::Printf(TEXT("%s_%02d_%s_ctrl"), *FString(Finger).ToLower(), Joint, *Side);
	}
	return TEXT("extra_") + Bone.ToString() + TEXT("_ctrl");
}

UControlRigRuntimeAsset* CreateRigAsset(const FString& LongPackageName)
{
	UControlRigAssetFactory* Factory = NewObject<UControlRigAssetFactory>();
	Factory->ParentClass = UControlRig::StaticClass();
	return Cast<UControlRigRuntimeAsset>(Factory->FactoryCreateNew(UControlRigRuntimeAsset::StaticClass(), CreatePackage(*LongPackageName),
		FName(*GetPackageObjectName(LongPackageName)), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
}

/** Body parts in the order Forwards Solve runs them; each part's parents come earlier. */
enum class EBodyPart : uint8
{
	Torso, Head, ShoulderL, ShoulderR, ArmL, ArmR, FingersL, FingersR, LegL, LegR, FootL, FootR, Extras
};

EBodyPart PartOfRole(const FUnityHumanoidControlLayout& Item)
{
	const bool bLeft = Item.Role.StartsWith(TEXT("Left"));
	const auto Sided = [bLeft](EBodyPart Left, EBodyPart Right) { return bLeft ? Left : Right; };
	if (Item.bFinger) { return Sided(EBodyPart::FingersL, EBodyPart::FingersR); }
	if (Item.Role.Contains(TEXT("Shoulder"))) { return Sided(EBodyPart::ShoulderL, EBodyPart::ShoulderR); }
	if (Item.Role.Contains(TEXT("Arm")) || Item.Role.EndsWith(TEXT("Hand"))) { return Sided(EBodyPart::ArmL, EBodyPart::ArmR); }
	if (Item.Role.Contains(TEXT("Toes"))) { return Sided(EBodyPart::FootL, EBodyPart::FootR); }
	if (Item.Role.Contains(TEXT("Leg")) || Item.Role.EndsWith(TEXT("Foot"))) { return Sided(EBodyPart::LegL, EBodyPart::LegR); }
	if (Item.Role == TEXT("Neck") || Item.Role == TEXT("Head") || Item.Role == TEXT("Jaw") || Item.Role.Contains(TEXT("Eye"))) { return EBodyPart::Head; }
	return EBodyPart::Torso;
}

/**
 * Humanoid bones take their role's part. A bone without a role that has Humanoid bones below it
 * runs with the earliest of their parts, so it is posed before them; the rest run last.
 */
TArray<EBodyPart> AssignBodyParts(const FReferenceSkeleton& Ref, const FUnityHumanoidControlRigLayout& Layout)
{
	const int32 Count = Ref.GetRawBoneNum();
	TArray<EBodyPart> Parts;
	Parts.Init(EBodyPart::Extras, Count);
	TArray<bool> HasHumanoidBelow;
	HasHumanoidBelow.Init(false, Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!Layout.Bones[Index].bExtra) { Parts[Index] = PartOfRole(Layout.Bones[Index]); }
	}
	for (int32 Index = Count - 1; Index > 0; --Index)
	{
		const int32 Parent = Ref.GetParentIndex(Index);
		if (Parent == INDEX_NONE || !Layout.Bones[Parent].bExtra || (Layout.Bones[Index].bExtra && !HasHumanoidBelow[Index])) { continue; }
		Parts[Parent] = HasHumanoidBelow[Parent] ? FMath::Min(Parts[Parent], Parts[Index]) : Parts[Index];
		HasHumanoidBelow[Parent] = true;
	}
	return Parts;
}

/**
 * Builds the hierarchy (bones, body controls, one FK control per bone, limb IK controls, channels
 * and finger curl proxies), stores the bindings as metadata, and builds the graph from standard
 * nodes, one function per body part (see UnityHumanoidControlRigGraph.cpp).
 */
bool PopulateRig(UControlRigRuntimeAsset* Rig, USkeletalMesh* Mesh, const FUnityHumanoidSkeletonPlan& Plan,
	FlilToonImportProgress EnterProgress, FString& OutReason)
{
	UControlRigEditorAsset* Editor = Cast<UControlRigEditorAsset>(Rig->GetEditorOnlyData());
	URigHierarchy* H = Rig->GetHierarchy();
	if (!Editor || !H) { OutReason = TEXT("The new Control Rig has no editable hierarchy."); return false; }
	Editor->SetAutoVMRecompile(false);
	ON_SCOPE_EXIT { Editor->SetAutoVMRecompile(true); };
	UControlRigShapeLibrary* Shapes = LoadObject<UControlRigShapeLibrary>(nullptr,
		TEXT("/ControlRig/Controls/DefaultGizmoLibraryNormalized.DefaultGizmoLibraryNormalized"));
	if (!Shapes) { OutReason = TEXT("The standard Control Rig shapes could not be loaded."); return false; }
	Rig->GetShapeLibraries() = {Shapes}; Rig->GetSourceHierarchyImport() = Mesh;
	Editor->SetPreviewMesh(Mesh, false);
	URigHierarchyController* HC = H->GetController(true);
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	const int32 Count = Ref.GetRawBoneNum();
	const double LayoutStart = FPlatformTime::Seconds();
	const FUnityHumanoidControlRigLayout Layout = BuildUnityHumanoidControlRigLayout(*Mesh, Plan);
	UE_LOG(LoglilToonHumanoidRig, Display, TEXT("HumanoidRigLayout seconds=%.6f"), FPlatformTime::Seconds() - LayoutStart);
	const double BindStart = FPlatformTime::Seconds();
	const double Height = Layout.Height;
	const int32 Hips = Plan.BoneIndices[TEXT("Hips")];
	const FVector Hip = Plan.GlobalPose[Hips].GetLocation();
	const FVector Floor = Hip - Layout.Up * ((Hip | Layout.Up) - Layout.Floor);
	const FTransform FloorFrame(Layout.BodyRotation, Floor), BodyFrame(Layout.BodyRotation, Hip);
	TArray<FRigElementKey> Controls;
	Controls.SetNum(Count);
	TSet<int32> IKJoints;
	for (const FUnityHumanoidLimb& Limb : GetUnityHumanoidLimbs())
	{
		IKJoints.Add(Plan.BoneIndices[Limb.Upper]); IKJoints.Add(Plan.BoneIndices[Limb.Lower]); IKJoints.Add(Plan.BoneIndices[Limb.End]);
	}
	// Body parts in Forwards Solve order. A bone without a Humanoid role joins the earliest part
	// below it (a helper between two joints runs before them); other such bones run last.
	const TArray<EBodyPart> PartOfBone = AssignBodyParts(Ref, Layout);
	FUnityHumanoidRigGraphSpec Spec;
	{
		TGuardValue<bool> Notifications(H->GetSuspendNotificationsFlag(), true);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 Parent = Ref.GetParentIndex(Index);
			if (HC->AddBone(Ref.GetBoneName(Index), Parent == INDEX_NONE ? FRigElementKey() : BoneKey(Ref, Parent),
				Plan.LocalPose[Index], false, ERigBoneType::Imported, false, false) != BoneKey(Ref, Index))
			{ OutReason = TEXT("Could not import the exact mesh bone hierarchy."); return false; }
		}
		const FLinearColor& Yellow = UnityHumanoidControlColors::Center;
		auto Placement = [&](FName Name, const FString& Label, FRigElementKey Parent, const FTransform& Offset, FName Shape, const FVector& Extent)
		{
			return AddControl(HC, *Shapes, Name, Parent, Offset, MakeControlSettings(ERigControlType::EulerTransform, Label, Shape, Yellow, true),
				Extent, FVector::ZeroVector, FQuat::Identity);
		};
		const FRigElementKey Global = Placement(TEXT("global_ctrl"), TEXT("Global"), {}, FloorFrame,
			TEXT("Hexagon_Thick"), FVector(Height * 0.35, Height * 0.35, Height * 0.01));
		// Without a separate root bone, a virtual root keeps the root_ctrl interface.
		const FRigElementKey VirtualRoot = Hips == 0 ? Placement(TEXT("root_ctrl"), TEXT("Root"), Global,
			FTransform::Identity, TEXT("Arrow_Thick"), FVector(Height * 0.16)) : FRigElementKey();
		const FRigElementKey BodyOffset = Placement(TEXT("body_offset_ctrl"), TEXT("Body Offset"),
			VirtualRoot.IsValid() ? VirtualRoot : Global, FTransform::Identity, TEXT("Square_Thick"),
			FVector(Height * 0.25, Height * 0.25, Height * 0.01));
		const FRigElementKey Body = Placement(TEXT("body_ctrl"), TEXT("Body"), BodyOffset,
			BodyFrame.GetRelativeTransform(FloorFrame), TEXT("Octagon_Thick"),
			Layout.Bones[Hips].ShapeExtent + FVector(Height * 0.04, Height * 0.04, 0));
		if (!Global.IsValid() || !BodyOffset.IsValid() || !Body.IsValid()) { OutReason = TEXT("Could not create body controls."); return false; }

		// One FK control per bone, parented like the bones. Its space Null follows the driver's
		// actual pose (the parent bone; the body or global control for pelvis, spine and root).
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (Index % 32 == 0 && !EnterProgress(0.f, FText::FromString(TEXT("Binding humanoid rig controls")))) { return false; }
			const FUnityHumanoidControlLayout& Item = Layout.Bones[Index];
			const int32 ParentIndex = Ref.GetParentIndex(Index);
			const bool bRoot = Index == 0 && Index != Hips;
			const bool bBody = Index == Hips || Item.Role == TEXT("Spine");
			const FName Name = bRoot ? FName(TEXT("root_ctrl")) : FName(*ControlName(Item.Role, Ref.GetBoneName(Index)));
			const FTransform Frame = bRoot ? FloorFrame : Item.Frame;
			FRigElementKey Parent = ParentIndex == INDEX_NONE ? BodyOffset : Controls[ParentIndex];
			if (bRoot) { Parent = Global; }
			if (bBody) { Parent = Body; }
			const FRigElementKey Driver = bRoot ? Global : bBody ? Body : ParentIndex == INDEX_NONE ? BodyOffset : BoneKey(Ref, ParentIndex);
			const FRigElementKey Space = HC->AddNull(FName(*(Name.ToString() + TEXT("_space"))), Parent, Frame, true, false, false);
			const bool bVisible = (bRoot || !Item.bExtra) && !IKJoints.Contains(Index);
			const FRigElementKey Control = bRoot
				? AddControl(HC, *Shapes, Name, Space, FTransform::Identity,
					MakeControlSettings(ERigControlType::EulerTransform, TEXT("Root"), TEXT("Arrow_Thick"), Item.Color, bVisible),
					FVector(Height * 0.16), FVector::ZeroVector, FQuat::Identity)
				: AddControl(HC, *Shapes, Name, Space, FTransform::Identity,
					MakeControlSettings(ERigControlType::EulerTransform, Item.Label, Item.Shape, Item.Color, bVisible),
					Item.ShapeExtent, Item.ShapeCenter, Item.ShapeRotation, Item.bShapeDepth);
			if (!Space.IsValid() || !Control.IsValid()) { OutReason = TEXT("Could not create semantic FK controls."); return false; }
			Controls[Index] = Control;
			if (Item.bExtra && !bRoot) { Spec.ExtrasShown.Add(Control); }
			Spec.AllFK.Add(Control);
			H->SetRigElementKeyMetadata(Control, UnityHumanoidRigMetadata::FKBone, BoneKey(Ref, Index));
			H->SetRigElementKeyMetadata(Control, UnityHumanoidRigMetadata::FKDriver, Driver);
			H->SetTransformMetadata(Control, UnityHumanoidRigMetadata::FKSpaceInDriver, Frame.GetRelativeTransform(H->GetGlobalTransform(Driver, true)));
			H->SetTransformMetadata(Control, UnityHumanoidRigMetadata::FKBoneInControl, Plan.GlobalPose[Index].GetRelativeTransform(Frame));
		}
		auto PartControls = [&](EBodyPart Part)
		{
			TArray<FRigElementKey> Keys;
			for (int32 Index = 0; Index < Count; ++Index) { if (PartOfBone[Index] == Part) { Keys.Add(Controls[Index]); } }
			return Keys;
		};
		Spec.Torso = {TEXT("Torso"), PartControls(EBodyPart::Torso)};
		Spec.Head = {TEXT("NeckAndHead"), PartControls(EBodyPart::Head)};
		Spec.Extras = {TEXT("AdditionalBones"), PartControls(EBodyPart::Extras)};
		for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
		{
			const TCHAR* Suffix = SideIndex == 0 ? TEXT("_L") : TEXT("_R");
			const FUnityHumanoidRigPart Shoulder{FString(TEXT("Shoulder")) + Suffix, PartControls(SideIndex == 0 ? EBodyPart::ShoulderL : EBodyPart::ShoulderR)};
			if (!Shoulder.Controls.IsEmpty()) { Spec.Shoulders.Add(Shoulder); }
			const FUnityHumanoidRigPart Foot{FString(TEXT("Foot")) + Suffix, PartControls(SideIndex == 0 ? EBodyPart::FootL : EBodyPart::FootR)};
			if (!Foot.Controls.IsEmpty()) { Spec.Feet.Add(Foot); }
		}
		const FRigElementKey ShowFingers[2] = {
			AddChannel(HC, TEXT("show_fingers_l"), TEXT("Show Left Fingers"), Global, true),
			AddChannel(HC, TEXT("show_fingers_r"), TEXT("Show Right Fingers"), Global, true)};
		const FRigElementKey ShowExtras = AddChannel(HC, TEXT("show_extra_fk"), TEXT("Show Additional Bones"), Global, false);
		if (!ShowFingers[0].IsValid() || !ShowFingers[1].IsValid() || !ShowExtras.IsValid())
		{ OutReason = TEXT("Could not create display settings."); return false; }
		Spec.ExtrasSwitch = ShowExtras.Name;

		for (const FUnityHumanoidLimb& Limb : GetUnityHumanoidLimbs())
		{
			const bool bLeft = FString(Limb.Chain).StartsWith(TEXT("Left"));
			const FString Side = bLeft ? TEXT("l") : TEXT("r");
			const FString SideName = bLeft ? TEXT("Left ") : TEXT("Right ");
			const FString Prefix = FString(Limb.bArm ? TEXT("arm_") : TEXT("leg_")) + Side;
			const int32 Indices[3] = {Plan.BoneIndices[Limb.Upper], Plan.BoneIndices[Limb.Lower], Plan.BoneIndices[Limb.End]};
			const FVector A = Plan.GlobalPose[Indices[0]].GetLocation(), B = Plan.GlobalPose[Indices[1]].GetLocation(), C = Plan.GlobalPose[Indices[2]].GetLocation();
			const double Length = FVector::Distance(A, B) + FVector::Distance(B, C);
			const FVector Line = (C - A).GetSafeNormal();
			FVector Bend = FVector::VectorPlaneProject(B - A, Line).GetSafeNormal();
			if (Bend.IsNearlyZero()) { Bend = FVector::VectorPlaneProject(Limb.bArm ? -Plan.Forward : Plan.Forward, Line).GetSafeNormal(); }
			// A valid straight limb can point along the body's forward axis.
			// Use its orthogonal body-up direction instead of rejecting that pose.
			if (Bend.IsNearlyZero()) { Bend = FVector::VectorPlaneProject(Limb.bArm ? -Layout.Up : Layout.Up, Line).GetSafeNormal(); }
			if (Bend.IsNearlyZero()) { OutReason = TEXT("Could not determine a stable pole direction."); return false; }
			const FTransform GoalFrame(Layout.BodyRotation, C);
			// The pole sits outside the limb's FK rings, so wide sleeves do not cover it.
			const double RingRadius = FMath::Max(Layout.Bones[Indices[0]].ShapeExtent.GetMax(), Layout.Bones[Indices[1]].ShapeExtent.GetMax());
			double PoleDistance = FMath::Max(Length * 0.5, RingRadius + Height * 0.04);
			// A joint bent slightly towards the body would carry both poles onto the midline; stop short so each
			// pole keeps at least half of its joint's distance from it. The pole stays in the bend plane.
			const double Lateral = (B - Hip) | Layout.Right;
			const double Inward = -(Bend | Layout.Right) * FMath::Sign(Lateral);
			if (Inward > UE_KINDA_SMALL_NUMBER) { PoleDistance = FMath::Max(FMath::Min(PoleDistance, FMath::Abs(Lateral) * 0.5 / Inward), Height * 0.05); }
			const FTransform PoleFrame(Layout.BodyRotation, B + Bend * PoleDistance);
			// The goal box encloses the hand or foot, including cuffs and boots.
			const FBox& Surface = Layout.Bones[Indices[2]].IKBounds;
			const double Size = FMath::Max(Layout.Bones[Indices[2]].ShapeExtent.GetMax(), Height * 0.035);
			const FVector GoalExtent = Surface.IsValid ? Surface.GetExtent().ComponentMax(FVector(Height * 0.018)) + FVector(Height * 0.015) : FVector(Size);
			const FVector GoalCenter = Surface.IsValid ? Surface.GetCenter() : FVector::ZeroVector;
			const FLinearColor& Color = bLeft ? UnityHumanoidControlColors::Left : UnityHumanoidControlColors::Right;
			const FRigElementKey Goal = AddControl(HC, *Shapes, FName(*(FString(Limb.bArm ? TEXT("hand_") : TEXT("foot_")) + Side + TEXT("_ik_ctrl"))),
				BodyOffset, GoalFrame.GetRelativeTransform(FloorFrame),
				MakeControlSettings(ERigControlType::EulerTransform, SideName + (Limb.bArm ? TEXT("Hand IK") : TEXT("Foot IK")), TEXT("Box_Thick"), Color, true),
				GoalExtent, GoalCenter, FQuat::Identity);
			const FRigElementKey Pole = AddControl(HC, *Shapes, FName(*(Prefix + TEXT("_pv_ctrl"))),
				BodyOffset, PoleFrame.GetRelativeTransform(FloorFrame),
				MakeControlSettings(ERigControlType::Position, SideName + (Limb.bArm ? TEXT("Elbow Direction") : TEXT("Knee Direction")), TEXT("Sphere_Solid"), Color, true),
				FVector(Height * 0.03), FVector::ZeroVector, FQuat::Identity);
			// A slash is a namespace separator in Anim Details; a shared suffix
			// would merge all four channels into one row.
			const FRigElementKey Switch = AddChannel(HC, FName(*(Prefix + TEXT("_fk_ik_switch"))),
				SideName + (Limb.bArm ? TEXT("Arm IK") : TEXT("Leg IK")), Global, true);
			if (!Goal.IsValid() || !Pole.IsValid() || !Switch.IsValid()) { OutReason = TEXT("Could not create limb IK controls."); return false; }
			// Solver frames: X towards the next joint, Y towards the bend side. TwoBoneIK falls back
			// on them only for a straight limb; otherwise the pose itself gives the bend.
			const FTransform UpperFrame(FRotationMatrix::MakeFromXY(B - A, Bend).ToQuat(), A);
			const FTransform LowerFrame(FRotationMatrix::MakeFromXY(C - B, Bend).ToQuat(), B);
			H->SetTransformMetadata(Goal, UnityHumanoidRigMetadata::LimbUpperFrame, UpperFrame.GetRelativeTransform(Plan.GlobalPose[Indices[0]]));
			H->SetTransformMetadata(Goal, UnityHumanoidRigMetadata::LimbLowerFrame, LowerFrame.GetRelativeTransform(Plan.GlobalPose[Indices[1]]));
			H->SetTransformMetadata(Goal, UnityHumanoidRigMetadata::LimbEndInGoal, Plan.GlobalPose[Indices[2]].GetRelativeTransform(H->GetGlobalTransform(Goal, true)));
			H->SetFloatMetadata(Goal, UnityHumanoidRigMetadata::LimbPoleDistance, static_cast<float>(FVector::Distance(H->GetGlobalTransform(Pole, true).GetLocation(), B)));
			FUnityHumanoidRigLimb Entry;
			const EBodyPart Part = Limb.bArm ? (bLeft ? EBodyPart::ArmL : EBodyPart::ArmR) : (bLeft ? EBodyPart::LegL : EBodyPart::LegR);
			Entry.Node = FString(Limb.bArm ? TEXT("Arm") : TEXT("Leg")) + (bLeft ? TEXT("_L") : TEXT("_R"));
			Entry.Controls = PartControls(Part);
			Entry.Upper = BoneKey(Ref, Indices[0]); Entry.Lower = BoneKey(Ref, Indices[1]); Entry.End = BoneKey(Ref, Indices[2]);
			Entry.Goal = Goal; Entry.Pole = Pole; Entry.Switch = Switch.Name;
			Entry.ShownWhenIK = {Goal, Pole};
			Entry.ShownWhenFK = {Controls[Indices[0]], Controls[Indices[1]], Controls[Indices[2]]};
			(Limb.bArm ? Spec.Arms : Spec.Legs).Add(MoveTemp(Entry));
		}

		TMap<FString, int32> RoleIndices;
		for (const auto& Assignment : Plan.BoneIndices)
		{
			const FString Role = Assignment.Key.Replace(TEXT(" "), TEXT(""));
			if (RoleIndices.Contains(Role)) { OutReason = TEXT("Ambiguous normalized Humanoid role: ") + Role; return false; }
			RoleIndices.Add(Role, Assignment.Value);
		}
		Spec.ResetControls = {Global, BodyOffset};
		if (VirtualRoot.IsValid()) { Spec.ResetControls.Add(VirtualRoot); }
		for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
		{
			const FString Side = SideIndex == 0 ? TEXT("Left") : TEXT("Right");
			const FString Suffix = SideIndex == 0 ? TEXT("l") : TEXT("r");
			FUnityHumanoidRigHand Hand;
			Hand.Node = FString(TEXT("Fingers")) + (SideIndex == 0 ? TEXT("_L") : TEXT("_R"));
			Hand.Controls = PartControls(SideIndex == 0 ? EBodyPart::FingersL : EBodyPart::FingersR);
			Hand.Switch = ShowFingers[SideIndex].Name;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (Layout.Bones[Index].bFinger && Layout.Bones[Index].Role.StartsWith(Side)) { Hand.Shown.Add(Controls[Index]); }
			}
			TArray<FRigElementKey> HandDriven;
			for (const TCHAR* Finger : {TEXT("Thumb"), TEXT("Index"), TEXT("Middle"), TEXT("Ring"), TEXT("Little")})
			{
				TArray<FRigElementKey> Driven;
				int32 First = INDEX_NONE;
				for (const TCHAR* Joint : {TEXT("Proximal"), TEXT("Intermediate"), TEXT("Distal")})
				{
					const int32* Index = RoleIndices.Find(Side + Finger + Joint);
					if (!Index) { continue; }
					if (First == INDEX_NONE) { First = *Index; }
					Driven.Add(Controls[*Index]); HandDriven.Add(Controls[*Index]);
				}
				if (Driven.IsEmpty()) { continue; }
				// A solid diamond over the first segment, just past the tip of its FK arrow.
				const FUnityHumanoidControlLayout& Base = Layout.Bones[First];
				const double Tip = Base.ShapeCenter.Z + Base.ShapeExtent.X;
				const double Diamond = FMath::Max(Base.ShapeExtent.X * 0.45, Height * 0.006);
				const FString FingerName = FString(Finger) == TEXT("Little") ? TEXT("pinky") : FString(Finger).ToLower();
				FRigControlSettings Settings = MakeControlSettings(ERigControlType::Rotator, Side + TEXT(" ") + Finger + TEXT(" Curl"),
					TEXT("Diamond_Solid"), UnityHumanoidControlColors::Proxy, true);
				Settings.AnimationType = ERigControlAnimationType::ProxyControl;
				Settings.DrivenControls = Driven;
				const FRigElementKey Proxy = AddControl(HC, *Shapes, FName(*(FingerName + TEXT("_curl_") + Suffix + TEXT("_ctrl"))),
					Controls[First], FTransform::Identity, Settings,
					FVector(Diamond), FVector(Base.ShapeCenter.X, 0, Tip + Diamond * 1.2), FQuat::Identity);
				if (!Proxy.IsValid()) { OutReason = TEXT("Could not create finger proxy: ") + Side + Finger; return false; }
				Hand.FingerProxies.Add(Proxy); Hand.Shown.Add(Proxy); Spec.ResetControls.Add(Proxy);
			}
			if (!HandDriven.IsEmpty())
			{
				// The hand proxy's X axis runs across the palm, so its roll reads as a grip.
				const int32 HandBone = Plan.BoneIndices.FindChecked(Side + TEXT("Hand"));
				const FTransform& Palm = Layout.HandFrames[SideIndex];
				const double Width = FMath::Max(Layout.HandWidths[SideIndex], Height * 0.025);
				const FTransform Frame(FRotationMatrix::MakeFromXZ(Palm.GetRotation().GetAxisY(), Palm.GetRotation().GetAxisZ()).ToQuat(), Palm.GetTranslation());
				const FBox Surface = Layout.Bones[HandBone].IKBounds.IsValid ? Layout.Bones[HandBone].IKBounds.TransformBy(
					FTransform(Layout.BodyRotation, Plan.GlobalPose[HandBone].GetTranslation()).GetRelativeTransform(Frame)) : FBox(ForceInit);
				// Only the shape floats above the back of the hand; the frame stays at the wrist.
				const FVector Center(0, 0, (Surface.IsValid ? Surface.Max.Z : Width * 0.25) + Width * 0.6);
				const FRigElementKey Space = HC->AddNull(FName(*(TEXT("hand_curl_") + Suffix + TEXT("_space"))),
					BoneKey(Ref, HandBone), Frame.GetRelativeTransform(Plan.GlobalPose[HandBone]), false, false, false);
				FRigControlSettings Settings = MakeControlSettings(ERigControlType::Rotator, Side + TEXT(" Hand Curl"),
					TEXT("Circle_Thick"), UnityHumanoidControlColors::Proxy, true);
				Settings.AnimationType = ERigControlAnimationType::ProxyControl;
				Settings.DrivenControls = HandDriven;
				Settings.FilteredChannels = {ERigControlTransformChannel::Roll};
				const FRigElementKey Proxy = Space.IsValid() ? AddControl(HC, *Shapes, FName(*(TEXT("hand_curl_") + Suffix + TEXT("_ctrl"))),
					Space, FTransform::Identity, Settings, FVector(Width * 0.6), Center,
					FQuat::FindBetweenNormals(FVector::ZAxisVector, FVector::XAxisVector)) : FRigElementKey();
				if (!Proxy.IsValid()) { OutReason = TEXT("Could not create whole-hand proxy."); return false; }
				Hand.HandProxy = Proxy; Hand.Shown.Add(Proxy); Spec.ResetControls.Add(Proxy);
			}
			if (!Hand.Controls.IsEmpty() || Hand.HandProxy.IsValid()) { Spec.Hands.Add(MoveTemp(Hand)); }
		}
		Spec.Body = Body;
		Spec.Pelvis = Controls[Hips];
	}
	UE_LOG(LoglilToonHumanoidRig, Display, TEXT("HumanoidRigBind seconds=%.6f"), FPlatformTime::Seconds() - BindStart);
	const double GraphStart = FPlatformTime::Seconds();
	if (!BuildUnityHumanoidControlRigGraph(*Editor, Spec, OutReason)) { return false; }
	UE_LOG(LoglilToonHumanoidRig, Display, TEXT("HumanoidRigGraph seconds=%.6f"), FPlatformTime::Seconds() - GraphStart);
	// The editor's run-count diagnostic sums every call of a shared function: the FK and display
	// loops visit their nodes about once per bone, so the default 256 would warn on large models.
	int32& NodeRunLimit = Editor->GetRigGraphDisplaySettings().NodeRunLimit;
	NodeRunLimit = FMath::Max(NodeRunLimit, H->Num());

	if (!EnterProgress(0.f, FText::FromString(TEXT("Compiling humanoid Control Rig")))) { return false; }
#if UE_VERSION_OLDER_THAN(5, 9, 0)
	Rig->GetSupportsControls() = true; Rig->GetExposesAnimatableControls() = true; Rig->GetSupportsInversion() = true;
#else
	Rig->SetSupportsControls(true); Rig->SetExposesAnimatableControls(true); Rig->SetSupportsInversion(true);
#endif
	const double CompileStart = FPlatformTime::Seconds();
	Editor->RecompileVM();
	UE_LOG(LoglilToonHumanoidRig, Display, TEXT("HumanoidRigCompile seconds=%.6f"), FPlatformTime::Seconds() - CompileStart);
	if (Editor->GetCompileLog().NumErrors > 0 || Editor->GetAssetStatus() == RVMA_Error)
	{ OutReason = TEXT("The generated Control Rig did not compile."); return false; }
	return true;
}
}

bool SetUnityHumanoidControlRigEarlySaveEnabled(bool bEnabled)
{
	const bool bPrevious = bSaveDuringBuildWait;
	bSaveDuringBuildWait = bEnabled;
	return bPrevious;
}

bool CreateUnityHumanoidControlRigAssets(FlilToonUnityPackageImportContext& Context, FlilToonImportProgress EnterProgress, bool bFinishProgress)
{
	if (!Context.Options.bCreateHumanoidControlRig) { return true; }
	TArray<FString> Guids; Context.SkeletalMeshesByGuid.GenerateKeyArray(Guids); Guids.Sort();
	TSet<USkeletalMesh*>& Seen = Context.ProcessedHumanoidControlRigMeshes;
	for (const FString& Guid : Guids)
	{
		const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(Guid);
		if (!Settings || !Settings->bHasAnimationType || Settings->AnimationType != 3) { continue; }
		const FUnityPackageFileEntry* const* EntryPtr = Context.EntriesByGuid.Find(Guid);
		const FUnityPackageFileEntry* Entry = EntryPtr ? *EntryPtr : nullptr;
		const FString SourcePath = Entry ? Entry->UnityPath : FString();
		TArray<USkeletalMesh*> Meshes = Context.SkeletalMeshesByGuid[Guid]; Meshes.Remove(nullptr);
		Meshes.Sort([](const USkeletalMesh& A, const USkeletalMesh& B) { return A.GetPathName() < B.GetPathName(); });
		for (USkeletalMesh* Mesh : Meshes)
		{
			if (Seen.Contains(Mesh)) { continue; }
			Seen.Add(Mesh);
			if (!EnterProgress(0.f, FText::FromString(TEXT("Creating Control Rig: ") + Mesh->GetName()))) { return false; }
			const double Start = FPlatformTime::Seconds();
			FUnityHumanoidSkeletonPlan Plan; FString Reason;
			if (!BuildUnityHumanoidSkeletonPlan(Context, Guid, *Mesh, Plan, Reason))
			{
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("HumanoidControlRigSkipped"), Reason, Guid, SourcePath, Mesh);
				continue;
			}
			const FString Folder = FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName()) / TEXT("ControlRig");
			const FString Path = MakeUniqueGeneratedPackagePath(Folder, FString(), TEXT("CR_"), Mesh->GetName());
			const double CreateStart = FPlatformTime::Seconds();
			UControlRigRuntimeAsset* Rig = CreateRigAsset(Path);
			UE_LOG(LoglilToonHumanoidRig, Display, TEXT("HumanoidRigAssetCreate seconds=%.6f"), FPlatformTime::Seconds() - CreateStart);
			if (Rig) { Context.TrackCreatedAsset(Rig); }
			if (!Rig || !PopulateRig(Rig, Mesh, Plan, EnterProgress, Reason))
			{
				if (!Reason.IsEmpty() || !Rig)
				{
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("HumanoidControlRigCreateFailed"),
						Reason.IsEmpty() ? TEXT("Could not create the Control Rig asset.") : Reason, Guid, SourcePath, Mesh);
				}
				Context.DiscardIncompleteAsset(Rig);
				if (!EnterProgress(0.f, FText::FromString(TEXT("Skipping failed Control Rig")))) { return false; }
				continue;
			}
			FAssetRegistryModule::AssetCreated(Rig); Rig->MarkPackageDirty();
			if (!bFinishProgress && bSaveDuringBuildWait)
			{
				// Honor the outer AssetImportTask's save policy. Only a completed rig
				// is saved here, while the next mesh is building asynchronously. The
				// final AssetTools save is dirty-only, so this package is written once.
				// It is already in the created-asset journal: any later failure or
				// cancellation deletes its on-disk package as well as its UObject.
				if (!UEditorLoadingAndSavingUtils::SavePackages({Rig->GetPackage()}, true))
				{
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("HumanoidControlRigSaveFailed"),
						TEXT("Could not save the generated Control Rig; the completed asset is retained for the final save."), Guid, SourcePath, Rig);
				}
			}
			AddGeneratedAsset(Context, TEXT("HumanoidControlRig"), Guid, SourcePath, Rig);
			AddGuidMapping(Context, Guid, SourcePath, Entry ? Entry->AssetHash : FString(), Rig);
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("HumanoidControlRigCreated"),
				TEXT("Created an editable humanoid Control Rig. Select global_ctrl for limb IK/FK and visibility settings."), Guid, SourcePath, Rig);
			UE_LOG(LoglilToonHumanoidRig, Display, TEXT("HumanoidRigCreate seconds=%.6f bones=%d asset=%s"),
				FPlatformTime::Seconds() - Start, Mesh->GetRefSkeleton().GetRawBoneNum(), *Rig->GetPathName());
		}
	}
	return !bFinishProgress || EnterProgress(0.f, FText::FromString(TEXT("Humanoid Control Rigs complete")));
}
