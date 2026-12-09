#include "lilToonSecondaryMotionControlRigBuilder.h"

#include "Animation/Skeleton.h"
#include "ControlRig.h"
#include "ControlRigAssetFactory.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigRuntimeAsset.h"
#include "Engine/SkeletalMesh.h"
#include "lilToonSecondaryMotion.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "Misc/ScopeExit.h"
#include "RigDynamicsColliderExecution.h"
#include "RigDynamicsConfinerExecution.h"
#include "RigDynamicsConstraintExecution.h"
#include "RigDynamicsExecutionHelpers.h"
#include "RigDynamicsParticleExecution.h"
#include "RigDynamicsSolverExecution.h"
#include "RigUnit_lilToonRestoreDynamicsScale.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMLink.h"
#include "RigVMModel/RigVMPin.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

namespace
{
using FChain = FlilToonSecondaryMotionChain;
using FChainBone = FlilToonSecondaryMotionChainBone;
using FCollider = FlilToonSecondaryMotionCollider;
using FScalar = FlilToonSecondaryMotionScalar;
using lilToon::SecondaryMotion::DefaultAngleLimitDeg;
using lilToon::SecondaryMotion::StandardGravityCm;

constexpr float SolverTimeStep = 1.f / 60.f;
/** Solvers with colliders, confiners or links; with one sub-iteration chains sink into colliders. */
constexpr int32 CollisionSubIterations = 4;
constexpr float ConfinerStrengthHz = 60.f;
/** Source planes are unbounded; ControlRigDynamics planes have extents. */
constexpr float PlaneExtentCm = 1000.f;
/** Strength of the default angle limit; 10 Hz was too soft to hold long chains. */
constexpr float DefaultAngleLimitStrengthHz = 30.f;

FRigElementKey BoneKey(FName Name) { return FRigElementKey(Name, ERigElementType::Bone); }

/** Package metadata holding the fingerprint of the rig as last generated. */
const TCHAR* FingerprintKey = TEXT("lilToon.GeneratedFingerprint");

FTransform WithoutScale(const FTransform& In) { return FTransform(In.GetRotation(), In.GetLocation()); }

/**
 * Along-chain position of each element, where ControlRigDynamics evaluates the chain multiplier
 * curves: the depth below the chain root over the longest root-to-leaf path through the element
 * (0 at roots, 1 at leaves). Depths count only ancestors in the set, so an element with none is a
 * root. Multiplier curves are keyed at exactly these positions.
 */
TArray<float> ComputeChainPositions(const URigHierarchy& Hierarchy, const TArray<FRigElementKey>& Keys)
{
	TMap<FRigElementKey, int32> IndexOf;
	for (int32 Index = 0; Index < Keys.Num(); ++Index) { IndexOf.Add(Keys[Index], Index); }
	// Walking up from every element reaches each ancestor in the set at its distance from that
	// element: the element's depth is the number of ancestors met, and an ancestor's height is the
	// farthest such distance, which is reached from a leaf.
	TArray<int32> Depth, Height;
	Depth.SetNumZeroed(Keys.Num());
	Height.SetNumZeroed(Keys.Num());
	for (int32 Index = 0; Index < Keys.Num(); ++Index)
	{
		for (FRigElementKey Ancestor = Hierarchy.GetFirstParent(Keys[Index]); Ancestor.IsValid(); Ancestor = Hierarchy.GetFirstParent(Ancestor))
		{
			if (const int32* Found = IndexOf.Find(Ancestor)) { Height[*Found] = FMath::Max(Height[*Found], ++Depth[Index]); }
		}
	}
	TArray<float> Positions;
	for (int32 Index = 0; Index < Keys.Num(); ++Index)
	{
		const int32 Longest = Depth[Index] + Height[Index];
		Positions.Add(Longest > 0 ? static_cast<float>(Depth[Index]) / Longest : 0.f);
	}
	return Positions;
}

/** One simulated element of a chain with its rig key and along-chain position. */
struct FElement
{
	const FChainBone* Bone = nullptr;
	FRigElementKey Key;
	float Position = 0.f;
};

TArray<float> PositionsOf(const TArray<FElement>& Elements)
{
	TArray<float> Positions;
	for (const FElement& Element : Elements) { Positions.Add(Element.Position); }
	return Positions;
}

float SplitIntoMultiplier(const TArray<float>& Values, const TArray<FElement>& Elements, FRuntimeFloatCurve& OutCurve, int32& OutConflicts)
{
	return lilToon::SecondaryMotion::SplitIntoMultiplier(Values, PositionsOf(Elements), OutCurve, OutConflicts);
}

TArray<float> EvaluateAll(const FScalar& Scalar, const TArray<FElement>& Elements)
{
	TArray<const FChainBone*> Bones;
	for (const FElement& Element : Elements) { Bones.Add(Element.Bone); }
	return lilToon::SecondaryMotion::EvaluateAll(Scalar, Bones);
}

FRigDynamicsShapeCollection MakeShapes(const FCollider& Collider)
{
	FRigDynamicsShapeCollection Shapes;
	switch (Collider.Shape)
	{
	case ElilToonSecondaryMotionColliderShape::Sphere:
		Shapes.Capsules.Add(FRigDynamicsShapeCapsule(TEXT("Sphere"), FTransform::Identity, Collider.RadiusCm, 0.f));
		break;
	case ElilToonSecondaryMotionColliderShape::Capsule:
	{
		const TArray<lilToon::SecondaryMotion::FCapsuleSegment> Segments = lilToon::SecondaryMotion::SplitCapsule(Collider);
		for (int32 Index = 0; Index < Segments.Num(); ++Index)
		{
			const FString Name = Segments.Num() > 1 ? FString::Printf(TEXT("Capsule%d"), Index) : FString(TEXT("Capsule"));
			Shapes.Capsules.Add(FRigDynamicsShapeCapsule(*Name, FTransform(Segments[Index].Center), Segments[Index].RadiusCm, Segments[Index].LengthCm));
		}
		break;
	}
	case ElilToonSecondaryMotionColliderShape::Plane:
	{
		FRigDynamicsShapePlane& Plane = Shapes.Planes.AddDefaulted_GetRef();
		Plane.Name = TEXT("Plane");
		Plane.Extents = FVector2D(PlaneExtentCm);
		break;
	}
	case ElilToonSecondaryMotionColliderShape::Box:
	{
		FRigDynamicsShapeBox& Box = Shapes.Boxes.AddDefaulted_GetRef();
		Box.Name = TEXT("Box");
		Box.Extents = Collider.BoxExtentCm;
		break;
	}
	}
	return Shapes;
}

/**
 * Elements that ControlRigDynamics' read-back writes with unit scale (RigDynamicsSolver.cpp,
 * UpdatePostDynamics): particles with more than one child particle, and the children it then
 * repositions unless both are kinematic. Parents follow the solver's rule: the nearest ancestor
 * element with a particle in the same solver. Sorted parents first.
 */
TArray<FRigElementKey> FindUnitScaleWrites(const URigHierarchy& Hierarchy, const TMap<FRigElementKey, bool>& KinematicOf)
{
	TMap<FRigElementKey, FRigElementKey> ParentOf;
	TMap<FRigElementKey, int32> Children;
	for (const TPair<FRigElementKey, bool>& Pair : KinematicOf)
	{
		for (FRigElementKey Ancestor = Hierarchy.GetFirstParent(Pair.Key); Ancestor.IsValid(); Ancestor = Hierarchy.GetFirstParent(Ancestor))
		{
			if (KinematicOf.Contains(Ancestor)) { ParentOf.Add(Pair.Key, Ancestor); ++Children.FindOrAdd(Ancestor); break; }
		}
	}
	TArray<TPair<int32, FRigElementKey>> Written;
	for (const TPair<FRigElementKey, bool>& Pair : KinematicOf)
	{
		const FRigElementKey* Parent = ParentOf.Find(Pair.Key);
		const bool bMultiChild = Children.FindRef(Pair.Key) > 1;
		const bool bRepositioned = !bMultiChild && Parent && Children.FindRef(*Parent) > 1 && !(Pair.Value && KinematicOf[*Parent]);
		if (!bMultiChild && !bRepositioned) { continue; }
		int32 Depth = 0;
		for (FRigElementKey Ancestor = Hierarchy.GetFirstParent(Pair.Key); Ancestor.IsValid(); Ancestor = Hierarchy.GetFirstParent(Ancestor)) { ++Depth; }
		Written.Emplace(Depth, Pair.Key);
	}
	Written.Sort([](const TPair<int32, FRigElementKey>& A, const TPair<int32, FRigElementKey>& B)
	{
		return A.Key != B.Key ? A.Key < B.Key : A.Value.Name.LexicalLess(B.Value.Name);
	});
	TArray<FRigElementKey> Keys;
	for (const TPair<int32, FRigElementKey>& Pair : Written) { Keys.Add(Pair.Value); }
	return Keys;
}

/** Appends Construction or Forwards Solve units in execution order, laid out in rows. */
struct FExecutionChain
{
	URigVMController* Controller = nullptr;
	FString Previous;
	FVector2D Origin = FVector2D::ZeroVector;
	int32 Count = 0;
	TArray<FString>* Errors = nullptr;

