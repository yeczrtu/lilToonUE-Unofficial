#include "UnityHumanPoseEvaluator.h"
#include "Algo/Find.h"

#include "UnityAnimationClipPlayback.h"
#include "UnityAnimationCurves.h"
#include "Math/RotationMatrix.h"

// The Avatar evaluation tables and rules below (muscle angles, joint bases, default centres, twist distribution, body
// frame, centre of mass, human scale, translation DoF) were re-measured and verified through Unity's public API
// (HumanPoseHandler, HumanPose, Animator, HumanTrait, AvatarBuilder) and the serialized data of Avatars built from
// self-made rigs in Unity 2022.3. The Root/Motion rules further down were measured the same way, by evaluating
// clips through AnimationClipPlayable and AnimatorControllerPlayable.
namespace
{
using namespace UE::lilToon::UnityHuman;

FQuat SwingTwist(const FVector& Radians)
{
	// Unity's muscle swing uses tangent half angles, not Euler angles or an exponential map.
	// Verified against SetHumanPose poses.
	const FQuat Swing(0, FMath::Tan(Radians.Y * 0.5), FMath::Tan(Radians.Z * 0.5), 1);
	return Swing.GetNormalized() * FQuat(FVector(1, 0, 0), Radians.X);
}

FVector LimitSign(int32 Human)
{
	// Per-axis muscle direction relative to the joint basis below. Verified equal to the serialized m_Sgn of Avatars built
	// with AvatarBuilder and to the rotation direction of SetHumanPose sweeps.
	if (Human == 2) { return FVector(-1, -1, 1); }
	if (Human == 3) { return FVector(1, 1, -1); }
	if (Human == 4) { return FVector(-1, 1, -1); }
	if (Human == 6) { return FVector(1, -1, 1); }
	if (Human == 11 || Human == 13 || Human == 15 || Human == 17) { return FVector(1, 1, -1); }
	if (Human == 14 || Human == 16) { return FVector(-1, 1, 1); }
	if (Human == 21 || Human == 23) { return FVector(1, 1, -1); }
	if (Human == 22) { return FVector(1, -1, -1); }
	if (Human >= 24 && Human < 54)
	{
		const bool bRight = Human >= 39;
		const int32 Finger = ((Human - 24) % 15) / 3;
		const bool bProximal = (Human - 24) % 3 == 0;
		return FVector(bRight ? 1 : -1, bProximal && Finger <= 2 ? -1 : 1,
			Finger == 0 ? (bRight ? -1 : 1) : (bRight ? 1 : -1));
	}
	return FVector::OneVector;
}

FQuat DefaultCenter(int32 Human)
{
	// Universal default joint centers, represented as normalized tangent-half-angle quaternions.
	// The model's T-pose and limit overrides supply the actual joint basis and ranges.
	// Re-measured as the avatar-root-space rotation from the T-pose to the muscle-zero pose (SetHumanPose), obtained
	// from the serialized m_PreQ of self-built Avatars.
	FVector Center = FVector::ZeroVector;
	if (Human == 1 || Human == 2) { Center.X = -0.268; }
	else if (Human == 3 || Human == 4) { Center.X = 0.839; }
	else if (Human == 13) { Center = FVector(0, 0.268, 0.364); }
	else if (Human == 14) { Center = FVector(0, -0.268, -0.364); }
	else if (Human == 15) { Center.Y = 0.839; }
	else if (Human == 16) { Center.Y = -0.839; }
	else if (Human == 23) { Center.X = 0.09; }
	else if (Human >= 24 && Human < 54)
	{
		const double Side = Human < 39 ? 1.0 : -1.0;
		const int32 Finger = ((Human - 24) % 15) / 3;
		const bool bProximal = (Human - 24) % 3 == 0;
		if (Finger == 0) { Center = bProximal ? FVector(0, 0.125, 0.125) : FVector(0, -0.2, 0); }
		else if (bProximal)
		{
			const double Spread[] = {0, 0.08, 0.04, -0.04, -0.08};
			Center = FVector(0, Spread[Finger], 0.3);
		}
		else { Center.Z = 0.33; }
		Center *= Side;
	}
	return FQuat(Center.X, Center.Y, Center.Z, 1).GetNormalized();
}

void BuildWorld(const FUnityHumanPoseRig& Rig, const TArray<FTransform>& Local, TArray<FTransform>& OutWorld)
{
	OutWorld.SetNum(Local.Num());
	TArray<bool> Done; Done.Init(false, Local.Num());
	TFunction<void(int32)> Visit = [&](int32 Node)
	{
		if (Done[Node]) { return; }
		const int32 Parent = Rig.Parents[Node];
		if (Parent != INDEX_NONE) { Visit(Parent); OutWorld[Node] = Local[Node] * OutWorld[Parent]; }
		else { OutWorld[Node] = Local[Node]; }
		Done[Node] = true;
	};
	for (int32 Node = 0; Node < Local.Num(); ++Node) { Visit(Node); }
}

FVector Position(const FUnityHumanPoseRig& Rig, const TArray<FTransform>& World, int32 Human)
{
	return World[Rig.Joints[Human].Node].GetTranslation();
}

FQuat BodyFrame(const FUnityHumanPoseRig& Rig, const TArray<FTransform>& World)
{
	// Verified against HumanPose.bodyRotation. In a few extreme poses (body yawed about 90 degrees from the hips with
	// nonorthogonal up/right) Unity's yaw differs from this branch rule (11 of 7,540 measured samples).
	const FVector Up = (Position(Rig, World, 13) + Position(Rig, World, 14) -
		Position(Rig, World, 1) - Position(Rig, World, 2)).GetSafeNormal();
	const FVector Right = (Position(Rig, World, 14) - Position(Rig, World, 13) +
		Position(Rig, World, 2) - Position(Rig, World, 1)).GetSafeNormal();
	const int32 Hips = Rig.Joints[0].Node;
	const FQuat HipDelta = World[Hips].GetRotation() * Rig.ReferenceWorld[Hips].GetRotation().Inverse();
	const FQuat Swing = FQuat::FindBetweenNormals(FVector(0, 1, 0), HipDelta.UnrotateVector(Up));
	const FVector LocalRight = Swing.UnrotateVector(HipDelta.UnrotateVector(Right));
	// The two matrix-to-quaternion branches are not interchangeable when the
	// right/up estimates are nonorthogonal (for example after translation DOF).
	const double Yaw = LocalRight.X >= 0
		? 2.0 * FMath::Atan2(-LocalRight.Z, 1.0 + LocalRight.X)
		: 2.0 * FMath::Atan2(1.0 - LocalRight.X, -LocalRight.Z);
	return (HipDelta * Swing * FQuat(FVector(0, 1, 0), Yaw)).GetNormalized();
}

FVector CenterOfMass(const FUnityHumanPoseRig& Rig, const TArray<FTransform>& World)
{
	// Per-bone weights of the Avatar centre of mass (sum 82.5), with the toe and UpperChest rules below.
	// Weights re-measured by fitting humanScale * HumanPose.bodyPosition after SetHumanPose and checked against
	// Animator.bodyPosition; 82.5 is HumanTrait.GetBoneDefaultHierarchyMass(Hips).
	static const double Weights[] = {0, 9, 9, 7, 7, 2.8, 2.8, 5.25, 7.25, 6.5, 4.5,
		6.25, 6.25, 2, 1.25, 1, 1.75, 1.25, 1.25, 0.2, 0.2};
	FVector Center = FVector::ZeroVector;
	for (int32 Human = 0; Human < UE_ARRAY_COUNT(Weights); ++Human)
	{
		int32 Target = Human;
		if (Rig.Joints[Target].Node == INDEX_NONE && (Target == 19 || Target == 20)) { Target -= 14; }
		if (Rig.Joints[Target].Node != INDEX_NONE) { Center += Position(Rig, World, Target) * Weights[Human]; }
	}
	if (Rig.Joints[54].Node != INDEX_NONE)
	{
		Center += Position(Rig, World, 54) * 9.0 -
			(Position(Rig, World, 9) + Position(Rig, World, 11) + Position(Rig, World, 12)) * 3.0;
	}
	return Center / 82.5;
}

int32 TwistParent(int32 Human)
{
	// Twist distribution verified with the HumanDescription twist settings.
	switch (Human)
	{
	case 3: return 1; case 4: return 2; case 5: return 3; case 6: return 4;
	case 15: return 13; case 16: return 14; case 17: return 15; case 18: return 16;
	default: return INDEX_NONE;
	}
}

double TwistWeight(const FUnityHumanPoseRig& Rig, int32 Human)
{
	if (Human == 1 || Human == 2) { return Rig.Settings.UpperLegTwist; }
	if (Human == 3 || Human == 4) { return Rig.Settings.LowerLegTwist; }
	if (Human == 13 || Human == 14) { return Rig.Settings.UpperArmTwist; }
	if (Human == 15 || Human == 16) { return Rig.Settings.LowerArmTwist; }
	return 1.0;
}
}

