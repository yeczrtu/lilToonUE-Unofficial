#include "lilToonSecondaryMotionKawaiiPhysicsBuilder.h"

#include "AnimGraphNode_ComponentToLocalSpace.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_LocalToComponentSpace.h"
#include "AnimGraphNode_Root.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/Skeleton.h"
#include "AnimationGraphSchema.h"
#include "EdGraph/EdGraph.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "lilToonSecondaryMotion.h"
#include "lilToonSecondaryMotionPostProcessBuilder.h"
#include "Misc/SecureHash.h"
#include "ReferenceSkeleton.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace
{
using FChain = FlilToonSecondaryMotionChain;
using FChainBone = FlilToonSecondaryMotionChainBone;
using FCollider = FlilToonSecondaryMotionCollider;
using FLimit = FlilToonKawaiiPhysicsLimit;
using FResult = FlilToonSecondaryMotionKawaiiPhysicsResult;
namespace SM = lilToon::SecondaryMotion;

/** KawaiiPhysics' default. With its fixed substepping one step is 1/TargetFramerate. */
constexpr int32 TargetFramerate = 60;
/** Tips farther than this from the node's bone axis are still placed along it. */
constexpr float TipAxisToleranceDeg = 30.f;
/** KawaiiPhysics turns a zero angle limit off; a locked chain keeps this much. */
constexpr float MinAngleLimitDeg = 0.1f;
/** Package metadata holding the fingerprint of the AnimBP as last generated. */
const TCHAR* KawaiiPhysicsFingerprintKey = TEXT("lilToon.GeneratedFingerprint");

float Evaluate(const FlilToonSecondaryMotionScalar& Scalar, const FChainBone& Bone)
{
	return Scalar.Evaluate(Bone.Bone, Bone.NormalizedDepth, Bone.NormalizedLength);
}

struct FStep
{
	float Stiffness = 0.f;
	float Damping = 0.f;
	/** The target damping is lighter than the stiffness pull allows. */
	bool bDampingRaised = false;
	/** The target is beyond what one step at the frame rate can follow. */
	bool bClamped = false;
};

/**
 * KawaiiPhysics steps each bone as v = (x - x_prev)(1 - D), x += v, x += S (pose - x). Around a
 * still pose the offset follows e[n+1] = (1-S)((2-D) e[n] - (1-D) e[n-1]), whose two roots have
 * the sum (1-S)(2-D) and the product (1-S)(1-D). S and D are solved so that those roots are the
 * ones of e'' + c e' + w^2 e = 0 sampled at the frame rate (z = exp(s/F)): the same frequency and
 * decay, with c = 2 zeta w + air damping.
 */
FStep MatchPoles(double FrequencyHz, double DampingRatio, double AirDamping, double Framerate)
{
	FStep Step;
	const double W = UE_DOUBLE_TWO_PI * FMath::Max(FrequencyHz, 0.0);
	const double C = 2.0 * FMath::Max(DampingRatio, 0.0) * W + FMath::Max(AirDamping, 0.0);
	const double Dt = 1.0 / Framerate;
	const double Product = FMath::Exp(-C * Dt);
	const double Discriminant = 0.25 * C * C - W * W;
	double Sum = 0.0, Angle = 0.0;
	if (Discriminant < 0.0)
	{
		Angle = FMath::Sqrt(-Discriminant) * Dt;
		Sum = 2.0 * FMath::Exp(-0.5 * C * Dt) * FMath::Cos(Angle);
	}
	else
	{
		const double Root = FMath::Sqrt(Discriminant);
		Sum = FMath::Exp((-0.5 * C + Root) * Dt) + FMath::Exp((-0.5 * C - Root) * Dt);
	}
	double Keep = Sum - Product;
	double Damping = Keep > UE_DOUBLE_SMALL_NUMBER ? 1.0 - Product / Keep : 1.0;
	if (Damping < 0.0)
	{
		// The pull toward the pose damps on its own, so lighter damping is out of reach. Keep the
		// frequency without velocity damping: z^2 - 2(1-S)z + (1-S) has its roots at that angle.
		Keep = FMath::Square(FMath::Cos(Angle));
		Damping = 0.0;
		Step.bDampingRaised = true;
	}
	const double Stiffness = 1.0 - Keep;
	Step.bClamped = Stiffness < -1.e-6 || Stiffness > 1.0 + 1.e-6 || Damping > 1.0 + 1.e-6;
	Step.Stiffness = static_cast<float>(FMath::Clamp(Stiffness, 0.0, 1.0));
	Step.Damping = static_cast<float>(FMath::Clamp(Damping, 0.0, 1.0));
	return Step;
}

/**
 * Appends the limits of one collider. The model's collider frame is in cm in the bone's unscaled
 * frame; KawaiiPhysics applies offsets in the bone's frame with its scale (BCS_BoneSpace), so the
 * offset is divided by the bone's reference scale (100 on armatures that carry an FBX unit scale).
 */
void AddLimits(const FCollider& Collider, const FTransform& BoneReference, TArray<FLimit>& OutLimits, int32& OutDropped)
{
	const FVector Scale = BoneReference.GetScale3D();
	auto Unscale = [&Scale](const FVector& Location)
	{
		return FVector(FMath::IsNearlyZero(Scale.X) ? Location.X : Location.X / Scale.X,
			FMath::IsNearlyZero(Scale.Y) ? Location.Y : Location.Y / Scale.Y,
			FMath::IsNearlyZero(Scale.Z) ? Location.Z : Location.Z / Scale.Z);
	};
	const FTransform Frame(Collider.LocalTransform.GetRotation(), Collider.LocalTransform.GetLocation());
	auto Add = [&](FLimit::EShape Shape, const FVector& Center) -> FLimit&
	{
		FLimit& Limit = OutLimits.AddDefaulted_GetRef();
		Limit.Shape = Shape;
		Limit.DrivingBone = Collider.Bone;
		Limit.OffsetLocation = Unscale(Frame.TransformPositionNoScale(Center));
		Limit.OffsetRotation = Frame.Rotator();
		return Limit;
	};
	switch (Collider.Shape)
	{
	case ElilToonSecondaryMotionColliderShape::Sphere:
	{
		FLimit& Limit = Add(FLimit::EShape::Sphere, FVector::ZeroVector);
		Limit.Radius = Collider.RadiusCm;
		Limit.bInner = Collider.bInside;
		break;
	}
	case ElilToonSecondaryMotionColliderShape::Capsule:
		if (Collider.bInside) { ++OutDropped; break; }
		for (const SM::FCapsuleSegment& Segment : SM::SplitCapsule(Collider))
		{
			// KawaiiPhysics skips capsules without length.
			const bool bSphere = Segment.LengthCm <= UE_KINDA_SMALL_NUMBER;
			FLimit& Limit = Add(bSphere ? FLimit::EShape::Sphere : FLimit::EShape::Capsule, Segment.Center);
			Limit.Radius = Segment.RadiusCm;
			Limit.Length = Segment.LengthCm;
		}
		break;
	case ElilToonSecondaryMotionColliderShape::Plane:
		Add(FLimit::EShape::Plane, FVector::ZeroVector);
		break;
	case ElilToonSecondaryMotionColliderShape::Box:
		if (Collider.bInside) { ++OutDropped; break; }
		Add(FLimit::EShape::Box, FVector::ZeroVector).Extent = Collider.BoxExtentCm * 0.5;
		break;
	}
}

/** A KawaiiPhysics bone that carries model values: a skeleton bone, or the tip dummy beyond a leaf. */
struct FKawaiiPhysicsElement
{
	const FChainBone* Bone = nullptr;
	int32 Chain = INDEX_NONE;
	float LengthFromRoot = 0.f;
	float Position = 0.f;
};

struct FTip
{
	const FChainBone* Bone = nullptr;
	int32 Chain = INDEX_NONE;
};

/** What KawaiiPhysics simulates from one root: its descendants down to the excluded bones. */
struct FTree
{
	int32 Root = INDEX_NONE;
	/** Depth first, parents before children. */
	TArray<int32> Bones;
	/** Bones without a simulated child, which KawaiiPhysics extends with a tip dummy. */
	TArray<int32> Leaves;
	TArray<FName> Exclude;
};

/** Settings that KawaiiPhysics cannot represent exactly, counted per node for one message each. */
struct FApproximations
{
	int32 DefaultLimits = 0, ApproximatedLimits = 0, Conflicts = 0, DampingRaised = 0, Clamped = 0, GravityAveraged = 0;
	int32 Follow = 0, Friction = 0, Stretch = 0, Unreachable = 0, EmptyRoots = 0, UntippedLeaves = 0, OffAxisTips = 0;
	int32 InsideDropped = 0, CollidersMerged = 0, CollisionMixed = 0;
};
}