	template<typename T>
	URigVMUnitNode* Add(const T& Defaults, const FString& Name, const FString& Title = FString())
	{
		const FVector2D Position = Origin + FVector2D(400.0 * (1 + Count % 8), 500.0 * (Count / 8));
		++Count;
		URigVMUnitNode* Node = Controller->AddUnitNode(Defaults, TEXT("Execute"), Position, Name, false, false);
		if (!Node) { Errors->Add(TEXT("Could not add node ") + Name); return nullptr; }
		if (!Title.IsEmpty()) { Controller->SetNodeTitle(Node, Title, false, false, false); }
		const FString Input = Node->GetName() + TEXT(".ExecutePin");
		if (!Controller->AddLink(Previous, Input, false, false)) { Errors->Add(TEXT("Could not link ") + Input); return nullptr; }
		Previous = Input;
		return Node;
	}
};

/** Chains that share a level, gravity and inertia share a solver. */
struct FSolverGroup
{
	int32 Level = 0;
	FVector GravityDirection = FVector(0.0, 0.0, -1.0);
	float Inertia = 1.f;
	FRigComponentKey Key;
	TArray<int32> Chains;
	TArray<FName> Colliders;
	TArray<FName> InsideColliders;
	TSet<FName> Anchors;
	int32 Links = 0;
};
}