bool BuildUnityHumanPoseRig(const FUnityModelImportSettings& Settings, FUnityHumanPoseRig& OutRig, FString& OutReason)
{
	using namespace UE::lilToon::UnityHuman;
	OutRig = {}; OutReason.Reset();
	auto Fail = [&](const FString& Reason) { OutReason = Reason; OutRig = {}; return false; };
	if (Settings.bInvalidHumanBoneMapping || Settings.bInvalidHumanDescription || Settings.HumanSkeleton.IsEmpty())
	{
		return Fail(TEXT("Avatar humanDescription is missing, invalid or ambiguous."));
	}
	OutRig.Settings = Settings;
	// ModelImporter also serializes Renderer transforms here. Repeated names in
	// unrelated branches cannot invalidate the human rig; only assigned joints
	// and their ancestor chains participate in Avatar evaluation.
	TSet<FString> Required;
	for (const auto& Assignment : Settings.HumanBoneNames)
	{
		FString Name = Assignment.Value;
		TSet<FString> Chain;
		while (!Name.IsEmpty())
		{
			if (Chain.Contains(Name)) { return Fail(TEXT("Cyclic Avatar skeleton hierarchy.")); }
			Chain.Add(Name);
			const FUnityHumanSkeletonBone* Match = nullptr;
			for (const auto& Node : Settings.HumanSkeleton)
			{
				if (Node.Name != Name) { continue; }
				if (Match) { return Fail(TEXT("Ambiguous Avatar ancestor: ") + Name); }
				Match = &Node;
			}
			if (!Match) { return Fail(TEXT("Missing Avatar ancestor: ") + Name); }
			Required.Add(Name); Name = Match->ParentName;
		}
	}
	for (const auto& Node : Settings.HumanSkeleton) { if (Required.Contains(Node.Name)) { OutRig.Nodes.Add(Node); } }
	TMap<FString, int32> NodesByName;
	TArray<FTransform> Local;
	for (int32 Index = 0; Index < OutRig.Nodes.Num(); ++Index)
	{
		const auto& Node = OutRig.Nodes[Index];
		if (NodesByName.Contains(Node.Name)) { return Fail(TEXT("Duplicate Avatar skeleton node: ") + Node.Name); }
		NodesByName.Add(Node.Name, Index); Local.Emplace(Node.Rotation, Node.Position, Node.Scale);
	}
	for (const auto& Node : OutRig.Nodes)
	{
		const int32* Parent = NodesByName.Find(Node.ParentName);
		OutRig.Parents.Add(Parent ? *Parent : INDEX_NONE);
	}
	for (int32 Index = 0; Index < OutRig.Parents.Num(); ++Index)
	{
		TSet<int32> Visited;
		for (int32 Node = Index; Node != INDEX_NONE; Node = OutRig.Parents[Node])
		{
			if (Visited.Contains(Node)) { return Fail(TEXT("Cyclic Avatar skeleton hierarchy.")); }
			Visited.Add(Node);
		}
	}
	BuildWorld(OutRig, Local, OutRig.ReferenceWorld);
	TSet<int32> AssignedNodes;
	for (int32 Human = 0; Human < BoneCount; ++Human)
	{
		const FString* Name = Settings.HumanBoneNames.Find(BoneNames[Human]);
		const int32* Node = Name ? NodesByName.Find(*Name) : nullptr;
		if (Node && AssignedNodes.Contains(*Node)) { return Fail(TEXT("Multiple human bones assigned to Avatar node: ") + *Name); }
		if (Node) { AssignedNodes.Add(*Node); }
		OutRig.Joints[Human].Node = Node ? *Node : INDEX_NONE;
		OutRig.Joints[Human].Sign = LimitSign(Human);
	}
	for (int32 Human : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18})
	{
		if (OutRig.Joints[Human].Node == INDEX_NONE) { return Fail(FString(TEXT("Avatar evaluation requires assigned bone: ")) + BoneNames[Human]); }
	}
	for (const auto& Muscle : Muscles)
	{
		OutRig.Joints[Muscle.Bone].Min[Muscle.Axis] = Muscle.Min;
		OutRig.Joints[Muscle.Bone].Max[Muscle.Axis] = Muscle.Max;
	}
	for (int32 Human = 0; Human < BoneCount; ++Human)
	{
		auto& Joint = OutRig.Joints[Human];
		if (Joint.Node == INDEX_NONE) { continue; }
		// Joint basis: X toward the next human bone (or a fixed axis), Z from a fixed reference axis. Rules verified
		// against the serialized m_PostQ / m_PreQ of self-built Avatars.
		int32 Child = INDEX_NONE;
		switch (Human)
		{
		case 0: Child = 7; break; case 7: Child = 8; break;
		case 8: Child = OutRig.Joints[54].Node != INDEX_NONE ? 54 : 9; break;
		case 54: Child = 9; break; case 9: Child = 10; break;
		case 1: Child = 3; break; case 2: Child = 4; break; case 3: Child = 5; break; case 4: Child = 6; break;
		case 11: Child = 13; break; case 12: Child = 14; break; case 13: Child = 15; break; case 14: Child = 16; break;
		case 15: Child = 17; break; case 16: Child = 18; break;
		default: break;
		}
		if (Human >= 24 && Human < 54 && (Human - 24) % 3 != 2) { Child = Human + 1; }
		FVector X = FVector::ZeroVector;
		const FVector P = Position(OutRig, OutRig.ReferenceWorld, Human);
		if (Child != INDEX_NONE && OutRig.Joints[Child].Node != INDEX_NONE)
		{
			X = (Position(OutRig, OutRig.ReferenceWorld, Child) - P).GetSafeNormal();
		}
		if (Human == 17 || Human == 18) { X = (P - Position(OutRig, OutRig.ReferenceWorld, Human - 2)).GetSafeNormal(); }
		if (Human >= 24 && Human < 54 && (Human - 24) % 3 == 2 && OutRig.Joints[Human - 1].Node != INDEX_NONE)
		{
			X = (P - Position(OutRig, OutRig.ReferenceWorld, Human - 1)).GetSafeNormal();
		}
		FVector Reference = FVector(0, 0, 1);
		if (Human == 0 || Human == 7 || Human == 8 || Human == 54 || Human == 9) { Reference = FVector(-1, 0, 0); }
		if (Human >= 1 && Human <= 4) { Reference = FVector(1, 0, 0); }
		if (Human == 15 || Human == 16 || (Human >= 24 && Human <= 26) || (Human >= 39 && Human <= 41)) { Reference = FVector(0, 1, 0); }
		if (Human == 10) { X = FVector(0, 1, 0); Reference = FVector(-1, 0, 0); }
		if (Human == 5 || Human == 6) { X = FVector(0, -1, 0); Reference = FVector(1, 0, 0); }
		if (Human >= 19 && Human <= 23) { X = FVector(0, 0, 1); Reference = FVector(1, 0, 0); }
		const FVector Y = FVector::CrossProduct(Reference, X).GetSafeNormal();
		if (X.IsNearlyZero() || Y.IsNearlyZero()) { return Fail(FString(TEXT("Degenerate Avatar joint basis: ")) + BoneNames[Human]); }
		const FQuat WorldBasis = FRotationMatrix::MakeFromXY(X, Y).ToQuat();
		const FQuat WorldRotation = OutRig.ReferenceWorld[Joint.Node].GetRotation();
		const int32 Parent = OutRig.Parents[Joint.Node];
		const FQuat ParentRotation = Parent != INDEX_NONE ? OutRig.ReferenceWorld[Parent].GetRotation() : FQuat::Identity;
		Joint.Post = WorldRotation.Inverse() * WorldBasis;
		Joint.Pre = ParentRotation.Inverse() * DefaultCenter(Human) * WorldBasis;
		if (const auto* Limit = Settings.HumanLimits.Find(BoneNames[Human]); Limit && !Limit->bUseDefaultValues)
		{
			Joint.Min = Limit->Min; Joint.Max = Limit->Max;
			// ModelImporter serializes the configuration UI's current muscle value
			// in limit.value. Unity does not add it to the Avatar neutral rotation.
			// The neutral basis comes from the configured skeleton pose above.
		}
	}
	OutRig.ReferenceBodyFrame = BodyFrame(OutRig, OutRig.ReferenceWorld);
	OutRig.ReferenceCenter = CenterOfMass(OutRig, OutRig.ReferenceWorld);
	// Verified equal to Animator.humanScale and the serialized m_Scale.
	OutRig.HumanScale = OutRig.ReferenceCenter.Y;
	if (!FMath::IsFinite(OutRig.HumanScale) || OutRig.HumanScale <= UE_SMALL_NUMBER) { return Fail(TEXT("Avatar human scale is invalid.")); }
	return true;
}