TArray<FlilToonSecondaryMotionKawaiiPhysicsNodePlan> PlanSecondaryMotionKawaiiPhysicsNodes(const UlilToonSecondaryMotionAsset& Source,
	const FReferenceSkeleton& RefSkeleton, FResult& OutResult)
{
	auto Message = [&OutResult](EMessageSeverity::Type Severity, const TCHAR* Code, const FString& Text)
	{
		OutResult.Messages.Add({Severity, Code, Text});
	};
	TArray<FlilToonSecondaryMotionKawaiiPhysicsNodePlan> Plans;
	const int32 NumBones = RefSkeleton.GetRawBoneNum();
	const TArray<FTransform>& LocalPose = RefSkeleton.GetRawRefBonePose();
	TArray<TArray<int32>> Children;
	Children.SetNum(NumBones);
	TArray<FTransform> GlobalPose;
	GlobalPose.SetNum(NumBones);
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		const int32 Parent = RefSkeleton.GetRawParentIndex(Bone);
		GlobalPose[Bone] = Parent == INDEX_NONE ? LocalPose[Bone] : LocalPose[Bone] * GlobalPose[Parent];
		if (Parent != INDEX_NONE) { Children[Parent].Add(Bone); }
	}

	TArray<bool> Converted;
	Converted.Init(false, Source.Chains.Num());
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex)
	{
		const FChain& Chain = Source.Chains[ChainIndex];
		if (!Chain.bEnabled)
		{
			Message(EMessageSeverity::Info, TEXT("SecondaryMotionChainDisabled"), FString::Printf(TEXT("Chain %s is disabled and was not converted."), *Chain.Name.ToString()));
			continue;
		}
		const FChainBone* Missing = Chain.Bones.FindByPredicate([&RefSkeleton](const FChainBone& Bone) { return !Bone.bVirtualTip && RefSkeleton.FindBoneIndex(Bone.Bone) == INDEX_NONE; });
		if (Missing || RefSkeleton.FindBoneIndex(Chain.RootBone) == INDEX_NONE)
		{
			Message(EMessageSeverity::Warning, TEXT("SecondaryMotionBoneMissing"), FString::Printf(TEXT("Chain %s was not converted: bone %s is not in the skeleton."),
				*Chain.Name.ToString(), Missing ? *Missing->Bone.ToString() : *Chain.RootBone.ToString()));
			continue;
		}
		Converted[ChainIndex] = true;
	}
	const TArray<int32> Levels = SM::ComputeChainLevels(Source, RefSkeleton, Converted);

	// One node per source component and level; chains without a source get a node each.
	struct FGroup
	{
		int32 SourceIndex = INDEX_NONE;
		int32 Level = 0;
		TArray<int32> Chains;
	};
	TArray<FGroup> Groups;
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex)
	{
		if (!Converted[ChainIndex]) { continue; }
		const int32 SourceIndex = Source.Chains[ChainIndex].SourceIndex;
		FGroup* Group = SourceIndex == INDEX_NONE ? nullptr : Groups.FindByPredicate([&](const FGroup& Candidate)
		{
			return Candidate.SourceIndex == SourceIndex && Candidate.Level == Levels[ChainIndex];
		});
		if (!Group)
		{
			Group = &Groups.AddDefaulted_GetRef();
			Group->SourceIndex = SourceIndex;
			Group->Level = Levels[ChainIndex];
		}
		Group->Chains.Add(ChainIndex);
	}
	Groups.StableSort([](const FGroup& A, const FGroup& B) { return A.Level < B.Level; });

	FApproximations Approx;
	TSet<int32> UsedLinks;
	TSet<FName> MissingColliderBones;
	for (const FGroup& Group : Groups)
	{
		FlilToonSecondaryMotionKawaiiPhysicsNodePlan Plan;
		FlilToonKawaiiPhysicsNodeSettings& Node = Plan.Settings;
		Node.TargetFramerate = TargetFramerate;

		// Chains that share a root bone share one KawaiiPhysics root.
		TArray<int32> RootBones;
		TMap<int32, int32> ChainOfBone;
		TMap<int32, const FChainBone*> ElementOfBone;
		TMap<int32, FTip> TipOfBone;
		for (const int32 ChainIndex : Group.Chains)
		{
			const FChain& Chain = Source.Chains[ChainIndex];
			RootBones.AddUnique(RefSkeleton.FindBoneIndex(Chain.RootBone));
			for (const FChainBone& Bone : Chain.Bones)
			{
				if (Bone.Parent.IsNone()) { continue; }
				if (Bone.bVirtualTip)
				{
					TipOfBone.Add(RefSkeleton.FindBoneIndex(Bone.Parent), {&Bone, ChainIndex});
					continue;
				}
				const int32 Index = RefSkeleton.FindBoneIndex(Bone.Bone);
				ChainOfBone.Add(Index, ChainIndex);
				ElementOfBone.Add(Index, &Bone);
			}
		}

		// KawaiiPhysics simulates every descendant of a root; bones outside the chains are excluded with their subtrees.
		TArray<FTree> Trees;
		int32 Reached = 0;
		for (const int32 Root : RootBones)
		{
			FTree Tree;
			Tree.Root = Root;
			TFunction<void(int32)> Visit = [&](int32 Bone)
			{
				bool bSimulatedChild = false;
				for (const int32 Child : Children[Bone])
				{
					if (!ChainOfBone.Contains(Child)) { Tree.Exclude.Add(RefSkeleton.GetBoneName(Child)); continue; }
					Tree.Bones.Add(Child);
					bSimulatedChild = true;
					Visit(Child);
				}
				if (!bSimulatedChild) { Tree.Leaves.Add(Bone); }
			};
			Visit(Root);
			Reached += Tree.Bones.Num();
			if (Tree.Bones.IsEmpty() && !TipOfBone.Contains(Root)) { ++Approx.EmptyRoots; continue; }
			Trees.Add(MoveTemp(Tree));
		}
		Approx.Unreachable += ChainOfBone.Num() - Reached;
		if (Trees.IsEmpty()) { continue; }

		// One tip dummy length and axis per node: KawaiiPhysics extends every leaf the same way.
		TArray<float> TipLengths;
		TArray<FVector> TipDirections;
		FVector DirectionSum = FVector::ZeroVector;
		int32 Untipped = 0;
		for (const FTree& Tree : Trees)
		{
			for (const int32 Leaf : Tree.Leaves)
			{
				const FTip* Tip = TipOfBone.Find(Leaf);
				if (!Tip) { ++Untipped; continue; }
				TipLengths.Add(Tip->Bone->TipOffsetCm.Size());
				TipDirections.Add(Tip->Bone->TipOffsetCm.GetSafeNormal());
				DirectionSum += TipDirections.Last();
			}
		}
		if (!TipLengths.IsEmpty())
		{
			TipLengths.Sort();
			Node.DummyBoneLength = TipLengths[TipLengths.Num() / 2];
			const FVector Abs = DirectionSum.GetAbs();
			const int32 Axis = Abs.X >= Abs.Y && Abs.X >= Abs.Z ? 0 : Abs.Y >= Abs.Z ? 1 : 2;
			const bool bNegative = DirectionSum[Axis] < 0.0;
			Node.BoneForwardAxis = static_cast<ElilToonKawaiiPhysicsAxis>(Axis * 2 + (bNegative ? 1 : 0));
			FVector AxisVector = FVector::ZeroVector;
			AxisVector[Axis] = bNegative ? -1.0 : 1.0;
			const double MinCos = FMath::Cos(FMath::DegreesToRadians(TipAxisToleranceDeg));
			for (const FVector& Direction : TipDirections) { Approx.OffAxisTips += (Direction | AxisVector) < MinCos ? 1 : 0; }
			Approx.UntippedLeaves += Untipped;
		}

		// Length rates from each root as KawaiiPhysics computes them (CalcBoneLength): reference
		// local translations, the dummy length for tips, over the longest path of that root.
		TArray<FKawaiiPhysicsElement> Elements;
		for (const FTree& Tree : Trees)
		{
			TMap<int32, float> LengthOf;
			LengthOf.Add(Tree.Root, 0.f);
			float Total = 0.f;
			const int32 First = Elements.Num();
			for (const int32 Bone : Tree.Bones)
			{
				const float Length = LengthOf[RefSkeleton.GetRawParentIndex(Bone)] + static_cast<float>(LocalPose[Bone].GetLocation().Size());
				LengthOf.Add(Bone, Length);
				Total = FMath::Max(Total, Length);
				Elements.Add({ElementOfBone[Bone], ChainOfBone[Bone], Length, 0.f});
			}
			if (Node.DummyBoneLength > 0.f)
			{
				for (const int32 Leaf : Tree.Leaves)
				{
					const float Length = LengthOf[Leaf] + Node.DummyBoneLength;
					Total = FMath::Max(Total, Length);
					if (const FTip* Tip = TipOfBone.Find(Leaf)) { Elements.Add({Tip->Bone, Tip->Chain, Length, 0.f}); }
				}
			}
			for (int32 Index = First; Index < Elements.Num(); ++Index)
			{
				Elements[Index].Position = Total > 0.f && Elements[Index].LengthFromRoot > 0.f ? Elements[Index].LengthFromRoot / Total : 0.f;
			}
			Node.Roots.Add({RefSkeleton.GetBoneName(Tree.Root), Tree.Exclude});
			OutResult.Bones += Tree.Bones.Num();
		}

		// Each element takes its own chain's parameters; the node holds them as base values and curves.
		TArray<float> Positions, Stiffness, Damping, World, Radius, Angle, Gravity;
		bool bDampingRaised = false, bClamped = false, bDefaultLimit = false, bApproximatedLimit = false, bFollow = false, bFriction = false, bStretch = false;
		for (const FKawaiiPhysicsElement& Element : Elements)
		{
			const FlilToonSecondaryMotionParameters& P = Source.Chains[Element.Chain].Parameters;
			const FChainBone& Bone = *Element.Bone;
			Positions.Add(Element.Position);
			const FStep Step = MatchPoles(Evaluate(P.RestoreFrequencyHz, Bone), Evaluate(P.RestoreDampingRatio, Bone), Evaluate(P.AirDampingHz, Bone), TargetFramerate);
			Stiffness.Add(Step.Stiffness);
			Damping.Add(Step.Damping);
			bDampingRaised |= Step.bDampingRaised;
			bClamped |= Step.bClamped;
			// World damping is the share of the character's movement that the bones follow rigidly.
			World.Add(FMath::Clamp(1.f - Evaluate(P.InertiaAmount, Bone), 0.f, 1.f));
			Radius.Add(FMath::Max(Evaluate(P.CollisionRadiusCm, Bone), 0.f));
			float Limit = SM::DefaultAngleLimitDeg;
			switch (P.AngleLimitType)
			{
			case ElilToonSecondaryMotionAngleLimitType::None: bDefaultLimit = true; break;
			case ElilToonSecondaryMotionAngleLimitType::Cone: Limit = Evaluate(P.AngleLimitDeg, Bone); break;
			default:
				// Hinge and polar limits have two half-angles; a cone of the wider one keeps every allowed pose.
				Limit = FMath::Max(Evaluate(P.AngleLimitDeg, Bone), Evaluate(P.AngleLimitDeg2, Bone));
				bApproximatedLimit = true;
				break;
			}
			Angle.Add(FMath::Clamp(Limit, MinAngleLimitDeg, 180.f));
			Gravity.Add(Evaluate(P.GravityScale, Bone));
			bFollow |= Evaluate(P.DirectionalFollow, Bone) < 0.99f;
			bFriction |= Evaluate(P.Friction, Bone) > 0.f;
			bStretch |= Evaluate(P.MaxStretchRatio, Bone) > 0.f;
		}
		Node.Stiffness = SM::SplitIntoMultiplier(Stiffness, Positions, Node.StiffnessCurve, Approx.Conflicts);
		Node.Damping = SM::SplitIntoMultiplier(Damping, Positions, Node.DampingCurve, Approx.Conflicts);
		Node.WorldDampingLocation = SM::SplitIntoMultiplier(World, Positions, Node.WorldDampingLocationCurve, Approx.Conflicts);
		Node.WorldDampingRotation = Node.WorldDampingLocation;
		Node.WorldDampingRotationCurve = Node.WorldDampingLocationCurve;
		Node.Radius = SM::SplitIntoMultiplier(Radius, Positions, Node.RadiusCurve, Approx.Conflicts);
		Node.LimitAngle = SM::SplitIntoMultiplier(Angle, Positions, Node.LimitAngleCurve, Approx.Conflicts);
		Approx.DampingRaised += bDampingRaised ? 1 : 0;
		Approx.Clamped += bClamped ? 1 : 0;
		Approx.DefaultLimits += bDefaultLimit ? 1 : 0;
		Approx.ApproximatedLimits += bApproximatedLimit ? 1 : 0;
		Approx.Follow += bFollow ? 1 : 0;
		Approx.Friction += bFriction ? 1 : 0;
		Approx.Stretch += bStretch ? 1 : 0;

		// KawaiiPhysics has one gravity vector per node.
		float GravitySum = 0.f;
		for (const float Value : Gravity) { GravitySum += Value; }
		const float GravityMean = Gravity.IsEmpty() ? 0.f : GravitySum / Gravity.Num();
		Approx.GravityAveraged += !Gravity.IsEmpty() && FMath::Max(Gravity) - FMath::Min(Gravity) > 1.e-3f ? 1 : 0;
		const FVector Direction = Source.Chains[Group.Chains[0]].Parameters.GravityDirection.GetSafeNormal(UE_SMALL_NUMBER, FVector(0.0, 0.0, -1.0));
		Node.Gravity = FMath::IsNearlyZero(GravityMean) ? FVector::ZeroVector : Direction * GravityMean * SM::StandardGravityCm;

		// Limits act on every bone of the node, so its chains share the union of their colliders.
		TArray<FName> ColliderIds;
		bool bCollides = false, bAllCollide = true, bSetsDiffer = false;
		TOptional<TArray<FName>> FirstSet;
		for (const int32 ChainIndex : Group.Chains)
		{
			const FChain& Chain = Source.Chains[ChainIndex];
			if (!Chain.bAllowCollision) { bAllCollide = false; continue; }
			bCollides = true;
			TArray<FName> Set = Chain.Colliders;
			Set.Append(Chain.InsideColliders);
			Set.Sort(FNameLexicalLess());
			if (!FirstSet.IsSet()) { FirstSet = Set; }
			bSetsDiffer |= Set != FirstSet.GetValue();
			for (const FName Id : Set) { ColliderIds.AddUnique(Id); }
		}
		Approx.CollisionMixed += bCollides && !bAllCollide ? 1 : 0;
		Approx.CollidersMerged += bSetsDiffer ? 1 : 0;
		for (const FName Id : ColliderIds)
		{
			const FCollider* Collider = Source.FindCollider(Id);
			const int32 Bone = Collider ? RefSkeleton.FindBoneIndex(Collider->Bone) : INDEX_NONE;
			if (Bone == INDEX_NONE)
			{
				if (Collider && !MissingColliderBones.Contains(Id))
				{
					MissingColliderBones.Add(Id);
					Message(EMessageSeverity::Warning, TEXT("SecondaryMotionBoneMissing"),
						FString::Printf(TEXT("Collider %s was not converted: bone %s is not in the skeleton."), *Id.ToString(), *Collider->Bone.ToString()));
				}
				continue;
			}
			AddLimits(*Collider, GlobalPose[Bone], Node.Limits, Approx.InsideDropped);
		}

		// KawaiiPhysics constrains bone pairs within one node.
		TSet<FName> NodeBones;
		for (const FKawaiiPhysicsElement& Element : Elements) { if (!Element.Bone->bVirtualTip) { NodeBones.Add(Element.Bone->Bone); } }
		for (int32 LinkIndex = 0; LinkIndex < Source.Links.Num(); ++LinkIndex)
		{
			const FlilToonSecondaryMotionLink& Link = Source.Links[LinkIndex];
			if (NodeBones.Contains(Link.BoneA) && NodeBones.Contains(Link.BoneB))
			{
				Node.BoneConstraints.Emplace(Link.BoneA, Link.BoneB);
				UsedLinks.Add(LinkIndex);
			}
		}

		TArray<FString> Names;
		for (const int32 ChainIndex : Group.Chains) { Names.Add(Source.Chains[ChainIndex].Name.ToString()); }
		const FlilToonSecondaryMotionSource* From = Source.FindSource(Group.SourceIndex);
		Plan.Comment = (From && !From->ComponentPath.IsEmpty() ? From->ComponentPath + TEXT("\n") : FString()) + FString::Join(Names, TEXT(", "));
		++OutResult.Nodes;
		OutResult.Chains += Group.Chains.Num();
		OutResult.Limits += Node.Limits.Num();
		OutResult.BoneConstraints += Node.BoneConstraints.Num();
		Plans.Add(MoveTemp(Plan));
	}

	auto Info = [&Message](int32 Count, const TCHAR* Code, const TCHAR* Format)
	{
		if (Count > 0) { Message(EMessageSeverity::Info, Code, FString::Format(Format, {Count})); }
	};
	Info(Approx.DefaultLimits, TEXT("SecondaryMotionDefaultAngleLimit"),
		*FString::Printf(TEXT("{0} node(s) have chains without an angle limit; a %.0f-degree limit keeps them from folding back over their parents."), SM::DefaultAngleLimitDeg));
	Info(Approx.ApproximatedLimits, TEXT("SecondaryMotionAngleLimitApproximated"), TEXT("{0} node(s) use hinge or polar limits; they were converted to cones of the wider angle."));
	Info(Approx.Conflicts, TEXT("SecondaryMotionCurveAveraged"), TEXT("{0} chain position(s) are shared by branches with different values; their mean was used."));
	Info(Approx.DampingRaised, TEXT("SecondaryMotionKawaiiPhysicsDampingRaised"),
		TEXT("{0} node(s) are damped more lightly than KawaiiPhysics' pull toward the pose allows; they keep their frequency with no extra damping."));
	Info(Approx.Clamped, TEXT("SecondaryMotionKawaiiPhysicsStepClamped"), TEXT("{0} node(s) are stiffer than one step at 60 Hz can follow; stiffness and damping were limited to 1."));
	Info(Approx.GravityAveraged, TEXT("SecondaryMotionGravityAveraged"), TEXT("{0} node(s) vary gravity along their chains; KawaiiPhysics applies one gravity per node, so the mean was used."));
	Info(Approx.Follow, TEXT("SecondaryMotionSettingUnsupported"),
		TEXT("{0} node(s) set directional follow; KawaiiPhysics always pulls a bone toward its animated offset from the parent's simulated position."));
	if (Approx.Friction > 0 || Approx.Stretch > 0)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionSettingUnsupported"),
			FString::Printf(TEXT("KawaiiPhysics has no collision friction (%d node(s)) or bone stretch (%d node(s)); those settings were ignored."), Approx.Friction, Approx.Stretch));
	}
	Info(Approx.Unreachable, TEXT("SecondaryMotionKawaiiPhysicsBoneUnreachable"),
		TEXT("{0} chain bone(s) hang below bones outside their chain; KawaiiPhysics only reaches bones through simulated parents, so they were not simulated."));
	Info(Approx.EmptyRoots, TEXT("SecondaryMotionKawaiiPhysicsEmptyRoot"), TEXT("{0} chain root(s) have nothing to simulate below them and were left out."));
	Info(Approx.UntippedLeaves, TEXT("SecondaryMotionKawaiiPhysicsTipAdded"),
		TEXT("{0} leaf bone(s) had no tip in the source; KawaiiPhysics gives every leaf of a node the same tip dummy, so they got one too."));
	Info(Approx.OffAxisTips, TEXT("SecondaryMotionKawaiiPhysicsTipAxis"),
		*FString::Printf(TEXT("{0} tip(s) point more than %.0f degrees away from their node's bone axis; KawaiiPhysics places every tip dummy of a node along one axis."), TipAxisToleranceDeg));
	Info(Approx.InsideDropped, TEXT("SecondaryMotionKawaiiPhysicsInsideColliderSkipped"), TEXT("{0} inside capsule or box collider(s) were not converted: KawaiiPhysics only keeps bones inside spheres."));
	Info(Approx.CollidersMerged, TEXT("SecondaryMotionKawaiiPhysicsCollidersMerged"), TEXT("{0} node(s) combine chains with different colliders; every chain of a node collides with all of them."));
	Info(Approx.CollisionMixed, TEXT("SecondaryMotionKawaiiPhysicsCollisionMixed"), TEXT("{0} node(s) combine chains with and without collision; all of them collide."));
	Info(Source.Links.Num() - UsedLinks.Num(), TEXT("SecondaryMotionLinkSkipped"), TEXT("{0} link(s) were not converted: KawaiiPhysics constrains bone pairs within one node only."));
	return Plans;
}