UControlRigRuntimeAsset* CreateSecondaryMotionControlRigAsset(const FString& LongPackageName)
{
	UControlRigAssetFactory* Factory = NewObject<UControlRigAssetFactory>();
	Factory->ParentClass = UControlRig::StaticClass();
	return Cast<UControlRigRuntimeAsset>(Factory->FactoryCreateNew(UControlRigRuntimeAsset::StaticClass(), CreatePackage(*LongPackageName),
		FName(*FPackageName::GetLongPackageAssetName(LongPackageName)), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
}

bool BuildSecondaryMotionControlRig(const UlilToonSecondaryMotionAsset& Source, UControlRigRuntimeAsset& Rig,
	FlilToonSecondaryMotionControlRigResult& OutResult)
{
	auto Message = [&OutResult](EMessageSeverity::Type Severity, const TCHAR* Code, const FString& Text)
	{
		OutResult.Messages.Add({Severity, Code, Text});
	};
	TArray<FText> SourceErrors;
	if (!Source.Validate(SourceErrors))
	{
		TArray<FString> Lines;
		for (const FText& Error : SourceErrors) { Lines.Add(Error.ToString()); }
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The secondary motion asset is invalid: ") + FString::Join(Lines, TEXT(" ")));
		return false;
	}
	USkeleton* Skeleton = Source.Skeleton.LoadSynchronous();
	USkeletalMesh* PreviewMesh = Source.PreviewMesh.LoadSynchronous();
	if (!PreviewMesh && !Source.TargetMeshes.IsEmpty()) { PreviewMesh = Source.TargetMeshes[0].LoadSynchronous(); }
	UControlRigEditorAsset* Editor = Cast<UControlRigEditorAsset>(Rig.GetEditorOnlyData());
	URigHierarchy* Hierarchy = Rig.GetHierarchy();
	if (!Skeleton || !Editor || !Hierarchy)
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), !Skeleton ? TEXT("The target skeleton could not be loaded.") : TEXT("The Control Rig has no editable graph."));
		return false;
	}
	Editor->SetAutoVMRecompile(false);
	ON_SCOPE_EXIT { Editor->SetAutoVMRecompile(true); };

	// ---- Hierarchy: the skeleton's bones, a Null per virtual tip and per collider frame.
	const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();
	if (RefSkeleton.GetRawBoneNum() == 0)
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The target skeleton has no bones."));
		return false;
	}
	URigHierarchyController* HC = Hierarchy->GetController(true);
	{
		TGuardValue<bool> Notifications(Hierarchy->GetSuspendNotificationsFlag(), true);
		TArray<FRigElementKey> Helpers = Hierarchy->GetAllKeys(true);
		Helpers.RemoveAll([](const FRigElementKey& Key) { return Key.Type == ERigElementType::Bone || Key.Type == ERigElementType::Curve; });
		for (int32 Index = Helpers.Num() - 1; Index >= 0; --Index) { HC->RemoveElement(Helpers[Index], false, false); }
		HC->ImportBones(RefSkeleton, NAME_None, true, true, false, false);
	}
	Rig.GetSourceHierarchyImport() = Skeleton;
	if (PreviewMesh) { Editor->SetPreviewMesh(PreviewMesh, false); }
	auto BoneGlobal = [Hierarchy](FName Bone) { return WithoutScale(Hierarchy->GetGlobalTransform(BoneKey(Bone), true)); };
	auto HasBone = [Hierarchy](FName Bone) { return Hierarchy->Contains(BoneKey(Bone)); };

	// Chains whose bones are all in the rig; tips become Nulls at their offsets (scale 1, so that
	// shapes and offsets are not multiplied by armature scales such as FBX unit conversion).
	TArray<TArray<FElement>> ChainElements;
	ChainElements.SetNum(Source.Chains.Num());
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
		const FChainBone* Missing = Chain.Bones.FindByPredicate([&HasBone](const FChainBone& Bone) { return !Bone.bVirtualTip && !HasBone(Bone.Bone); });
		if (Missing)
		{
			Message(EMessageSeverity::Warning, TEXT("SecondaryMotionBoneMissing"),
				FString::Printf(TEXT("Chain %s was not converted: bone %s is not in skeleton %s."), *Chain.Name.ToString(), *Missing->Bone.ToString(), *Skeleton->GetName()));
			continue;
		}
		TArray<FElement>& Elements = ChainElements[ChainIndex];
		for (const FChainBone& Bone : Chain.Bones)
		{
			if (Bone.Parent.IsNone()) { continue; }
			FRigElementKey Key = BoneKey(Bone.Bone);
			if (Bone.bVirtualTip)
			{
				const FTransform Parent = BoneGlobal(Bone.Parent);
				Key = HC->AddNull(Bone.Bone, BoneKey(Bone.Parent), FTransform(Parent.GetRotation(), Parent.TransformPositionNoScale(Bone.TipOffsetCm)), true, false, false);
			}
			Elements.Add({&Bone, Key, 0.f});
		}
		Converted[ChainIndex] = !Elements.IsEmpty() && !Elements.ContainsByPredicate([](const FElement& Element) { return !Element.Key.IsValid(); });
	}
	TMap<FName, FRigElementKey> ColliderNulls;
	for (const FCollider& Collider : Source.Colliders)
	{
		const bool bUsed = Source.Chains.ContainsByPredicate([&Source, &Converted, &Collider](const FChain& Chain)
		{
			return Converted[&Chain - Source.Chains.GetData()] && (Chain.Colliders.Contains(Collider.Id) || Chain.InsideColliders.Contains(Collider.Id));
		});
		if (!bUsed) { continue; }
		if (!HasBone(Collider.Bone))
		{
			Message(EMessageSeverity::Warning, TEXT("SecondaryMotionBoneMissing"),
				FString::Printf(TEXT("Collider %s was not converted: bone %s is not in skeleton %s."), *Collider.Id.ToString(), *Collider.Bone.ToString(), *Skeleton->GetName()));
			continue;
		}
		const FRigElementKey Key = HC->AddNull(FName(TEXT("COL_") + Collider.Id.ToString()), BoneKey(Collider.Bone),
			WithoutScale(Collider.LocalTransform) * BoneGlobal(Collider.Bone), true, false, false);
		if (Key.IsValid()) { ColliderNulls.Add(Collider.Id, Key); }
	}
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex)
	{
		TArray<FElement>& Elements = ChainElements[ChainIndex];
		if (!Converted[ChainIndex]) { continue; }
		TArray<FRigElementKey> Keys;
		for (const FElement& Element : Elements) { Keys.Add(Element.Key); }
		const TArray<float> Positions = ComputeChainPositions(*Hierarchy, Keys);
		for (int32 Index = 0; Index < Elements.Num(); ++Index) { Elements[Index].Position = Positions[Index]; }
	}

	// ---- Levels: a nested chain runs in a later solver. Sharing a solver would also give the
	// upper particle several children, whose unit-scale read-back leaves stale transforms two or
	// more bones down.
	const TArray<int32> Levels = lilToon::SecondaryMotion::ComputeChainLevels(Source, RefSkeleton, Converted);
	TArray<int32> ChainOrder;
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex) { if (Converted[ChainIndex]) { ChainOrder.Add(ChainIndex); } }
	ChainOrder.StableSort([&Levels](int32 A, int32 B) { return Levels[A] < Levels[B]; });

	// ---- Solver groups, created in level order so that upper chains are stepped first.
	TArray<FSolverGroup> Groups;
	TArray<int32> GroupOfChain;
	GroupOfChain.Init(INDEX_NONE, Source.Chains.Num());
	int32 VaryingInertia = 0;
	for (const int32 ChainIndex : ChainOrder)
	{
		const FChain& Chain = Source.Chains[ChainIndex];
		const TArray<FElement>& Elements = ChainElements[ChainIndex];
		const TArray<float> Inertia = EvaluateAll(Chain.Parameters.InertiaAmount, Elements);
		float Mean = 0.f;
		for (const float Value : Inertia) { Mean += Value / Inertia.Num(); }
		VaryingInertia += FMath::Max(Inertia) - FMath::Min(Inertia) > 1.e-3f ? 1 : 0;
		// Quantized so that nearly equal settings share a solver.
		const float Quantized = FMath::RoundToFloat(FMath::Clamp(Mean, 0.f, 1.f) * 4.f) / 4.f;
		const bool bHasGravity = FMath::Max(EvaluateAll(Chain.Parameters.GravityScale, Elements)) > UE_KINDA_SMALL_NUMBER;
		const FVector Direction = bHasGravity ? Chain.Parameters.GravityDirection.GetSafeNormal(UE_SMALL_NUMBER, FVector(0.0, 0.0, -1.0)) : FVector(0.0, 0.0, -1.0);
		int32 GroupIndex = Groups.IndexOfByPredicate([&](const FSolverGroup& Group)
		{
			return Group.Level == Levels[ChainIndex] && Group.GravityDirection.Equals(Direction, 0.01) && FMath::IsNearlyEqual(Group.Inertia, Quantized);
		});
		if (GroupIndex == INDEX_NONE)
		{
			GroupIndex = Groups.Num();
			FSolverGroup& Group = Groups.AddDefaulted_GetRef();
			Group.Level = Levels[ChainIndex];
			Group.GravityDirection = Direction;
			Group.Inertia = Quantized;
			Group.Key = FRigComponentKey(BoneKey(RefSkeleton.GetBoneName(0)), *FString::Printf(TEXT("Solver%d"), GroupIndex));
		}
		FSolverGroup& Group = Groups[GroupIndex];
		Group.Chains.Add(ChainIndex);
		GroupOfChain[ChainIndex] = GroupIndex;
		for (const FName Id : Chain.Colliders) { if (ColliderNulls.Contains(Id)) { Group.Colliders.AddUnique(Id); } }
		for (const FName Id : Chain.InsideColliders) { if (ColliderNulls.Contains(Id)) { Group.InsideColliders.AddUnique(Id); } }
	}
	if (VaryingInertia > 0)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionInertiaAveraged"),
			FString::Printf(TEXT("%d chain(s) vary inertia along the chain; ControlRigDynamics applies one value per solver, so the chain average was used."), VaryingInertia));
	}

	// Simulated particle of each bone, for links.
	auto ParticleName = [](int32 ChainIndex) { return FName(*FString::Printf(TEXT("P%d"), ChainIndex)); };
	TMap<FName, TPair<int32, FRigComponentKey>> ParticleOfBone;
	for (int32 ChainIndex = 0; ChainIndex < Source.Chains.Num(); ++ChainIndex)
	{
		if (!Converted[ChainIndex]) { continue; }
		for (const FElement& Element : ChainElements[ChainIndex])
		{
			ParticleOfBone.Add(Element.Bone->Bone, {GroupOfChain[ChainIndex], FRigComponentKey(Element.Key, ParticleName(ChainIndex))});
		}
	}
	TArray<const FlilToonSecondaryMotionLink*> Links;
	for (const FlilToonSecondaryMotionLink& Link : Source.Links)
	{
		const TPair<int32, FRigComponentKey>* A = ParticleOfBone.Find(Link.BoneA);
		const TPair<int32, FRigComponentKey>* B = ParticleOfBone.Find(Link.BoneB);
		if (!A || !B || A->Key != B->Key)
		{
			Message(EMessageSeverity::Warning, TEXT("SecondaryMotionLinkSkipped"),
				FString::Printf(TEXT("Link %s-%s was not converted: both bones must be simulated by the same solver."), *Link.BoneA.ToString(), *Link.BoneB.ToString()));
			continue;
		}
		Links.Add(&Link);
		++Groups[A->Key].Links;
	}

	// ---- Graph.
	URigVMGraph* Graph = Editor->GetDefaultModel();
	URigVMController* Controller = Graph ? Editor->GetOrCreateController(Graph) : nullptr;
	if (!Controller)
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The Control Rig has no default graph."));
		return false;
	}
	// Each link would otherwise rebuild the graph's diagnostics AST to look for cycles. The units
	// below form straight execution chains, so the pin checks that remain are enough.
	FRigVMControllerASTLinkCheckGuard LinkCheckGuard(Controller);
	Controller->RemoveNodes(Graph->GetNodes(), false, false);
	URigVMUnitNode* Construction = Controller->AddUnitNode(FRigUnit_PrepareForExecution::StaticStruct(), TEXT("Execute"), FVector2D::ZeroVector, FString(), false, false);
	const double ForwardsY = 500.0 * (2 + Source.Chains.Num() / 4);
	URigVMUnitNode* Forwards = Controller->AddUnitNode(FRigUnit_BeginExecution::StaticStruct(), TEXT("Execute"), FVector2D(0.0, ForwardsY), FString(), false, false);
	if (!Construction || !Forwards)
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("Could not add the Construction and Forwards Solve events."));
		return false;
	}
	TArray<FString> GraphErrors;
	FExecutionChain Build{Controller, Construction->GetName() + TEXT(".ExecutePin"), FVector2D::ZeroVector, 0, &GraphErrors};
	FExecutionChain Step{Controller, Forwards->GetName() + TEXT(".ExecutePin"), FVector2D(0.0, ForwardsY), 0, &GraphErrors};
	auto ColliderComponent = [&ColliderNulls](FName Id, int32 GroupIndex) { return FRigComponentKey(ColliderNulls[Id], *FString::Printf(TEXT("Collider%d"), GroupIndex)); };

	int32 DefaultLimits = 0, ApproximatedLimits = 0, Conflicts = 0, Friction = 0, Stretch = 0;
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		FSolverGroup& Group = Groups[GroupIndex];
		FRigUnit_SpawnDynamicsSolver1 Solver;
		Solver.Owner = Group.Key.ElementKey;
		Solver.SolverComponentName = Group.Key.Name;
		Solver.Settings.Gravity = Group.GravityDirection * StandardGravityCm;
		Solver.Settings.MaxTimeStep = SolverTimeStep;
		Solver.Settings.NumConstraintSubIterations = Group.Colliders.IsEmpty() && Group.InsideColliders.IsEmpty() && Group.Links == 0 ? 1 : CollisionSubIterations;
		// Inertia couples the chains to movement of the whole character, through both pseudo-forces and air drag.
		Solver.SpaceMotion.InertialForces.Amount = Group.Inertia;
