#include "UnityHumanoidControlRigLayout.h"

#include "UnityHumanoidSkeleton.h"
#include "UnityHumanoidSemanticFrame.h"
#include "Engine/SkeletalMesh.h"
#include "Math/RotationMatrix.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

namespace
{
FString ReadableRole(FString Role)
{
	for (int32 Index = Role.Len() - 1; Index > 0; --Index)
	{
		if (FChar::IsUpper(Role[Index]) && !FChar::IsUpper(Role[Index - 1]) && !FChar::IsWhitespace(Role[Index - 1])) { Role.InsertAt(Index, TEXT(' ')); }
	}
	return Role;
}

bool IsFinger(const FString& Role)
{
	return Role.Contains(TEXT("Thumb")) || Role.Contains(TEXT("Index")) || Role.Contains(TEXT("Middle")) ||
		Role.Contains(TEXT("Ring")) || Role.Contains(TEXT("Little"));
}

/** Rotation that turns a planar shape's normal (canonical Z) onto the control's X axis. */
FQuat FacingAlongX()
{
	return FQuat::FindBetweenNormals(FVector::ZAxisVector, FVector::XAxisVector);
}
}

FUnityHumanoidControlRigLayout BuildUnityHumanoidControlRigLayout(const USkeletalMesh& Mesh, const FUnityHumanoidSkeletonPlan& Skeleton)
{
	FUnityHumanoidControlRigLayout Result;
	const FReferenceSkeleton& Ref = Mesh.GetRefSkeleton();
	const int32 Count = Ref.GetRawBoneNum();
	Result.Bones.SetNum(Count);
	auto Position = [&](const TCHAR* Role) { return Skeleton.GlobalPose[Skeleton.BoneIndices[Role]].GetLocation(); };
	Result.Up = (Position(TEXT("Head")) - Position(TEXT("Hips"))).GetSafeNormal();
	Result.Forward = Skeleton.Forward;
	Result.Right = FVector::CrossProduct(Result.Up, Result.Forward).GetSafeNormal();
	Result.BodyRotation = FRotationMatrix::MakeFromXZ(Result.Forward, Result.Up).ToQuat();
	Result.Height = FVector::Distance(Position(TEXT("Head")), Position(TEXT("Hips"))) * 2.5;
	Result.HalfWidth = FVector::Distance(Position(TEXT("LeftUpperArm")), Position(TEXT("RightUpperArm"))) * 0.5;
	Result.Floor = FMath::Min(Position(TEXT("LeftFoot")) | Result.Up, Position(TEXT("RightFoot")) | Result.Up);
	for (const auto& Pair : Skeleton.BoneIndices) { Result.Bones[Pair.Value].Role = Pair.Key; }
	TMap<FString, FVector> SemanticPositions;
	for (const auto& Pair : Skeleton.BoneIndices) { SemanticPositions.Add(Pair.Key.Replace(TEXT(" "), TEXT("")), Skeleton.GlobalPose[Pair.Value].GetLocation()); }

	TArray<FBox> BoneBounds;
	TArray<TArray<int32>> Children;
	TArray<bool> HeadDescendants;
	BoneBounds.Init(FBox(ForceInit), Count);
	Children.SetNum(Count);
	HeadDescendants.Init(false, Count);
	const int32 HeadIndex = Skeleton.BoneIndices[TEXT("Head")];
	const FVector HeadOrigin = Skeleton.GlobalPose[HeadIndex].GetLocation();
	double HeadTop = 0;
	TArray<int32> EndOwner;
	EndOwner.Init(INDEX_NONE, Count);
	TArray<int32> LowerOwner;
	LowerOwner.Init(INDEX_NONE, Count);
	const int32 Ends[] = {Skeleton.BoneIndices[TEXT("LeftHand")], Skeleton.BoneIndices[TEXT("RightHand")],
		Skeleton.BoneIndices[TEXT("LeftFoot")], Skeleton.BoneIndices[TEXT("RightFoot")]};
	const int32 Lowers[] = {Skeleton.BoneIndices[TEXT("LeftLowerArm")], Skeleton.BoneIndices[TEXT("RightLowerArm")],
		Skeleton.BoneIndices[TEXT("LeftLowerLeg")], Skeleton.BoneIndices[TEXT("RightLowerLeg")]};
	FVector EndDirections[4];
	double JointBands[4];
	auto& HandFrames = Result.HandFrames;
	auto& HandWidths = Result.HandWidths;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FString Prefix = Side == 0 ? TEXT("Left") : TEXT("Right");
		bool bMissingPalmJoint = false;
		auto FingerPosition = [&](const TCHAR* Finger, FVector Fallback)
		{
			for (const auto& Pair : Skeleton.BoneIndices)
			{
				if (Pair.Key.Replace(TEXT(" "), TEXT("")) == Prefix + Finger + TEXT("Proximal"))
				{ return Skeleton.GlobalPose[Pair.Value].GetLocation(); }
			}
			bMissingPalmJoint = true;
			return Fallback;
		};
		const FVector Wrist = Skeleton.GlobalPose[Ends[Side]].GetLocation();
		const FVector Middle = FingerPosition(TEXT("Middle"), Wrist + Result.Forward);
		const FVector Along = (Middle - Wrist).GetSafeNormal();
		const FVector Across = FingerPosition(TEXT("Index"), Middle + Result.Right) - FingerPosition(TEXT("Little"), Middle - Result.Right);
		HandWidths[Side] = bMissingPalmJoint ? 0.0 : Across.Length();
		FVector Normal = FVector::CrossProduct(Along, Across).GetSafeNormal();
		if (Normal.IsNearlyZero()) { Normal = Result.Up; }
		if ((Normal | Result.Up) < 0) { Normal = -Normal; }
		HandFrames[Side] = FTransform(FRotationMatrix::MakeFromXZ(Along, Normal).ToQuat(), Wrist);
	}
	for (int32 End = 0; End < 4; ++End)
	{
		const FVector Origin = Skeleton.GlobalPose[Ends[End]].GetLocation();
		const FVector Segment = Origin - Skeleton.GlobalPose[Lowers[End]].GetLocation();
		EndDirections[End] = Segment.GetSafeNormal();
		JointBands[End] = Segment.Length() * 0.25;
		if (End < 2 && HandWidths[End] > UE_SMALL_NUMBER) { JointBands[End] = HandWidths[End]; }
		if (End >= 2)
		{
			const int32* Toes = Skeleton.BoneIndices.Find(End == 2 ? TEXT("LeftToes") : TEXT("RightToes"));
			if (Toes) { JointBands[End] = FVector::Distance(Origin, Skeleton.GlobalPose[*Toes].GetLocation()); }
		}
	}
	// Torso and neck outlines must enclose everything worn at their height: every vertex in a band
	// around the joint counts, except arms and legs (which a T- or A-pose spreads sideways).
	TArray<bool> LimbDescendants;
	LimbDescendants.Init(false, Count);
	TSet<int32> LimbRoots;
	for (const TCHAR* Role : {TEXT("LeftUpperArm"), TEXT("RightUpperArm"), TEXT("LeftUpperLeg"), TEXT("RightUpperLeg")}) { LimbRoots.Add(Skeleton.BoneIndices[Role]); }
	TArray<int32> SliceBones;
	for (const TCHAR* Role : {TEXT("Hips"), TEXT("Spine"), TEXT("Chest"), TEXT("UpperChest"), TEXT("Neck")})
	{
		if (const int32* Bone = Skeleton.BoneIndices.Find(Role)) { SliceBones.Add(*Bone); }
	}
	TMap<int32, FVector2D> SliceExtents;
	const double SliceBand = Result.Height * 0.05;
	// Sleeves and hair can be weighted to torso bones; past the shoulders they belong to the arms.
	const double SliceReach = Result.HalfWidth * 1.15;
	double HeadFront = 0;
	// Clavicle arrows lie on top of the shoulder and in front of whatever hangs over it.
	TArray<TPair<int32, int32>> Clavicles;
	for (const TCHAR* Side : {TEXT("Left"), TEXT("Right")})
	{
		if (const int32* Bone = Skeleton.BoneIndices.Find(FString(Side) + TEXT("Shoulder")))
		{
			Clavicles.Emplace(*Bone, Skeleton.BoneIndices[FString(Side) + TEXT("UpperArm")]);
		}
	}
	TMap<int32, double> ShoulderTops, ShoulderFronts;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Parent = Ref.GetParentIndex(Index);
		if (Parent != INDEX_NONE) { Children[Parent].Add(Index); }
		LimbDescendants[Index] = LimbRoots.Contains(Index) || (Parent != INDEX_NONE && LimbDescendants[Parent]);
		HeadDescendants[Index] = Index == HeadIndex || (Parent != INDEX_NONE && HeadDescendants[Parent]);
		EndOwner[Index] = Parent == INDEX_NONE ? INDEX_NONE : EndOwner[Parent];
		LowerOwner[Index] = Parent == INDEX_NONE ? INDEX_NONE : LowerOwner[Parent];
		for (int32 End = 0; End < 4; ++End)
		{
			if (Index == Ends[End]) { EndOwner[Index] = End; }
			if (Index == Lowers[End]) { LowerOwner[Index] = End; }
		}
	}
	// Imported LOD data is editor-only and remains available when CPU render buffers are disabled.
	if (const FSkeletalMeshModel* Model = Mesh.GetImportedModel(); Model && !Model->LODModels.IsEmpty())
	{
		for (const FSkelMeshSection& Section : Model->LODModels[0].Sections)
		{
			for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
			{
				int32 Strongest = 0;
				for (int32 Influence = 1; Influence < MAX_TOTAL_INFLUENCES; ++Influence)
				{
					if (Vertex.InfluenceWeights[Influence] > Vertex.InfluenceWeights[Strongest]) { Strongest = Influence; }
				}
				if (Vertex.InfluenceWeights[Strongest] == 0 || !Section.BoneMap.IsValidIndex(Vertex.InfluenceBones[Strongest])) { continue; }
				const int32 Bone = Section.BoneMap[Vertex.InfluenceBones[Strongest]];
				if (BoneBounds.IsValidIndex(Bone))
				{
					const FVector Position3(Vertex.Position);
					BoneBounds[Bone] += Position3;
					if (HeadDescendants[Bone])
					{
						HeadTop = FMath::Max(HeadTop, (Position3 - HeadOrigin) | Result.Up);
						HeadFront = FMath::Max(HeadFront, (Position3 - HeadOrigin) | Result.Forward);
					}
					for (const TPair<int32, int32>& Clavicle : Clavicles)
					{
						const FVector Start = Skeleton.GlobalPose[Clavicle.Key].GetLocation();
						const FVector Shoulder = Skeleton.GlobalPose[Clavicle.Value].GetLocation();
						const FVector Offset = Position3 - (Start + Shoulder) * 0.5;
						const double Reach = FMath::Max(FVector::Distance(Start, Shoulder) * 0.6, Result.Height * 0.02);
						const double Above = (Position3 - Start) | Result.Up;
						// Whatever hangs in front of the arrow's span at shoulder height, hair included, sets how far forward it sits.
						const double Span = FMath::Max(FVector::Distance(Start, Shoulder) * 0.6, Result.Height * 0.05);
						if (FMath::Abs(Offset | Result.Right) <= Span && Above > -Result.Height * 0.02 && Above <= Result.Height * 0.08)
						{
							double& Front = ShoulderFronts.FindOrAdd(Clavicle.Key, 0.0);
							Front = FMath::Max(Front, (Position3 - Start) | Result.Forward);
						}
						// Hair, hoods and the head hang over the shoulder from above; only what lies on the shoulder sets its top.
						if (HeadDescendants[Bone] || FVector::VectorPlaneProject(Offset, Result.Up).Size() > Reach || Above > Result.Height * 0.06) { continue; }
						double& Top = ShoulderTops.FindOrAdd(Clavicle.Key, 0.0);
						Top = FMath::Max(Top, Above);
					}
					if (!LimbDescendants[Bone])
					{
						for (const int32 SliceBone : SliceBones)
						{
							const FVector Offset = Position3 - Skeleton.GlobalPose[SliceBone].GetLocation();
							if (FMath::Abs(Offset | Result.Up) > SliceBand || FMath::Abs(Offset | Result.Right) > SliceReach) { continue; }
							FVector2D& Extent = SliceExtents.FindOrAdd(SliceBone, FVector2D::ZeroVector);
							Extent.X = FMath::Max(Extent.X, FMath::Abs(Offset | Result.Forward));
							Extent.Y = FMath::Max(Extent.Y, FMath::Abs(Offset | Result.Right));
						}
					}
					int32 End = EndOwner[Bone];
					// Cuffs may be weighted to the forearm/calf rather than the end
					// joint. Include that joint's axial band in the same vertex pass.
					if (End == INDEX_NONE && LowerOwner[Bone] != INDEX_NONE)
					{
						const int32 Candidate = LowerOwner[Bone];
						const FVector Relative = FVector(Vertex.Position) - Skeleton.GlobalPose[Ends[Candidate]].GetLocation();
						if (FMath::Abs(Relative | EndDirections[Candidate]) <= JointBands[Candidate]) { End = Candidate; }
					}
					if (End != INDEX_NONE)
					{
						Result.Bones[Ends[End]].IKBounds += Result.BodyRotation.UnrotateVector(
							FVector(Vertex.Position) - Skeleton.GlobalPose[Ends[End]].GetLocation());
					}
				}
				Result.Floor = FMath::Min(Result.Floor, FVector(Vertex.Position) | Result.Up);
			}
		}
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FUnityHumanoidControlLayout& Control = Result.Bones[Index];
		const int32 Parent = Ref.GetParentIndex(Index);
		const FVector Origin = Skeleton.GlobalPose[Index].GetLocation();
		Control.bExtra = Control.Role.IsEmpty();
		Control.bFinger = IsFinger(Control.Role);
		const FString Side = Control.Role.StartsWith(TEXT("Left")) ? TEXT("Left") : Control.Role.StartsWith(TEXT("Right")) ? TEXT("Right") : TEXT("");
		Control.Group = Side.IsEmpty() ? TEXT("Body") : Side + (Control.bFinger ? TEXT("Fingers") :
			(Control.Role.Contains(TEXT("Leg")) || Control.Role.Contains(TEXT("Foot")) || Control.Role.Contains(TEXT("Toes")) ? TEXT("Leg") : TEXT("Arm")));
		if (Control.bExtra) { Control.Group = Parent == INDEX_NONE ? TEXT("Root") : Result.Bones[Parent].Group; }
		Control.Color = Side == TEXT("Left") ? UnityHumanoidControlColors::Left : Side == TEXT("Right") ? UnityHumanoidControlColors::Right : UnityHumanoidControlColors::Center;
		if (Control.bExtra)
		{
			const double Lateral = (Origin - Position(TEXT("Hips"))) | Result.Right;
			if (FMath::Abs(Lateral) > Result.Height * 0.02)
			{
				Control.Color = Lateral < 0 ? UnityHumanoidControlColors::Left : UnityHumanoidControlColors::Right;
			}
			else if (Parent != INDEX_NONE) { Control.Color = Result.Bones[Parent].Color; }
		}
		Control.Label = Control.bExtra ? TEXT("Extra | ") + Control.Group + TEXT(" | ") + Ref.GetBoneName(Index).ToString() : ReadableRole(Control.Role) + TEXT(" | FK");
		if (Control.Role == TEXT("Hips")) { Control.Label = TEXT("Body / Pelvis"); }
		FVector Direction = Result.Forward;
		double Length = Result.Height * 0.06;
		int32 Child = INDEX_NONE;
		// A semantic limb can contain intermediate twist bones. Its authoring axis still
		// points at the next humanoid joint rather than an arbitrary accessory child.
		FString NextRole = Control.Role.Replace(TEXT(" "), TEXT(""));
		for (const auto& Pair : {TPair<FString, FString>(TEXT("Shoulder"), TEXT("UpperArm")),
			{TEXT("UpperArm"), TEXT("LowerArm")}, {TEXT("LowerArm"), TEXT("Hand")},
			{TEXT("UpperLeg"), TEXT("LowerLeg")}, {TEXT("LowerLeg"), TEXT("Foot")},
			{TEXT("Foot"), TEXT("Toes")}, {TEXT("Proximal"), TEXT("Intermediate")}, {TEXT("Intermediate"), TEXT("Distal")}})
		{
			if (NextRole.EndsWith(Pair.Key)) { NextRole = NextRole.LeftChop(Pair.Key.Len()) + Pair.Value; break; }
		}
		if (NextRole != Control.Role.Replace(TEXT(" "), TEXT("")))
		{
			for (const auto& Pair : Skeleton.BoneIndices)
			{
				if (Pair.Key.Replace(TEXT(" "), TEXT("")) == NextRole) { Child = Pair.Value; break; }
			}
		}
		// For non-semantic bones prefer an assigned direct child when one exists.
		for (int32 Candidate : Children[Index])
		{
			if (Child != INDEX_NONE && !Result.Bones[Child].Role.IsEmpty()) { break; }
			if (Child == INDEX_NONE || !Result.Bones[Candidate].Role.IsEmpty()) { Child = Candidate; }
			if (!Result.Bones[Candidate].Role.IsEmpty()) { break; }
		}
		if (Child != INDEX_NONE) { Direction = Skeleton.GlobalPose[Child].GetLocation() - Origin; Length = Direction.Length(); }
		else if (Parent != INDEX_NONE) { Direction = Origin - Skeleton.GlobalPose[Parent].GetLocation(); Length = Direction.Length() * 0.65; }
		if (!Direction.Normalize()) { Direction = Result.Forward; }
		const bool bCentral = !Control.bExtra && Side.IsEmpty();
		const FString Part = Control.Role.Replace(TEXT(" "), TEXT("")).RightChop(Side.Len());
		Control.Length = Length;
		// Every Humanoid joint works in its semantic frame: X along the limb towards the next
		// joint, Z the bend-plane normal (the palm normal for hands, up for the torso and feet).
		// Both sides use the same rule, so equal values move left and right symmetrically.
		Control.Frame = FTransform(Result.BodyRotation, Origin);
		if (!Control.bExtra)
		{
			Control.Frame = UnityHumanoidSemanticFrame(SemanticPositions, Control.Role.Replace(TEXT(" "), TEXT("")), Result.Up, Result.Forward).Frame;
		}
		else if (Parent != INDEX_NONE)
		{
			// Accessory controls inherit the parent's operation axes, never a model's arbitrary bone axes.
			Control.Frame = FTransform(Result.Bones[Parent].Frame.GetRotation(), Origin);
		}
		// Conservatively transform the accumulated part bounds. Mesh vertices are
		// visited once; no per-bone vertex arrays or repeated descendant scans.
		const FBox Bounds = BoneBounds[Index].IsValid ? BoneBounds[Index].TransformBy(Control.Frame.Inverse()) : FBox(ForceInit);
		const FVector Extent = Bounds.IsValid ? Bounds.Min.GetAbs().ComponentMax(Bounds.Max.GetAbs()) : FVector::ZeroVector;
		const FVector Minimum(Result.Height * 0.018);
		FVector Radius = Bounds.IsValid ? Extent : Minimum;
		Radius = Radius.ComponentMax(Minimum) + FVector(Result.Height * 0.012);
		Radius = Radius.ComponentMin(FVector(Result.Height * 0.25));
		// Shapes stand clear of the mesh, so they stay visible on clothed models.
		// Limb FK: a ring around the bone a third of the way to the next joint.
		Control.Shape = TEXT("Circle_Thick");
		Control.ShapeRotation = FacingAlongX();
		Control.ShapeCenter = FVector(Length * 0.3, 0, 0);
		Control.ShapeExtent = FVector(FMath::Max(Radius.Y, Radius.Z));
		if (Control.bFinger)
		{
			// Fingers: a solid arrow rising from the back of the segment (+Z is the back of the hand),
			// lying in the plane of the finger's bend so its outline faces the side, with depth so it also reads from above.
			const double Arrow = FMath::Clamp(Length * 1.1, Result.Height * 0.025, Result.Height * 0.05);
			const double Surface = FMath::Clamp(Bounds.IsValid ? Bounds.Max.Z : 0.0, Result.Height * 0.003, Result.Height * 0.02);
			Control.Shape = TEXT("Arrow_Solid");
			Control.ShapeRotation = FRotationMatrix::MakeFromXY(FVector::ZAxisVector, FVector::XAxisVector).ToQuat();
			Control.ShapeCenter = FVector(Length * 0.5, 0, Surface + Arrow * 0.5);
			Control.ShapeExtent = FVector(Arrow * 0.5, Arrow * 0.2, Arrow * 0.1);
			Control.bShapeDepth = true;
		}
		else if (Part == TEXT("Eye"))
		{
			// Eyes: a ring in front of the face, facing forward.
			const double Front = HeadFront - ((Origin - HeadOrigin) | Result.Forward);
			Control.Shape = TEXT("Circle_Thick");
			Control.ShapeCenter = FVector(FMath::Max(Front, Length) + Result.Height * 0.02, 0, 0);
			Control.ShapeExtent = FVector(Result.Height * 0.042);
		}
		if (bCentral)
		{
			// Torso and neck: an outline around everything worn at the joint's height.
			const FVector2D* Slice = SliceExtents.Find(Index);
			const double Margin = Result.Height * 0.025;
			const FVector2D Outline = Slice ? FVector2D(FMath::Max(Slice->X, Radius.X), FMath::Max(Slice->Y, Radius.Y)) : FVector2D(Radius.X, Radius.Y);
			Control.Shape = TEXT("RoundedSquare_Thick");
			Control.ShapeRotation = FQuat::Identity;
			Control.ShapeCenter = FVector::ZeroVector;
			Control.ShapeExtent = FVector(Outline.X + Margin, Outline.Y + Margin, Result.Height * 0.01);
			if (Control.Role == TEXT("Hips") || Control.Role == TEXT("Neck"))
			{
				const double Ring = FMath::Max(Outline.X, Outline.Y) + Margin;
				Control.Shape = TEXT("Circle_Thick");
				Control.ShapeExtent = FVector(Ring, Ring, Result.Height * 0.01);
			}
			if (Control.Role == TEXT("Head"))
			{
				// Hair, ears and headwear often belong to unassigned descendants. Fit
				// above their highest vertex, without letting long hair below the head
				// or the limb-radius clamp bury this control inside the mesh.
				const double Top = FMath::Max(HeadTop, Bounds.IsValid ? Bounds.Max.Z : Radius.Z);
				Control.Shape = TEXT("Arrow4_Thick");
				Control.ShapeCenter.Z = Top + Result.Height * 0.04;
				Control.ShapeExtent = FVector(FMath::Max(Radius.X, Radius.Y) * 0.75);
			}
		}
		else if (Control.Role.Contains(TEXT("Shoulder")))
		{
			// Clavicle: a solid arrow along the shoulder, on top of it and in front of any hair or hood hanging over it,
			// with depth so it reads at eye level too.
			const double* Top = ShoulderTops.Find(Index);
			const double* Front = ShoulderFronts.Find(Index);
			Control.Shape = TEXT("Arrow_Solid");
			Control.ShapeRotation = FQuat::Identity;
			Control.ShapeCenter = FVector(Length * 0.5, 0, FMath::Max(Radius.Z, Top ? *Top : 0.0) + Result.Height * 0.015)
				+ Control.Frame.GetRotation().UnrotateVector(Result.Forward) * ((Front ? *Front : 0.0) + Result.Height * 0.02);
			Control.ShapeExtent = FVector(FMath::Max(Length * 0.6, Result.Height * 0.05), Result.Height * 0.018, Result.Height * 0.01);
			Control.bShapeDepth = true;
		}
		else if (Control.bExtra)
		{
			Control.Shape = TEXT("Sphere_Thick");
			Control.ShapeRotation = FQuat::Identity;
			Control.ShapeCenter = FVector(Length * 0.25, 0, Result.Height * 0.008);
			Control.ShapeExtent = FVector(FMath::Clamp(Length * 0.2, Result.Height * 0.006, Result.Height * 0.025));
		}
	}
	return Result;
}