bool BuildSecondaryMotionKawaiiPhysicsBlueprint(const UlilToonSecondaryMotionAsset& Source, UAnimBlueprint& Blueprint, FResult& OutResult)
{
	auto Message = [&OutResult](EMessageSeverity::Type Severity, const TCHAR* Code, const FString& Text)
	{
		OutResult.Messages.Add({Severity, Code, Text});
	};
	FString Unavailable;
	if (!lilToon::KawaiiPhysics::IsAvailable(&Unavailable))
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionKawaiiPhysicsUnavailable"), Unavailable);
		return false;
	}
	TArray<FText> SourceErrors;
	if (!Source.Validate(SourceErrors))
	{
		TArray<FString> Lines;
		for (const FText& Error : SourceErrors) { Lines.Add(Error.ToString()); }
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The secondary motion asset is invalid: ") + FString::Join(Lines, TEXT(" ")));
		return false;
	}
	const USkeleton* Skeleton = Source.Skeleton.LoadSynchronous();
	if (!Skeleton || Skeleton->GetReferenceSkeleton().GetRawBoneNum() == 0)
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The target skeleton could not be loaded or has no bones."));
		return false;
	}
	const FString Version = lilToon::KawaiiPhysics::GetVersion();
	if (Version != lilToon::KawaiiPhysics::ValidatedVersion)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionKawaiiPhysicsVersion"),
			FString::Printf(TEXT("KawaiiPhysics %s has every property used; the conversion was validated with %s."), *Version, lilToon::KawaiiPhysics::ValidatedVersion));
	}
	if (!lilToon::KawaiiPhysics::UsesFixedSubstepping())
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionKawaiiPhysicsVariableStep"),
			TEXT("KawaiiPhysics' fixed substepping is off; stiffness and damping were mapped for steps of 1/60 s, so the motion depends on the frame rate."));
	}
	const TArray<FlilToonSecondaryMotionKawaiiPhysicsNodePlan> Plans = PlanSecondaryMotionKawaiiPhysicsNodes(Source, Skeleton->GetReferenceSkeleton(), OutResult);
	if (Plans.IsEmpty())
	{
		Message(EMessageSeverity::Warning, TEXT("SecondaryMotionConvertFailed"), TEXT("No chain could be converted."));
		return false;
	}

	UEdGraph* Graph = nullptr;
	UAnimGraphNode_Root* Root = nullptr;
	FString Error;
	if (!FindSecondaryMotionAnimGraph(Blueprint, Graph, Root, Error))
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), Error);
		return false;
	}
	// Everything but the Output Pose is regenerated.
	const TArray<TObjectPtr<UEdGraphNode>> Previous = Graph->Nodes;
	for (UEdGraphNode* Node : Previous)
	{
		if (Node != Root) { FBlueprintEditorUtils::RemoveNode(&Blueprint, Node, true); }
	}
	const int32 X = Root->NodePosX, Y = Root->NodePosY;
	constexpr int32 Columns = 8;
	auto Place = [](UEdGraphNode* Node, int32 PosX, int32 PosY) { Node->NodePosX = PosX; Node->NodePosY = PosY; };

	FGraphNodeCreator<UAnimGraphNode_LinkedInputPose> InputCreator(*Graph);
	UAnimGraphNode_LinkedInputPose* Input = InputCreator.CreateNode(false);
	Place(Input, X - 400 * (Columns + 3), Y);
	InputCreator.Finalize();
	FGraphNodeCreator<UAnimGraphNode_LocalToComponentSpace> ToComponentCreator(*Graph);
	UAnimGraphNode_LocalToComponentSpace* ToComponent = ToComponentCreator.CreateNode(false);
	Place(ToComponent, X - 400 * (Columns + 2), Y);
	ToComponentCreator.Finalize();
	TArray<UEdGraphNode*> Sequence = {Input, ToComponent};
	for (int32 Index = 0; Index < Plans.Num(); ++Index)
	{
		UAnimGraphNode_Base* Node = lilToon::KawaiiPhysics::CreateGraphNode(*Graph, Plans[Index].Settings, Error);
		if (!Node)
		{
			Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), Error);
			return false;
		}
		Place(Node, X - 400 * (Columns + 1) + 400 * (Index % Columns), Y + 350 * (Index / Columns));
		Node->NodeComment = Plans[Index].Comment;
		Node->bCommentBubbleVisible = true;
		Node->bCommentBubblePinned = true;
		Sequence.Add(Node);
	}
	FGraphNodeCreator<UAnimGraphNode_ComponentToLocalSpace> ToLocalCreator(*Graph);
	UAnimGraphNode_ComponentToLocalSpace* ToLocal = ToLocalCreator.CreateNode(false);
	Place(ToLocal, X - 400, Y);
	ToLocalCreator.Finalize();
	Sequence.Add(ToLocal);
	Sequence.Add(Root);

	const UEdGraphSchema* Schema = Graph->GetSchema();
	for (int32 Index = 0; Index + 1 < Sequence.Num(); ++Index)
	{
		UEdGraphPin* Out = FindSecondaryMotionPosePin(*Sequence[Index], EGPD_Output);
		UEdGraphPin* In = FindSecondaryMotionPosePin(*Sequence[Index + 1], EGPD_Input);
		if (!Out || !In || !Schema->TryCreateConnection(Out, In))
		{
			Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), FString::Printf(TEXT("Could not connect the pose of %s to %s."),
				*Sequence[Index]->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Sequence[Index + 1]->GetNodeTitle(ENodeTitleType::ListView).ToString()));
			return false;
		}
	}
	if (!CompileSecondaryMotionPostProcess(Blueprint, Error))
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), Error);
		return false;
	}
	Blueprint.GetOutermost()->GetMetaData().SetValue(&Blueprint, KawaiiPhysicsFingerprintKey, *ComputeSecondaryMotionKawaiiPhysicsFingerprint(Blueprint));
	Blueprint.MarkPackageDirty();
	return true;
}