bool EvaluateUnityHumanPose(const FUnityHumanPoseRig& Rig, const FUnityAnimationClipData& Clip,
	float Time, TArray<FTransform>& OutLocalTransforms, TArray<FString>& OutUnresolved, bool bApplyLoopPose)
{
	using namespace UE::lilToon::UnityHuman;
	OutLocalTransforms.Reset();
	FUnityClipPlayback Playback(Clip);
	Playback.bLoopPose &= bApplyLoopPose;
	auto Evaluate = [&](const FUnityAnimationMorphCurveData& Curve) { return ApplyUnityLoopPose(Playback, Curve, Time, EvaluateUnityAnimationCurve(Curve, Time)); };
	FVector Angles[BoneCount] = {};
	TSet<FString> Consumed;
	for (const auto& Muscle : Muscles)
	{
		const auto* Curve = Clip.HumanoidCurvesByAttribute.Find(Muscle.Attribute);
		if (!Curve) { continue; }
		Consumed.Add(Muscle.Attribute);
		if (!Curve->bValid) { OutUnresolved.AddUnique(DescribeUnityAnimationBinding(*Curve)); continue; }
		if (Rig.Joints[Muscle.Bone].Node == INDEX_NONE && Muscle.Bone != 54)
		{
			OutUnresolved.AddUnique(FString(TEXT("Avatar has no receiving bone for muscle: ")) + Muscle.Attribute); continue;
		}
		const double Value = Evaluate(*Curve);
		const auto& Joint = Rig.Joints[Muscle.Bone];
		const double Degrees = Value * (Value >= 0 ? Joint.Max[Muscle.Axis] : -Joint.Min[Muscle.Axis]);
		Angles[Muscle.Bone][Muscle.Axis] = Degrees * Joint.Sign[Muscle.Axis] * (UE_PI / 180.0);
	}
	if (Rig.Joints[54].Node == INDEX_NONE)
	{
		// Unity combines normalized chest inputs before applying asymmetric limits (measured with SetHumanPose).
		for (const auto& Muscle : Muscles)
		{
			if (Muscle.Bone != 8) { continue; }
			const auto* ChestCurve = Clip.HumanoidCurvesByAttribute.Find(Muscle.Attribute);
			const FString UpperAttribute = FString(TEXT("Upper")) + Muscle.Attribute;
			const auto* UpperCurve = Clip.HumanoidCurvesByAttribute.Find(UpperAttribute);
			const double Value = (ChestCurve ? Evaluate(*ChestCurve) : 0.0) + (UpperCurve ? Evaluate(*UpperCurve) * 0.5 : 0.0);
			const auto& Chest = Rig.Joints[8];
			Angles[8][Muscle.Axis] = Value * (Value >= 0 ? Chest.Max[Muscle.Axis] : -Chest.Min[Muscle.Axis]) * Chest.Sign[Muscle.Axis] * (UE_PI / 180.0);
		}
	}
	for (const auto& Node : Rig.Nodes) { OutLocalTransforms.Emplace(Node.Rotation, Node.Position, Node.Scale); }
	for (int32 Human = 1; Human < BoneCount; ++Human)
	{
		const auto& Joint = Rig.Joints[Human];
		if (Joint.Node == INDEX_NONE) { continue; }
		FVector Radians = Angles[Human]; Radians.X *= TwistWeight(Rig, Human);
		FQuat Rotation = Joint.Pre * SwingTwist(Radians) * Joint.Post.Inverse();
		const int32 Parent = TwistParent(Human);
		if (Parent != INDEX_NONE)
		{
			const FQuat ParentPost = Rig.Joints[Parent].Post;
			Rotation = ParentPost * FQuat(FVector(1, 0, 0), Angles[Parent].X * (1.0 - TwistWeight(Rig, Parent))) * ParentPost.Inverse() * Rotation;
		}
		OutLocalTransforms[Joint.Node].SetRotation(Rotation.GetNormalized());
	}
	// Translation DoF: value * HumanScale along the parent human bone's joint basis.
	for (int32 Human = 1; Human < BoneCount; ++Human)
	{
		if (Human > 20 && Human != 54) { continue; }
		FVector Translation = FVector::ZeroVector;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FString Attribute = FString(BoneNames[Human]) + TEXT("TDOF.") + FString::Chr(TEXT("xyz")[Axis]);
			if (const auto* Curve = Clip.HumanoidCurvesByAttribute.Find(Attribute))
			{
				Consumed.Add(Attribute);
				if (!Curve->bValid) { OutUnresolved.AddUnique(DescribeUnityAnimationBinding(*Curve)); }
				Translation[Axis] = Evaluate(*Curve);
			}
		}
		const int32 Node = Rig.Joints[Human].Node;
		if (!Rig.Settings.bHasTranslationDoF || Node == INDEX_NONE || Translation.IsZero()) { continue; }
		const int32 ParentNode = Rig.Parents[Node];
		int32 ParentHuman = INDEX_NONE;
		for (int32 Ancestor = ParentNode; Ancestor != INDEX_NONE && ParentHuman == INDEX_NONE; Ancestor = Rig.Parents[Ancestor])
		{
			for (int32 Candidate = 0; Candidate < BoneCount; ++Candidate) { if (Rig.Joints[Candidate].Node == Ancestor) { ParentHuman = Candidate; break; } }
		}
		if (ParentHuman == INDEX_NONE)
		{
			OutUnresolved.AddUnique(FString(TEXT("No parent Avatar basis for translation DOF: ")) + BoneNames[Human]); continue;
		}
		const auto& ParentJoint = Rig.Joints[ParentHuman];
		const FQuat WorldBasis = Rig.ReferenceWorld[ParentJoint.Node].GetRotation() * ParentJoint.Post;
		const FVector Delta = Rig.ReferenceWorld[ParentNode].InverseTransformVector(WorldBasis.RotateVector(Translation * Rig.HumanScale));
		OutLocalTransforms[Node].AddToTranslation(Delta);
	}
	auto Sample = [&](const TCHAR* Attribute, float At, double Default)
	{
		const auto* Curve = Clip.HumanoidCurvesByAttribute.Find(Attribute);
		if (!Curve) { return Default; }
		Consumed.Add(Attribute);
		return static_cast<double>(EvaluateUnityAnimationCurve(*Curve, At, static_cast<float>(Default)));
	};
	// Motion curves are the separately stored root trajectory, not another body translation. When a clip
	// has them, Unity expresses the body relative to the initial Motion transform and ignores the clip's
	// Root Transform settings (bake, Based Upon, offsets). Preserve the original curves in the clip import record.
	bool bMotion = false;
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute)
	{
		if (Pair.Key.StartsWith(TEXT("MotionT.")) || Pair.Key.StartsWith(TEXT("MotionQ.")))
		{
			Consumed.Add(Pair.Key); bMotion = true;
			if (!Pair.Value.bValid) { OutUnresolved.AddUnique(DescribeUnityAnimationBinding(Pair.Value)); }
		}
	}
	const FString Origin = bMotion ? TEXT("Motion") : TEXT("Root");
	auto Initial = [&](const TCHAR* Suffix, float Default)
	{
		const auto* Curve = Clip.HumanoidCurvesByAttribute.Find(Origin + Suffix);
		return Curve ? EvaluateUnityAnimationCurve(*Curve, Clip.StartTime, Default) : Default;
	};
	if (bMotion && FQuat(Initial(TEXT("Q.x"), 0), Initial(TEXT("Q.y"), 0), Initial(TEXT("Q.z"), 0), Initial(TEXT("Q.w"), 1)).SizeSquared() <= UE_SMALL_NUMBER)
	{
		OutUnresolved.AddUnique(TEXT("MotionQ contains a zero quaternion.")); return false;
	}
	double Heading = bMotion ? 0.0 : FMath::DegreesToRadians(Clip.OrientationOffsetY);
	if (bMotion || !Clip.bKeepOriginalOrientation)
	{
		Heading += 2.0 * FMath::Atan2(Initial(TEXT("Q.y"), 0), Initial(TEXT("Q.w"), 1));
	}
	const FQuat Reorientation(FVector(0, 1, 0), -Heading);
	// The Body in the clip frame at a clip time.
	auto Body = [&](float At, FVector& OutPosition, FQuat& OutRotation)
	{
		OutRotation = FQuat(Sample(TEXT("RootQ.x"), At, 0), Sample(TEXT("RootQ.y"), At, 0), Sample(TEXT("RootQ.z"), At, 0), Sample(TEXT("RootQ.w"), At, 1));
		if (OutRotation.SizeSquared() <= UE_SMALL_NUMBER) { OutUnresolved.AddUnique(TEXT("RootQ contains a zero quaternion.")); return false; }
		OutRotation.Normalize();
		OutPosition = FVector(Sample(TEXT("RootT.x"), At, 0), Sample(TEXT("RootT.y"), At, 0), Sample(TEXT("RootT.z"), At, 0));
		if (bMotion || !Clip.bKeepOriginalPositionXZ)
		{
			OutPosition.X -= Initial(TEXT("T.x"), 0); OutPosition.Z -= Initial(TEXT("T.z"), 0);
		}
		if (bMotion || !Clip.bKeepOriginalPositionY) { OutPosition.Y -= UsesUnityFeetHeight(Clip) ? EvaluateUnityFeetHeight(Clip, Clip.StartTime) : Initial(TEXT("T.y"), 0); }
		if (!bMotion) { OutPosition.Y -= Clip.Level; }
		OutPosition = Reorientation.RotateVector(OutPosition); OutRotation = Reorientation * OutRotation;
		return true;
	};
	FVector BodyPosition; FQuat BodyRotation;
	if (!Body(Time, BodyPosition, BodyRotation)) { return false; }
	if (Playback.bLoopPose)
	{
		// Loop Pose spreads the start/stop difference of the Body relative to the Root Transform over
		// the cycle; the root trajectory is unchanged. The Root Transform is the identity at the start.
		const float Stop = static_cast<float>(Playback.Start + Playback.Length);
		FVector StartPosition, StopPosition; FQuat StartRotation, StopRotation;
		if (!Body(static_cast<float>(Playback.Start), StartPosition, StartRotation) || !Body(Stop, StopPosition, StopRotation)) { return false; }
		const FTransform StopRoot = EvaluateUnityRootTransform(Clip, Stop);
		const FQuat StopRelative = StopRoot.GetRotation().Inverse() * StopRotation;
		const FVector StopOffset = StopRoot.GetRotation().UnrotateVector(StopPosition - StopRoot.GetTranslation());
		const double U = Playback.LoopPoseWeight(Time);
		BodyPosition += BodyRotation.RotateVector(StopRelative.UnrotateVector(StartPosition - StopOffset) * U);
		BodyRotation = (BodyRotation * WeightUnityQuaternion(StopRelative.Inverse() * StartRotation, U)).GetNormalized();
	}
	TArray<FTransform> World; BuildWorld(Rig, OutLocalTransforms, World);
	const FQuat BodyDelta = BodyRotation * Rig.ReferenceBodyFrame * BodyFrame(Rig, World).Inverse();
	const int32 Hips = Rig.Joints[0].Node;
	const int32 Parent = Rig.Parents[Hips];
	const FTransform ParentWorld = Parent == INDEX_NONE ? FTransform::Identity : World[Parent];
	FTransform HipWorld = World[Hips];
	HipWorld.SetRotation((BodyDelta * HipWorld.GetRotation()).GetNormalized());
	OutLocalTransforms[Hips] = HipWorld.GetRelativeTransform(ParentWorld);
	BuildWorld(Rig, OutLocalTransforms, World);
	HipWorld.SetTranslation(HipWorld.GetTranslation() + BodyPosition * Rig.HumanScale - CenterOfMass(Rig, World));
	OutLocalTransforms[Hips] = HipWorld.GetRelativeTransform(ParentWorld);
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute)
	{
		if (Consumed.Contains(Pair.Key)) { continue; }
		// Unity reads saved goals only for Foot IK and OnAnimatorIK; the sequence builder reports them by Controller use.
		if (IsUnitySavedIKGoalAttribute(Pair.Key)) { if (!Pair.Value.bValid) { OutUnresolved.AddUnique(DescribeUnityAnimationBinding(Pair.Value)); } continue; }
		OutUnresolved.AddUnique(TEXT("Unsupported humanoid binding: ") + DescribeUnityAnimationBinding(Pair.Value));
	}
	return true;
}