#if UE_VERSION_OLDER_THAN(5, 9, 0)
		Solver.SpaceMotion.Drag.LinearDragMultiplier = Group.Inertia;
		Solver.SpaceMotion.Drag.AngularDragMultiplier = Group.Inertia;
#else
		Solver.SpaceMotion.Drag.LinearDampingMultiplier = Group.Inertia;
		Solver.SpaceMotion.Drag.AngularDampingMultiplier = Group.Inertia;
#endif
		Build.Add(Solver, Group.Key.Name.ToString(), FString::Printf(TEXT("Solver %d (level %d, gravity %s, inertia %.2f)"), GroupIndex, Group.Level, *Group.GravityDirection.ToCompactString(), Group.Inertia));
		++OutResult.Solvers;

		for (const FName Id : Group.Colliders)
		{
			const FCollider* Collider = Source.FindCollider(Id);
			FRigUnit_SpawnDynamicsCollider Unit;
			Unit.Owner = ColliderNulls[Id];
			Unit.DynamicsSolverComponentKey = Group.Key;
			Unit.ColliderComponentName = ColliderComponent(Id, GroupIndex).Name;
			Unit.Shapes = MakeShapes(*Collider);
			Build.Add(Unit, FString::Printf(TEXT("Collider_%d_%d"), GroupIndex, OutResult.Colliders), TEXT("Collider ") + Id.ToString());
			++OutResult.Colliders;
		}

		for (const int32 ChainIndex : Group.Chains)
		{
			const FChain& Chain = Source.Chains[ChainIndex];
			const TArray<FElement>& Elements = ChainElements[ChainIndex];
			const FlilToonSecondaryMotionParameters& Parameters = Chain.Parameters;
			if (!Group.Anchors.Contains(Chain.RootBone))
			{
				// The root follows the animation. Without an explicit kinematic particle it would
				// hang from the nearest ancestor particle in the solver (another chain's root).
				Group.Anchors.Add(Chain.RootBone);
				FRigUnit_SpawnDynamicsParticle Anchor;
				Anchor.Owner = BoneKey(Chain.RootBone);
				Anchor.DynamicsSolverComponentKey = Group.Key;
				Anchor.ParticleComponentName = *FString::Printf(TEXT("Anchor%d"), GroupIndex);
				Anchor.ParticleProperties.MovementType = ERigParticleSimulationMovementType::Kinematic;
				Anchor.ParticleProperties.Radius = 0.f;
				Anchor.ParticleProperties.GravityMultiplier = 0.f;
				Anchor.ParticleProperties.bCollideWithColliders = false;
				Build.Add(Anchor, FString::Printf(TEXT("Anchor_%d_%d"), GroupIndex, Group.Anchors.Num()), TEXT("Anchor ") + Chain.RootBone.ToString());
			}

			FRigUnit_SpawnDynamicsChains Unit;
			Unit.DynamicsSolverComponentKey = Group.Key;
			Unit.RootBones = {BoneKey(Chain.RootBone)};
			for (const FElement& Element : Elements) { Unit.ElementIncludeMask.Add(Element.Key); }
			Unit.ParticleComponentName = ParticleName(ChainIndex);
			FRigDynamicsParticleProperties& P = Unit.ParticleProperties;
			FParticleChainCurves& Curves = Unit.ChainCurves;
			P.Mass = 1.f;
			P.MovementType = ERigParticleSimulationMovementType::Simulated;
			P.bAccelerationMode = true;
			P.Radius = FMath::Max(SplitIntoMultiplier(EvaluateAll(Parameters.CollisionRadiusCm, Elements), Elements, Curves.RadiusMultiplier, Conflicts), 0.f);
			P.GravityMultiplier = SplitIntoMultiplier(EvaluateAll(Parameters.GravityScale, Elements), Elements, Curves.GravityMultiplier, Conflicts);
			P.Strength = FMath::Max(SplitIntoMultiplier(EvaluateAll(Parameters.RestoreFrequencyHz, Elements), Elements, Curves.StrengthMultiplier, Conflicts), 0.f);
			P.DampingRatio = FMath::Max(SplitIntoMultiplier(EvaluateAll(Parameters.RestoreDampingRatio, Elements), Elements, Curves.DampingRatioMultiplier, Conflicts), 0.f);
			P.Damping = FMath::Max(SplitIntoMultiplier(EvaluateAll(Parameters.AirDampingHz, Elements), Elements, Curves.DampingMultiplier, Conflicts), 0.f);
			P.TargetMode = FMath::Clamp(SplitIntoMultiplier(EvaluateAll(Parameters.DirectionalFollow, Elements), Elements, Curves.TargetModeMultiplier, Conflicts), 0.f, 1.f);
			if (Parameters.AngleLimitType != ElilToonSecondaryMotionAngleLimitType::None)
			{
				TArray<float> Angles = EvaluateAll(Parameters.AngleLimitDeg, Elements);
				if (Parameters.AngleLimitType != ElilToonSecondaryMotionAngleLimitType::Cone)
				{
					// Hinge and polar limits have two half-angles; a cone of the wider one keeps every allowed pose.
					const TArray<float> Second = EvaluateAll(Parameters.AngleLimitDeg2, Elements);
					for (int32 Index = 0; Index < Angles.Num(); ++Index) { Angles[Index] = FMath::Max(Angles[Index], Second[Index]); }
					++ApproximatedLimits;
				}
				P.AngleLimit = FMath::Clamp(SplitIntoMultiplier(Angles, Elements, Curves.AngleLimitMultiplier, Conflicts), 0.f, 180.f);
				P.AngleLimitStrength = FMath::Max(SplitIntoMultiplier(EvaluateAll(Parameters.AngleLimitStiffnessHz, Elements), Elements, Curves.AngleLimitStrengthMultiplier, Conflicts), 0.f);
			}
			if (P.AngleLimitStrength <= 0.f)
			{
				P.AngleLimit = DefaultAngleLimitDeg;
				P.AngleLimitStrength = DefaultAngleLimitStrengthHz;
				Curves.AngleLimitMultiplier = FParticleChainCurves().AngleLimitMultiplier;
				Curves.AngleLimitStrengthMultiplier = FParticleChainCurves().AngleLimitStrengthMultiplier;
				++DefaultLimits;
			}
			P.bCollideWithColliders = Chain.bAllowCollision;
			for (const FName Id : Group.Colliders)
			{
				if (!Chain.Colliders.Contains(Id)) { P.NoCollisionColliders.Add(ColliderComponent(Id, GroupIndex)); }
			}
			Friction += FMath::Max(EvaluateAll(Parameters.Friction, Elements)) > 0.f ? 1 : 0;
			Stretch += FMath::Max(EvaluateAll(Parameters.MaxStretchRatio, Elements)) > 0.f ? 1 : 0;
			if (URigVMUnitNode* Node = Build.Add(Unit, FString::Printf(TEXT("Chain_%d"), ChainIndex), TEXT("Chain ") + Chain.Name.ToString()))
			{
				// The unit's constructor zeroes GravityMultiplier, so a zero equal to that default is
				// left out of the node defaults and the pin falls back to the particle default of 1.
				const FString Pin = Node->GetName() + TEXT(".ParticleProperties.GravityMultiplier");
				if (!Controller->SetPinDefaultValue(Pin, FString::SanitizeFloat(P.GravityMultiplier), true, false, false, false))
				{
					GraphErrors.Add(TEXT("Could not set ") + Pin);
				}
			}
			++OutResult.Chains;
			OutResult.Particles += Elements.Num();
		}

		for (const FName Id : Group.InsideColliders)
		{
			FRigUnit_SpawnDynamicsConfiner Unit;
			Unit.Owner = ColliderNulls[Id];
			Unit.DynamicsSolverComponentKey = Group.Key;
			Unit.ConfinerComponentName = *FString::Printf(TEXT("Confiner%d"), GroupIndex);
			Unit.Shapes = MakeShapes(*Source.FindCollider(Id));
			Unit.Strength = ConfinerStrengthHz;
			// Every particle: confining only the tip barely works because chains pull one way.
			for (const int32 ChainIndex : Group.Chains)
			{
				if (!Source.Chains[ChainIndex].InsideColliders.Contains(Id)) { continue; }
				for (const FElement& Element : ChainElements[ChainIndex]) { Unit.ConfinedParticles.Add(FRigComponentKey(Element.Key, ParticleName(ChainIndex))); }
			}
			Build.Add(Unit, FString::Printf(TEXT("Confiner_%d_%d"), GroupIndex, OutResult.Confiners), TEXT("Confiner ") + Id.ToString());
			++OutResult.Confiners;
		}

		for (const FlilToonSecondaryMotionLink* Link : Links)
		{
			const TPair<int32, FRigComponentKey>& A = ParticleOfBone[Link->BoneA];
			if (A.Key != GroupIndex) { continue; }
			FRigUnit_SpawnDynamicsConstraint Unit;
			Unit.Owner = A.Value.ElementKey;
			Unit.DynamicsSolverComponentKey = Group.Key;
			Unit.ConstraintComponentName = *FString::Printf(TEXT("Link%d"), GroupIndex);
			Unit.ParentComponentKey = A.Value;
			Unit.ChildComponentKey = ParticleOfBone[Link->BoneB].Value;
			Unit.ConstraintType = ERigParticleSimulationConstraintType::Soft;
			Unit.Strength = Link->StiffnessHz;
			Unit.DampingRatio = Link->DampingRatio;
			Unit.LengthMultiplier = Link->LengthMultiplier;
			Build.Add(Unit, FString::Printf(TEXT("Link_%d_%d"), GroupIndex, OutResult.Constraints), FString::Printf(TEXT("Link %s-%s"), *Link->BoneA.ToString(), *Link->BoneB.ToString()));
			++OutResult.Constraints;
		}

		FRigUnit_StepDynamicsSolver Stepper;
		Stepper.DynamicsSolverComponentKey = Group.Key;
		Step.Add(Stepper, FString::Printf(TEXT("Step_%d"), GroupIndex), FString::Printf(TEXT("Step Solver %d"), GroupIndex));
		TMap<FRigElementKey, bool> KinematicOf;
		for (const FName Anchor : Group.Anchors) { KinematicOf.Add(BoneKey(Anchor), true); }
		for (const int32 ChainIndex : Group.Chains)
		{
			for (const FElement& Element : ChainElements[ChainIndex]) { KinematicOf.Add(Element.Key, false); }
		}
		FRigUnit_lilToonRestoreDynamicsScale Restore;
		Restore.Items = FindUnitScaleWrites(*Hierarchy, KinematicOf);
		if (!Restore.Items.IsEmpty())
		{
			// Before the next solver reads the pose: armatures with scale would otherwise shrink below these bones.
			Step.Add(Restore, FString::Printf(TEXT("RestoreScale_%d"), GroupIndex), FString::Printf(TEXT("Restore Scale %d"), GroupIndex));
		}
	}
	if (DefaultLimits > 0)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionDefaultAngleLimit"),
			FString::Printf(TEXT("%d chain(s) have no angle limit; a soft %.0f-degree limit keeps them from folding back over their parents."), DefaultLimits, DefaultAngleLimitDeg));
	}
	if (ApproximatedLimits > 0)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionAngleLimitApproximated"),
			FString::Printf(TEXT("%d chain(s) use hinge or polar limits; they were converted to cones of the wider angle."), ApproximatedLimits));
	}
	if (Conflicts > 0)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionCurveAveraged"),
			FString::Printf(TEXT("%d chain position(s) are shared by branches with different values; their mean was used."), Conflicts));
	}
	if (Friction > 0 || Stretch > 0)
	{
		Message(EMessageSeverity::Info, TEXT("SecondaryMotionSettingUnsupported"),
			FString::Printf(TEXT("ControlRigDynamics has no collision friction (%d chain(s)) or bone stretch (%d chain(s)); those settings were ignored."), Friction, Stretch));
	}
	if (!GraphErrors.IsEmpty())
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), FString::Join(GraphErrors, TEXT(" ")));
		return false;
	}
	if (OutResult.Chains == 0)
	{
		Message(EMessageSeverity::Warning, TEXT("SecondaryMotionConvertFailed"), TEXT("No chain could be converted."));
		return false;
	}

	Editor->RecompileVM();
	if (Editor->GetCompileLog().NumErrors > 0 || Editor->GetAssetStatus() == RVMA_Error)
	{
		Message(EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The generated Control Rig did not compile."));
		return false;
	}
	Rig.GetOutermost()->GetMetaData().SetValue(&Rig, FingerprintKey, *ComputeSecondaryMotionControlRigFingerprint(Rig));
	Rig.MarkPackageDirty();
	return true;
}