FString GetSecondaryMotionKawaiiPhysicsName(const FString& SecondaryMotionName)
{
	const TCHAR* Stem = TEXT("_SecondaryMotion");
	const int32 Index = SecondaryMotionName.Find(Stem, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	return Index == INDEX_NONE ? SecondaryMotionName + TEXT("_KawaiiPhysics")
		: SecondaryMotionName.Left(Index) + TEXT("_KawaiiPhysics") + SecondaryMotionName.Mid(Index + FCString::Strlen(Stem));
}

FString ComputeSecondaryMotionKawaiiPhysicsFingerprint(const UAnimBlueprint& Blueprint)
{
	UEdGraph* Graph = nullptr;
	UAnimGraphNode_Root* Root = nullptr;
	FString Error;
	if (!FindSecondaryMotionAnimGraph(Blueprint, Graph, Root, Error)) { return FString(); }
	// What the graph does: node types, KawaiiPhysics settings, input values and links. Nodes are
	// named by their place in the graph: object names are renumbered whenever nodes are rebuilt.
	TMap<const UEdGraphNode*, FString> Ids;
	for (int32 Index = 0; Index < Graph->Nodes.Num(); ++Index) { Ids.Add(Graph->Nodes[Index], FString::Printf(TEXT("N%d"), Index)); }
	TArray<FString> Entries;
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (!Node) { continue; }
		const FString& Id = Ids[Node];
		const FString Settings = lilToon::KawaiiPhysics::ExportNodeSettings(*Node);
		Entries.Add(Id + TEXT(":") + Node->GetClass()->GetPathName() + (Settings.IsEmpty() ? FString() : TEXT("|") + Settings));
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin) { continue; }
			const FString Path = Id + TEXT(".") + Pin->PinName.ToString();
			if (Pin->Direction == EGPD_Input && !UAnimationGraphSchema::IsPosePin(Pin->PinType)) { Entries.Add(Path + TEXT("=") + Pin->GetDefaultAsString()); }
			if (Pin->Direction != EGPD_Output) { continue; }
			for (const UEdGraphPin* Linked : Pin->LinkedTo)
			{
				const FString* LinkedId = Linked ? Ids.Find(Linked->GetOwningNode()) : nullptr;
				if (LinkedId) { Entries.Add(Path + TEXT("->") + *LinkedId + TEXT(".") + Linked->PinName.ToString()); }
			}
		}
	}
	Entries.Sort();
	return FMD5::HashAnsiString(*FString::Join(Entries, TEXT("\n")));
}

bool IsSecondaryMotionKawaiiPhysicsEdited(const UAnimBlueprint& Blueprint)
{
	const FString* Stored = Blueprint.GetOutermost()->GetMetaData().FindValue(&Blueprint, KawaiiPhysicsFingerprintKey);
	return !Stored || *Stored != ComputeSecondaryMotionKawaiiPhysicsFingerprint(Blueprint);
}