FTransform EvaluateUnityRootTransform(const FUnityAnimationClipData& Clip, float Time)
{
	bool bMotion = false;
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute) { bMotion |= Pair.Key.StartsWith(TEXT("MotionT.")) || Pair.Key.StartsWith(TEXT("MotionQ.")); }
	// Unity moves the root by saved Motion curves as they are and ignores the clip's Root Transform settings for such clips.
	const bool bBakeRotation = !bMotion && Clip.bBakeRootRotation, bBakeY = !bMotion && Clip.bBakeRootPositionY, bBakeXZ = !bMotion && Clip.bBakeRootPositionXZ;
	auto Value = [&](const TCHAR* Suffix, float At, float Default)
	{
		const auto* Curve = Clip.HumanoidCurvesByAttribute.Find(FString(bMotion ? TEXT("Motion") : TEXT("Root")) + Suffix);
		return Curve ? EvaluateUnityAnimationCurve(*Curve, At, Default) : Default;
	};
	auto Heading = [&](float At) { return 2 * FMath::Atan2(Value(TEXT("Q.y"), At, 0), Value(TEXT("Q.w"), At, 1)); };
	// Based Upon Feet moves the root height with the lower saved foot goal instead of the Body, also when the Body keeps
	// its original height.
	const bool bFeet = UsesUnityFeetHeight(Clip);
	auto Position = [&](float At) { return FVector(Value(TEXT("T.x"), At, 0), bFeet ? EvaluateUnityFeetHeight(Clip, At) : Value(TEXT("T.y"), At, 0), Value(TEXT("T.z"), At, 0)); };
	// Unity moves the root by the heading change since the start and by the displacement in the clip
	// frame reoriented like the pose: the orientation offset, plus the start heading unless Based Upon
	// is Original (saved Motion: the start heading only). Baking an axis keeps it in the pose; it does
	// not change that frame.
	const double StartHeading = Heading(Clip.StartTime);
	const FQuat Reorientation(FVector(0, 1, 0), bMotion ? -StartHeading : -FMath::DegreesToRadians(Clip.OrientationOffsetY) - (Clip.bKeepOriginalOrientation ? 0.0 : StartHeading));
	FVector P = Position(Time) - Position(Clip.StartTime);
	if (bBakeXZ) { P.X = P.Z = 0; }
	if (bBakeY) { P.Y = 0; }
	return FTransform(FQuat(FVector(0, 1, 0), bBakeRotation ? 0.0 : Heading(Time) - StartHeading), Reorientation.RotateVector(P));
}