FString ComputeSecondaryMotionControlRigFingerprint(UControlRigRuntimeAsset& Rig)
{
	UControlRigEditorAsset* Editor = Cast<UControlRigEditorAsset>(Rig.GetEditorOnlyData());
	URigHierarchy* Hierarchy = Rig.GetHierarchy();
	const URigVMGraph* Graph = Editor ? Editor->GetDefaultModel() : nullptr;
	if (!Graph || !Hierarchy) { return FString(); }
	// What the rig does, independent of how it is stored: node types, input values and links.
	// (Exported text is not stable across saving: sub-pin order and object names change.)
	TArray<FString> Entries;
	for (const URigVMNode* Node : Graph->GetNodes())
	{
		const URigVMUnitNode* Unit = Cast<URigVMUnitNode>(Node);
		Entries.Add(Node->GetName() + TEXT(":") + (Unit && Unit->GetScriptStruct() ? Unit->GetScriptStruct()->GetPathName() : Node->GetClass()->GetName()));
		for (const URigVMPin* Pin : Node->GetAllPinsRecursively())
		{
			if (Pin->GetSubPins().IsEmpty() && Pin->GetDirection() != ERigVMPinDirection::Output)
			{
				Entries.Add(Pin->GetPinPath() + TEXT("=") + Pin->GetDefaultValue());
			}
		}
	}
	for (const URigVMLink* Link : Graph->GetLinks()) { Entries.Add(Link->GetSourcePinPath() + TEXT("->") + Link->GetTargetPinPath()); }
	auto Quantize = [](double Value, double Step) { return FMath::RoundToInt64(Value / Step); };
	for (const FRigElementKey& Key : Hierarchy->GetAllKeys(true))
	{
		FString Entry = Key.ToString() + TEXT("<") + Hierarchy->GetFirstParent(Key).ToString();
		if (Key.Type != ERigElementType::Bone)
		{
			// Bones follow the skeleton; helper elements (tips, collider frames) are ours and may be
			// moved by hand. Quantized: saving and loading the skeleton adds float noise.
			const FTransform Local = Hierarchy->GetInitialLocalTransform(Key);
			FQuat Rotation = Local.GetRotation();
			if (Rotation.W < 0.0) { Rotation = Rotation * -1.0; }
			const FVector Location = Local.GetLocation(), Scale = Local.GetScale3D();
			Entry += FString::Printf(TEXT("|%lld,%lld,%lld|%lld,%lld,%lld,%lld|%lld,%lld,%lld"),
				Quantize(Location.X, 1.e-4), Quantize(Location.Y, 1.e-4), Quantize(Location.Z, 1.e-4),
				Quantize(Rotation.X, 1.e-4), Quantize(Rotation.Y, 1.e-4), Quantize(Rotation.Z, 1.e-4), Quantize(Rotation.W, 1.e-4),
				Quantize(Scale.X, 1.e-5), Quantize(Scale.Y, 1.e-5), Quantize(Scale.Z, 1.e-5));
		}
		Entries.Add(Entry);
	}
	Entries.Sort();
	return FMD5::HashAnsiString(*FString::Join(Entries, TEXT("\n")));
}

bool IsSecondaryMotionControlRigEdited(UControlRigRuntimeAsset& Rig)
{
	const FString* Stored = Rig.GetOutermost()->GetMetaData().FindValue(&Rig, FingerprintKey);
	return !Stored || *Stored != ComputeSecondaryMotionControlRigFingerprint(Rig);
}