bool IsUnitySavedIKGoalAttribute(const FString& Attribute)
{
	for (const TCHAR* Goal : {TEXT("LeftFoot"), TEXT("RightFoot"), TEXT("LeftHand"), TEXT("RightHand")})
	{
		if (Attribute.StartsWith(FString(Goal) + TEXT("T.")) || Attribute.StartsWith(FString(Goal) + TEXT("Q."))) { return true; }
	}
	return false;
}

bool HasUnitySavedIKGoals(const FUnityAnimationClipData& Clip)
{
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute) { if (IsUnitySavedIKGoalAttribute(Pair.Key)) { return true; } }
	return false;
}

bool UsesUnityFeetHeight(const FUnityAnimationClipData& Clip)
{
	if (!Clip.bHeightFromFeet) { return false; }
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute) { if (Pair.Key.StartsWith(TEXT("MotionT.")) || Pair.Key.StartsWith(TEXT("MotionQ."))) { return false; } }
	return true;
}

double EvaluateUnityFeetHeight(const FUnityAnimationClipData& Clip, float Time)
{
	auto Sample = [&](const FString& Attribute, double Default)
	{
		const auto* Curve = Clip.HumanoidCurvesByAttribute.Find(Attribute);
		return Curve ? static_cast<double>(EvaluateUnityAnimationCurve(*Curve, Time, static_cast<float>(Default))) : Default;
	};
	FQuat Body(Sample(TEXT("RootQ.x"), 0), Sample(TEXT("RootQ.y"), 0), Sample(TEXT("RootQ.z"), 0), Sample(TEXT("RootQ.w"), 1));
	Body = Body.SizeSquared() > UE_SMALL_NUMBER ? Body.GetNormalized() : FQuat::Identity;
	double Height = TNumericLimits<double>::Max();
	for (const TCHAR* Foot : {TEXT("LeftFootT."), TEXT("RightFootT.")})
	{
		const FVector Goal(Sample(FString(Foot) + TEXT("x"), 0), Sample(FString(Foot) + TEXT("y"), 0), Sample(FString(Foot) + TEXT("z"), 0));
		Height = FMath::Min(Height, Body.RotateVector(Goal).Y);
	}
	return Sample(TEXT("RootT.y"), 0) + Height;
}
