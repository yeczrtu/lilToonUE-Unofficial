#include "UnityHumanoidControlRigGraph.h"

#include "ControlRigEditorAsset.h"
#include "RigVMCore/RigVMByteCode.h"
#include "RigVMCore/RigVMDispatchFactory.h"
#include "RigVMCore/RigVMRegistry.h"
#include "RigVMFunctions/Math/RigVMFunction_MathBool.h"
#include "RigVMFunctions/Math/RigVMFunction_MathQuaternion.h"
#include "RigVMFunctions/Math/RigVMFunction_MathTransform.h"
#include "RigVMFunctions/Math/RigVMFunction_MathVector.h"
#include "RigVMModel/Nodes/RigVMCollapseNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/Nodes/RigVMTemplateNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "Units/Execution/RigUnit_Hierarchy.h"
#include "Units/Execution/RigUnit_InverseExecution.h"
#include "Units/Execution/RigUnit_IsInteracting.h"
#include "Units/Highlevel/Hierarchy/RigUnit_TwoBoneIKSimple.h"
#include "Units/Hierarchy/RigUnit_GetControlOffset.h"
#include "Units/Hierarchy/RigUnit_GetControlTransform.h"
#include "Units/Hierarchy/RigUnit_GetTransform.h"
#include "Units/Hierarchy/RigUnit_Metadata.h"
#include "Units/Hierarchy/RigUnit_SetControlDrivenList.h"
#include "Units/Hierarchy/RigUnit_SetControlVisibility.h"
#include "Units/Hierarchy/RigUnit_SetTransform.h"

namespace
{
using namespace UnityHumanoidRigMetadata;

/** Node grid: exec chains run along row 0, the values they use sit below. */
constexpr double ColumnWidth = 320.0;
constexpr double RowHeight = 170.0;

FString Pin(const FString& Node, const TCHAR* Name) { return Node + TEXT(".") + Name; }

FString KeyText(const FRigElementKey& Key)
{
	FString Text;
	FRigElementKey::StaticStruct()->ExportText(Text, &Key, nullptr, nullptr, PPF_None, nullptr);
	return Text;
}

FString KeysText(const TArray<FRigElementKey>& Keys)
{
	TArray<FString> Items;
	for (const FRigElementKey& Key : Keys) { Items.Add(KeyText(Key)); }
	return TEXT("(") + FString::Join(Items, TEXT(",")) + TEXT(")");
}

FRigUnit_GetTransform GetTransform(ERigVMTransformSpace Space)
{
	FRigUnit_GetTransform Unit;
	Unit.Space = Space;
	return Unit;
}

FRigUnit_SetTransform SetTransform(ERigVMTransformSpace Space)
{
	FRigUnit_SetTransform Unit;
	Unit.Space = Space;
	Unit.Weight = 1.f;
	Unit.bPropagateToChildren = true;
	Unit.Value = FTransform::Identity;
	return Unit;
}

FRigUnit_TwoBoneIKSimpleTransforms BasicIK()
{
	FRigUnit_TwoBoneIKSimpleTransforms Unit;
	Unit.PrimaryAxis = FVector::XAxisVector;
	Unit.SecondaryAxis = FVector::YAxisVector;
	Unit.SecondaryAxisWeight = 1.f;
	Unit.bEnableStretch = false;
	return Unit;
}

/** Adds nodes and links to one graph; problems are collected rather than aborting. */
struct FWriter
{
	URigVMController* C = nullptr;
	TArray<FString>* Errors = nullptr;

	FVector2D At(double Column, double Row) const { return FVector2D(Column * ColumnWidth, Row * RowHeight); }

	FString Named(URigVMNode* Node, const TCHAR* What)
	{
		if (!Node) { Errors->Add(FString::Printf(TEXT("Could not add %s in %s."), What, *C->GetGraph()->GetName())); return TEXT("Missing"); }
		return Node->GetName();
	}

	template<typename T>
	FString Unit(const T& Defaults, double Column, double Row)
	{
		return Named(C->AddUnitNode(Defaults, FRigVMStruct::ExecuteName, At(Column, Row), FString(), false, false), *T::StaticStruct()->GetName());
	}

	/** Get Metadata, resolved to the given value type. */
	FString Metadata(const FString& Item, const TCHAR* Key, const FString& CPPType, UObject* TypeObject, double Column, double Row)
	{
		const FRigVMDispatchFactory* Factory = FRigVMRegistry::Get().FindOrAddDispatchFactory(FRigDispatch_GetMetadata::StaticStruct());
		URigVMTemplateNode* Node = Factory ? C->AddTemplateNode(Factory->GetTemplate()->GetNotation(), At(Column, Row), FString(), false, false) : nullptr;
		const FString Name = Named(Node, TEXT("Get Metadata"));
		if (!Node) { return Name; }
		const TRigVMTypeIndex Type = FRigVMRegistry::Get().FindOrAddType(FRigVMTemplateArgumentType(*CPPType, TypeObject));
		if (!C->ResolveWildCardPin(Pin(Name, TEXT("Value")), Type, false, false)) { Errors->Add(TEXT("Could not type ") + Pin(Name, TEXT("Value"))); }
		Set(Pin(Name, TEXT("Name")), Key);
		Set(Pin(Name, TEXT("NameSpace")), TEXT("None"));
		Link(Item, Pin(Name, TEXT("Item")));
		return Name;
	}
	FString KeyMetadata(const FString& Item, const TCHAR* Key, double Column, double Row)
	{
		return Metadata(Item, Key, TEXT("FRigElementKey"), FRigElementKey::StaticStruct(), Column, Row);
	}
	FString TransformMetadata(const FString& Item, const TCHAR* Key, double Column, double Row)
	{
		return Metadata(Item, Key, TEXT("FTransform"), TBaseStructure<FTransform>::Get(), Column, Row);
	}

	/** Array node over rig element keys (For Each, Find, ...). */
	FString KeyArray(ERigVMOpCode OpCode, double Column, double Row)
	{
		return Named(C->AddArrayNode(OpCode, TEXT("FRigElementKey"), FRigElementKey::StaticStruct(), At(Column, Row), FString(), false, false), TEXT("array node"));
	}

	FString Branch(double Column, double Row) { return Named(C->AddBranchNode(At(Column, Row), FString(), false, false), TEXT("Branch")); }

	FString Call(URigVMLibraryNode* Function, double Column, double Row, const FString& Name = FString())
	{
		return Named(Function ? C->AddFunctionReferenceNode(Function, At(Column, Row), Name, false, false) : nullptr, TEXT("function call"));
	}

	void Link(const FString& From, const FString& To)
	{
		if (!C->AddLink(From, To, false, false)) { Errors->Add(TEXT("Could not link ") + From + TEXT(" -> ") + To); }
	}

	void Set(const FString& PinPath, const FString& Value)
	{
		if (!C->SetPinDefaultValue(PinPath, Value, true, false, false, false)) { Errors->Add(TEXT("Could not set ") + PinPath); }
	}

	/** Links the current exec output into Node's input and returns Node's output. */
	FString Then(const FString& Exec, const FString& Node, const TCHAR* In = TEXT("ExecutePin"), const TCHAR* Out = TEXT("ExecutePin"))
	{
		Link(Exec, Pin(Node, In));
		return Pin(Node, Out);
	}
	FString ThenCall(const FString& Exec, const FString& Node) { return Then(Exec, Node, TEXT("ExecuteContext"), TEXT("ExecuteContext")); }

	void Finish(const FString& Exec, double Column)
	{
		Link(Exec, TEXT("Return.ExecuteContext"));
		if (URigVMNode* Return = C->GetGraph()->FindNode(TEXT("Return"))) { C->SetNodePosition(Return, At(Column, 0), false, false, false); }
		if (URigVMNode* Entry = C->GetGraph()->FindNode(TEXT("Entry"))) { C->SetNodePosition(Entry, At(-1, 0), false, false, false); }
	}
};

struct FInput
{
	const TCHAR* Name;
	FString CPPType;
	UObject* TypeObject;
};

FInput Keys(const TCHAR* Name) { return {Name, TEXT("TArray<FRigElementKey>"), FRigElementKey::StaticStruct()}; }
FInput Key(const TCHAR* Name) { return {Name, TEXT("FRigElementKey"), FRigElementKey::StaticStruct()}; }
FInput NameInput(const TCHAR* Name) { return {Name, TEXT("FName"), nullptr}; }

/** Function library plus the writer for each function being defined. */
struct FLibrary
{
	UControlRigEditorAsset* Editor = nullptr;
	URigVMController* Controller = nullptr;
	TArray<FString>* Errors = nullptr;
	int32 Count = 0;
	/** Function bodies are straight chains too; skip the per-link cycle search while building. */
	TArray<TSharedPtr<FRigVMControllerASTLinkCheckGuard>> Guards;

	URigVMLibraryNode* Define(const TCHAR* Name, const TCHAR* Category, const TCHAR* Description, const TArray<FInput>& Inputs, FWriter& OutWriter)
	{
		URigVMLibraryNode* Function = Controller->AddFunctionToLibrary(Name, true, FVector2D(0.0, 200.0 * Count++), false, false);
		URigVMCollapseNode* Collapse = Cast<URigVMCollapseNode>(Function);
		URigVMController* Inner = Collapse ? Editor->GetOrCreateController(Collapse->GetContainedGraph()) : nullptr;
		if (!Inner)
		{
			Errors->Add(FString::Printf(TEXT("Could not define function %s."), Name));
			OutWriter = FWriter{Controller, Errors};
			return nullptr;
		}
		Guards.Add(MakeShared<FRigVMControllerASTLinkCheckGuard>(Inner));
		Controller->SetNodeCategory(Collapse, Category, false, false, false);
		Controller->SetNodeDescription(Collapse, Description, false, false, false);
		for (const FInput& Input : Inputs)
		{
			if (Inner->AddExposedPin(Input.Name, ERigVMPinDirection::Input, Input.CPPType,
				Input.TypeObject ? FName(*Input.TypeObject->GetPathName()) : NAME_None, FString(), false, false).IsNone())
			{
				Errors->Add(FString::Printf(TEXT("Could not add input %s to %s."), Input.Name, Name));
			}
		}
		// The new function's entry runs straight into its return; the body goes in between.
		Inner->BreakLink(TEXT("Entry.ExecuteContext"), TEXT("Return.ExecuteContext"), false, false);
		OutWriter = FWriter{Inner, Errors};
		return Function;
	}
};

/** For each control: its space follows the driver's current pose (the parent bone, normally). */
void SpaceFromDriver(FWriter& W, const FString& Element, double Row, FString& OutParent, FString& OutSpace)
{
	OutParent = W.Unit(FRigUnit_HierarchyGetParent(), 1, Row);
	W.Link(Element, Pin(OutParent, TEXT("Child")));
	const FString Driver = W.KeyMetadata(Element, FKDriver, 1, Row + 1);
	const FString SpaceInDriver = W.TransformMetadata(Element, FKSpaceInDriver, 1, Row + 2);
	const FString DriverPose = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 2, Row + 1);
	W.Link(Pin(Driver, TEXT("Value")), Pin(DriverPose, TEXT("Item")));
	OutSpace = W.Unit(FRigVMFunction_MathTransformMul(), 3, Row + 1);
	W.Link(Pin(SpaceInDriver, TEXT("Value")), Pin(OutSpace, TEXT("A")));
	W.Link(Pin(DriverPose, TEXT("Transform")), Pin(OutSpace, TEXT("B")));
}

/** Upper and middle solver frames of the current (FK) pose, from Basic IK run on that pose. */
struct FLimbFrames
{
	FString Upper, Lower, End, Frames, UpperLength, LowerLength;
};

FLimbFrames LimbFrames(FWriter& W, double Row)
{
	FLimbFrames Out;
	Out.Upper = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 0, Row);
	Out.Lower = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 0, Row + 1);
	Out.End = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 0, Row + 2);
	W.Link(TEXT("Entry.Upper"), Pin(Out.Upper, TEXT("Item")));
	W.Link(TEXT("Entry.Lower"), Pin(Out.Lower, TEXT("Item")));
	W.Link(TEXT("Entry.End"), Pin(Out.End, TEXT("Item")));
	const FString A = Pin(Out.Upper, TEXT("Transform.Translation"));
	const FString B = Pin(Out.Lower, TEXT("Transform.Translation"));
	const FString C = Pin(Out.End, TEXT("Transform.Translation"));
	const FString UpperFrame = W.TransformMetadata(TEXT("Entry.Goal"), LimbUpperFrame, 1, Row + 3);
	const FString LowerFrame = W.TransformMetadata(TEXT("Entry.Goal"), LimbLowerFrame, 1, Row + 4);
	const FString Root = W.Unit(FRigVMFunction_MathTransformMul(), 2, Row);
	W.Link(Pin(UpperFrame, TEXT("Value")), Pin(Root, TEXT("A")));
	W.Link(Pin(Out.Upper, TEXT("Transform")), Pin(Root, TEXT("B")));
	const FString Elbow = W.Unit(FRigVMFunction_MathTransformMul(), 2, Row + 1);
	W.Link(Pin(LowerFrame, TEXT("Value")), Pin(Elbow, TEXT("A")));
	W.Link(Pin(Out.Lower, TEXT("Transform")), Pin(Elbow, TEXT("B")));
	Out.UpperLength = W.Unit(FRigVMFunction_MathVectorDistance(), 1, Row);
	W.Link(A, Pin(Out.UpperLength, TEXT("A")));
	W.Link(B, Pin(Out.UpperLength, TEXT("B")));
	Out.LowerLength = W.Unit(FRigVMFunction_MathVectorDistance(), 1, Row + 1);
	W.Link(B, Pin(Out.LowerLength, TEXT("A")));
	W.Link(C, Pin(Out.LowerLength, TEXT("B")));
	// A pole on the bend side of this pose keeps the solver on the pose itself; Basic IK then
	// gives each bone a frame from its direction and the bend (or, when straight, the bone's own axes).
	FRigVMFunction_MathVectorLerp Half;
	Half.T = 0.5f;
	const FString Middle = W.Unit(Half, 1, Row + 2);
	W.Link(A, Pin(Middle, TEXT("A")));
	W.Link(C, Pin(Middle, TEXT("B")));
	const FString Outward = W.Unit(FRigVMFunction_MathVectorSub(), 2, Row + 2);
	W.Link(B, Pin(Outward, TEXT("A")));
	W.Link(Pin(Middle, TEXT("Result")), Pin(Outward, TEXT("B")));
	const FString Pole = W.Unit(FRigVMFunction_MathVectorAdd(), 3, Row + 2);
	W.Link(B, Pin(Pole, TEXT("A")));
	W.Link(Pin(Outward, TEXT("Result")), Pin(Pole, TEXT("B")));
	// Basic IK solves in place on its Root/Elbow/Effector pins, so each gets a value of its own.
	FRigVMFunction_MathTransformMake EndPosition;
	EndPosition.Rotation = FQuat::Identity;
	EndPosition.Scale = FVector::OneVector;
	const FString Effector = W.Unit(EndPosition, 3, Row + 3);
	W.Link(C, Pin(Effector, TEXT("Translation")));
	Out.Frames = W.Unit(BasicIK(), 4, Row);
	W.Link(Pin(Root, TEXT("Result")), Pin(Out.Frames, TEXT("Root")));
	W.Link(Pin(Elbow, TEXT("Result")), Pin(Out.Frames, TEXT("Elbow")));
	W.Link(Pin(Effector, TEXT("Result")), Pin(Out.Frames, TEXT("Effector")));
	W.Link(Pin(Pole, TEXT("Result")), Pin(Out.Frames, TEXT("PoleVector")));
	W.Link(Pin(Out.UpperLength, TEXT("Result")), Pin(Out.Frames, TEXT("BoneALength")));
	W.Link(Pin(Out.LowerLength, TEXT("Result")), Pin(Out.Frames, TEXT("BoneBLength")));
	return Out;
}

struct FFunctions
{
	URigVMLibraryNode* FKPass = nullptr;
	URigVMLibraryNode* FollowSpaces = nullptr;
	URigVMLibraryNode* ShowControls = nullptr;
	URigVMLibraryNode* ResetControls = nullptr;
	URigVMLibraryNode* RotateDriven = nullptr;
	URigVMLibraryNode* TwoBoneIK = nullptr;
	URigVMLibraryNode* PoseToFK = nullptr;
	URigVMLibraryNode* BodyFromPose = nullptr;
	URigVMLibraryNode* LimbFromPose = nullptr;
	URigVMLibraryNode* Torso = nullptr;
	URigVMLibraryNode* NeckAndHead = nullptr;
	URigVMLibraryNode* Shoulder = nullptr;
	URigVMLibraryNode* Arm = nullptr;
	URigVMLibraryNode* Fingers = nullptr;
	URigVMLibraryNode* Leg = nullptr;
	URigVMLibraryNode* Foot = nullptr;
	URigVMLibraryNode* AdditionalBones = nullptr;
};

void DefineUtilities(FLibrary& Library, FFunctions& F)
{
	const TCHAR* Utils = TEXT("Utils");
	{
		FWriter W;
		F.FKPass = Library.Define(TEXT("FKPass"), Utils,
			TEXT("For each FK control, parents first: move its space onto the driver's current pose, then give the control's bone the control's transform. Binding data is read from each control's lilToonFK* metadata."),
			{Keys(TEXT("Controls"))}, W);
		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 0, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Loop, TEXT("Array")));
		const FString Element = Pin(Loop, TEXT("Element"));
		FString Parent, Space;
		SpaceFromDriver(W, Element, 1, Parent, Space);
		const FString SetSpace = W.Unit(SetTransform(ERigVMTransformSpace::GlobalSpace), 4, 0);
		W.Link(Pin(Parent, TEXT("Parent")), Pin(SetSpace, TEXT("Item")));
		W.Link(Pin(Space, TEXT("Result")), Pin(SetSpace, TEXT("Value")));
		const FString Bone = W.KeyMetadata(Element, FKBone, 3, 5);
		const FString BoneInControl = W.TransformMetadata(Element, FKBoneInControl, 3, 6);
		const FString Value = W.Unit(GetTransform(ERigVMTransformSpace::LocalSpace), 3, 4);
		W.Link(Element, Pin(Value, TEXT("Item")));
		// The control's pose from its value and the space computed above.
		const FString Control = W.Unit(FRigVMFunction_MathTransformMul(), 4, 4);
		W.Link(Pin(Value, TEXT("Transform")), Pin(Control, TEXT("A")));
		W.Link(Pin(Space, TEXT("Result")), Pin(Control, TEXT("B")));
		const FString BonePose = W.Unit(FRigVMFunction_MathTransformMul(), 5, 4);
		W.Link(Pin(BoneInControl, TEXT("Value")), Pin(BonePose, TEXT("A")));
		W.Link(Pin(Control, TEXT("Result")), Pin(BonePose, TEXT("B")));
		const FString SetBone = W.Unit(SetTransform(ERigVMTransformSpace::GlobalSpace), 6, 0);
		W.Link(Pin(Bone, TEXT("Value")), Pin(SetBone, TEXT("Item")));
		W.Link(Pin(BonePose, TEXT("Result")), Pin(SetBone, TEXT("Value")));
		W.Then(TEXT("Entry.ExecuteContext"), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(W.Then(Pin(Loop, TEXT("ExecuteContext")), SetSpace), SetBone);
		W.Finish(Pin(Loop, TEXT("Completed")), 8);
	}
	{
		FWriter W;
		F.FollowSpaces = Library.Define(TEXT("FollowSpaces"), Utils,
			TEXT("For each FK control: move its space onto the driver's current pose, leaving bones alone. Used after IK so FK controls below a solved limb sit on it."),
			{Keys(TEXT("Controls"))}, W);
		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 0, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Loop, TEXT("Array")));
		FString Parent, Space;
		SpaceFromDriver(W, Pin(Loop, TEXT("Element")), 1, Parent, Space);
		const FString SetSpace = W.Unit(SetTransform(ERigVMTransformSpace::GlobalSpace), 4, 0);
		W.Link(Pin(Parent, TEXT("Parent")), Pin(SetSpace, TEXT("Item")));
		W.Link(Pin(Space, TEXT("Result")), Pin(SetSpace, TEXT("Value")));
		W.Then(TEXT("Entry.ExecuteContext"), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(Pin(Loop, TEXT("ExecuteContext")), SetSpace);
		W.Finish(Pin(Loop, TEXT("Completed")), 6);
	}
	{
		FWriter W;
		F.ShowControls = Library.Define(TEXT("ShowControls"), Utils, TEXT("Shows or hides every listed control."),
			{Keys(TEXT("Controls")), {TEXT("Visible"), TEXT("bool"), nullptr}}, W);
		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 0, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Loop, TEXT("Array")));
		const FString Visibility = W.Unit(FRigUnit_SetControlVisibility(), 2, 0);
		W.Link(Pin(Loop, TEXT("Element")), Pin(Visibility, TEXT("Item")));
		W.Link(TEXT("Entry.Visible"), Pin(Visibility, TEXT("bVisible")));
		W.Then(TEXT("Entry.ExecuteContext"), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(Pin(Loop, TEXT("ExecuteContext")), Visibility);
		W.Finish(Pin(Loop, TEXT("Completed")), 4);
	}
	{
		FWriter W;
		F.ResetControls = Library.Define(TEXT("ResetControls"), Utils, TEXT("Returns every listed control to its initial (zero) value."),
			{Keys(TEXT("Controls"))}, W);
		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 0, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Loop, TEXT("Array")));
		const FString Reset = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 2, 0);
		W.Link(Pin(Loop, TEXT("Element")), Pin(Reset, TEXT("Item")));
		W.Then(TEXT("Entry.ExecuteContext"), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(Pin(Loop, TEXT("ExecuteContext")), Reset);
		W.Finish(Pin(Loop, TEXT("Completed")), 4);
	}
	{
		FWriter W;
		F.RotateDriven = Library.Define(TEXT("RotateDrivenControls"), Utils,
			TEXT("Rotates every control the proxy drives by Rotation, each in its own frame. Controls being manipulated themselves are left to the manipulation."),
			{Key(TEXT("Proxy")), {TEXT("Rotation"), TEXT("FQuat"), TBaseStructure<FQuat>::Get()}}, W);
		const FString Driven = W.Unit(FRigUnit_GetControlDrivenList(), 0, 2);
		W.Link(TEXT("Entry.Proxy.Name"), Pin(Driven, TEXT("Control")));
		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 1, 0);
		W.Link(Pin(Driven, TEXT("Driven")), Pin(Loop, TEXT("Array")));
		const FString Element = Pin(Loop, TEXT("Element"));
		const FString Interaction = W.Unit(FRigUnit_IsInteracting(), 1, 3);
		const FString Find = W.KeyArray(ERigVMOpCode::ArrayFind, 2, 2);
		W.Link(Pin(Interaction, TEXT("Items")), Pin(Find, TEXT("Array")));
		W.Link(Element, Pin(Find, TEXT("Element")));
		const FString Skip = W.Branch(3, 0);
		W.Link(Pin(Find, TEXT("Success")), Pin(Skip, TEXT("Condition")));
		const FString Value = W.Unit(GetTransform(ERigVMTransformSpace::LocalSpace), 3, 3);
		W.Link(Element, Pin(Value, TEXT("Item")));
		FRigVMFunction_MathTransformMake MakeRotation;
		MakeRotation.Translation = FVector::ZeroVector;
		MakeRotation.Scale = FVector::OneVector;
		const FString Rotation = W.Unit(MakeRotation, 3, 4);
		W.Link(TEXT("Entry.Rotation"), Pin(Rotation, TEXT("Rotation")));
		const FString Rotated = W.Unit(FRigVMFunction_MathTransformMul(), 4, 3);
		W.Link(Pin(Rotation, TEXT("Result")), Pin(Rotated, TEXT("A")));
		W.Link(Pin(Value, TEXT("Transform")), Pin(Rotated, TEXT("B")));
		const FString Set = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 5, 0);
		W.Link(Element, Pin(Set, TEXT("Item")));
		W.Link(Pin(Rotated, TEXT("Result")), Pin(Set, TEXT("Value")));
		W.Then(TEXT("Entry.ExecuteContext"), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(Pin(Loop, TEXT("ExecuteContext")), Skip, TEXT("ExecuteContext"), TEXT("False"));
		W.Then(Pin(Skip, TEXT("False")), Set);
		W.Finish(Pin(Loop, TEXT("Completed")), 7);
	}
	{
		FWriter W;
		F.TwoBoneIK = Library.Define(TEXT("TwoBoneIK"), Utils,
			TEXT("Solves Upper-Lower-End with Basic IK towards Goal, bending towards Pole. Each bone keeps its FK orientation relative to its solver frame, so twist comes from FK; the end bone takes the goal's rotation."),
			{Key(TEXT("Upper")), Key(TEXT("Lower")), Key(TEXT("End")), Key(TEXT("Goal")), Key(TEXT("Pole"))}, W);
		const FLimbFrames Fk = LimbFrames(W, 1);
		const FString UpperInFrame = W.Unit(FRigVMFunction_MathTransformMakeRelative(), 5, 1);
		W.Link(Pin(Fk.Upper, TEXT("Transform")), Pin(UpperInFrame, TEXT("Global")));
		W.Link(Pin(Fk.Frames, TEXT("Root")), Pin(UpperInFrame, TEXT("Parent")));
		const FString LowerInFrame = W.Unit(FRigVMFunction_MathTransformMakeRelative(), 5, 2);
		W.Link(Pin(Fk.Lower, TEXT("Transform")), Pin(LowerInFrame, TEXT("Global")));
		W.Link(Pin(Fk.Frames, TEXT("Elbow")), Pin(LowerInFrame, TEXT("Parent")));
		const FString Goal = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 0, 6);
		W.Link(TEXT("Entry.Goal"), Pin(Goal, TEXT("Item")));
		const FString Pole = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 0, 7);
		W.Link(TEXT("Entry.Pole"), Pin(Pole, TEXT("Item")));
		const FString EndInGoal = W.TransformMetadata(TEXT("Entry.Goal"), LimbEndInGoal, 1, 6);
		const FString Effector = W.Unit(FRigVMFunction_MathTransformMul(), 2, 6);
		W.Link(Pin(EndInGoal, TEXT("Value")), Pin(Effector, TEXT("A")));
		W.Link(Pin(Goal, TEXT("Transform")), Pin(Effector, TEXT("B")));
		// Copies, because Basic IK writes its Root and Elbow pins in place and the frames above are read again.
		const FString RootCopy = W.Unit(FRigVMFunction_MathTransformMul(), 4, 3);
		W.Link(Pin(Fk.Frames, TEXT("Root")), Pin(RootCopy, TEXT("A")));
		const FString ElbowCopy = W.Unit(FRigVMFunction_MathTransformMul(), 4, 4);
		W.Link(Pin(Fk.Frames, TEXT("Elbow")), Pin(ElbowCopy, TEXT("A")));
		const FString Solve = W.Unit(BasicIK(), 5, 4);
		W.Link(Pin(RootCopy, TEXT("Result")), Pin(Solve, TEXT("Root")));
		W.Link(Pin(ElbowCopy, TEXT("Result")), Pin(Solve, TEXT("Elbow")));
		W.Link(Pin(Effector, TEXT("Result")), Pin(Solve, TEXT("Effector")));
		W.Link(Pin(Pole, TEXT("Transform.Translation")), Pin(Solve, TEXT("PoleVector")));
		W.Link(Pin(Fk.UpperLength, TEXT("Result")), Pin(Solve, TEXT("BoneALength")));
		W.Link(Pin(Fk.LowerLength, TEXT("Result")), Pin(Solve, TEXT("BoneBLength")));
		const FString Upper = W.Unit(FRigVMFunction_MathTransformMul(), 6, 1);
		W.Link(Pin(UpperInFrame, TEXT("Local")), Pin(Upper, TEXT("A")));
		W.Link(Pin(Solve, TEXT("Root")), Pin(Upper, TEXT("B")));
		const FString Lower = W.Unit(FRigVMFunction_MathTransformMul(), 6, 2);
		W.Link(Pin(LowerInFrame, TEXT("Local")), Pin(Lower, TEXT("A")));
		W.Link(Pin(Solve, TEXT("Elbow")), Pin(Lower, TEXT("B")));
		// One node writes all three, after every input above has been read.
		FRigUnit_SetTransformItemArray WriteDefaults;
		WriteDefaults.Space = ERigVMTransformSpace::GlobalSpace;
		WriteDefaults.Weight = 1.f;
		WriteDefaults.bPropagateToChildren = true;
		WriteDefaults.Items.SetNum(3);
		WriteDefaults.Transforms.Init(FTransform::Identity, 3);
		const FString Write = W.Unit(WriteDefaults, 7, 0);
		W.Link(TEXT("Entry.Upper"), Pin(Write, TEXT("Items.0")));
		W.Link(TEXT("Entry.Lower"), Pin(Write, TEXT("Items.1")));
		W.Link(TEXT("Entry.End"), Pin(Write, TEXT("Items.2")));
		W.Link(Pin(Upper, TEXT("Result")), Pin(Write, TEXT("Transforms.0")));
		W.Link(Pin(Lower, TEXT("Result")), Pin(Write, TEXT("Transforms.1")));
		W.Link(Pin(Solve, TEXT("Effector")), Pin(Write, TEXT("Transforms.2")));
		W.Finish(W.Then(TEXT("Entry.ExecuteContext"), Write), 9);
	}
	const TCHAR* Backward = TEXT("Backward");
	{
		FWriter W;
		F.PoseToFK = Library.Define(TEXT("PoseToFK"), Backward,
			TEXT("For each FK control: move its space onto the driver, then set the control's value so that it reproduces its bone's current pose."),
			{Keys(TEXT("Controls"))}, W);
		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 0, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Loop, TEXT("Array")));
		const FString Element = Pin(Loop, TEXT("Element"));
		FString Parent, Space;
		SpaceFromDriver(W, Element, 1, Parent, Space);
		const FString SetSpace = W.Unit(SetTransform(ERigVMTransformSpace::GlobalSpace), 4, 0);
		W.Link(Pin(Parent, TEXT("Parent")), Pin(SetSpace, TEXT("Item")));
		W.Link(Pin(Space, TEXT("Result")), Pin(SetSpace, TEXT("Value")));
		const FString Bone = W.KeyMetadata(Element, FKBone, 1, 5);
		const FString BoneInControl = W.TransformMetadata(Element, FKBoneInControl, 1, 6);
		const FString BonePose = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 2, 5);
		W.Link(Pin(Bone, TEXT("Value")), Pin(BonePose, TEXT("Item")));
		const FString ControlInBone = W.Unit(FRigVMFunction_MathTransformInverse(), 2, 6);
		W.Link(Pin(BoneInControl, TEXT("Value")), Pin(ControlInBone, TEXT("Value")));
		const FString Control = W.Unit(FRigVMFunction_MathTransformMul(), 3, 5);
		W.Link(Pin(ControlInBone, TEXT("Result")), Pin(Control, TEXT("A")));
		W.Link(Pin(BonePose, TEXT("Transform")), Pin(Control, TEXT("B")));
		const FString Local = W.Unit(FRigVMFunction_MathTransformMakeRelative(), 4, 5);
		W.Link(Pin(Control, TEXT("Result")), Pin(Local, TEXT("Global")));
		W.Link(Pin(Space, TEXT("Result")), Pin(Local, TEXT("Parent")));
		// A local write keeps the control's Euler angles continuous for baking.
		const FString SetControl = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 5, 0);
		W.Link(Element, Pin(SetControl, TEXT("Item")));
		W.Link(Pin(Local, TEXT("Local")), Pin(SetControl, TEXT("Value")));
		W.Then(TEXT("Entry.ExecuteContext"), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(W.Then(Pin(Loop, TEXT("ExecuteContext")), SetSpace), SetControl);
		W.Finish(Pin(Loop, TEXT("Completed")), 7);
	}
	{
		FWriter W;
		F.BodyFromPose = Library.Define(TEXT("BodyFromPose"), Backward,
			TEXT("Places Body so that the pelvis FK control keeps its zero value in the current pose."),
			{Key(TEXT("Body")), Key(TEXT("Pelvis"))}, W);
		const FString Bone = W.KeyMetadata(TEXT("Entry.Pelvis"), FKBone, 0, 1);
		const FString BoneInControl = W.TransformMetadata(TEXT("Entry.Pelvis"), FKBoneInControl, 0, 2);
		const FString SpaceInDriver = W.TransformMetadata(TEXT("Entry.Pelvis"), FKSpaceInDriver, 0, 3);
		const FString BonePose = W.Unit(GetTransform(ERigVMTransformSpace::GlobalSpace), 1, 1);
		W.Link(Pin(Bone, TEXT("Value")), Pin(BonePose, TEXT("Item")));
		const FString ControlInBone = W.Unit(FRigVMFunction_MathTransformInverse(), 1, 2);
		W.Link(Pin(BoneInControl, TEXT("Value")), Pin(ControlInBone, TEXT("Value")));
		const FString Control = W.Unit(FRigVMFunction_MathTransformMul(), 2, 1);
		W.Link(Pin(ControlInBone, TEXT("Result")), Pin(Control, TEXT("A")));
		W.Link(Pin(BonePose, TEXT("Transform")), Pin(Control, TEXT("B")));
		const FString DriverInSpace = W.Unit(FRigVMFunction_MathTransformInverse(), 1, 3);
		W.Link(Pin(SpaceInDriver, TEXT("Value")), Pin(DriverInSpace, TEXT("Value")));
		const FString Body = W.Unit(FRigVMFunction_MathTransformMul(), 3, 2);
		W.Link(Pin(DriverInSpace, TEXT("Result")), Pin(Body, TEXT("A")));
		W.Link(Pin(Control, TEXT("Result")), Pin(Body, TEXT("B")));
		FRigUnit_GetControlOffset OffsetDefaults;
		OffsetDefaults.Space = ERigVMTransformSpace::GlobalSpace;
		const FString Offset = W.Unit(OffsetDefaults, 3, 3);
		W.Link(TEXT("Entry.Body.Name"), Pin(Offset, TEXT("Control")));
		const FString Local = W.Unit(FRigVMFunction_MathTransformMakeRelative(), 4, 2);
		W.Link(Pin(Body, TEXT("Result")), Pin(Local, TEXT("Global")));
		W.Link(Pin(Offset, TEXT("OffsetTransform")), Pin(Local, TEXT("Parent")));
		const FString Set = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 5, 0);
		W.Link(TEXT("Entry.Body"), Pin(Set, TEXT("Item")));
		W.Link(Pin(Local, TEXT("Local")), Pin(Set, TEXT("Value")));
		W.Finish(W.Then(TEXT("Entry.ExecuteContext"), Set), 7);
	}
	{
		FWriter W;
		F.LimbFromPose = Library.Define(TEXT("LimbFromPose"), Backward,
			TEXT("Sets the limb's IK goal from its end bone and puts the pole on the bend side of the current pose, so that TwoBoneIK reproduces the pose."),
			{Key(TEXT("Upper")), Key(TEXT("Lower")), Key(TEXT("End")), Key(TEXT("Goal")), Key(TEXT("Pole"))}, W);
		const FLimbFrames Pose = LimbFrames(W, 1);
		FRigVMFunction_MathQuaternionGetAxis AxisDefaults;
		AxisDefaults.Axis = EAxis::Y;
		const FString Bend = W.Unit(AxisDefaults, 5, 1);
		W.Link(Pin(Pose.Frames, TEXT("Root.Rotation")), Pin(Bend, TEXT("Quaternion")));
		const FString Distance = W.Metadata(TEXT("Entry.Goal"), LimbPoleDistance, TEXT("float"), nullptr, 5, 3);
		const FString Offset = W.Unit(FRigVMFunction_MathVectorScale(), 6, 1);
		W.Link(Pin(Bend, TEXT("Result")), Pin(Offset, TEXT("Value")));
		W.Link(Pin(Distance, TEXT("Value")), Pin(Offset, TEXT("Factor")));
		const FString PolePosition = W.Unit(FRigVMFunction_MathVectorAdd(), 7, 1);
		W.Link(Pin(Pose.Lower, TEXT("Transform.Translation")), Pin(PolePosition, TEXT("A")));
		W.Link(Pin(Offset, TEXT("Result")), Pin(PolePosition, TEXT("B")));
		FRigUnit_SetTranslation PoleDefaults;
		PoleDefaults.Space = ERigVMTransformSpace::GlobalSpace;
		PoleDefaults.Weight = 1.f;
		PoleDefaults.bPropagateToChildren = true;
		const FString SetPole = W.Unit(PoleDefaults, 8, 0);
		W.Link(TEXT("Entry.Pole"), Pin(SetPole, TEXT("Item")));
		W.Link(Pin(PolePosition, TEXT("Result")), Pin(SetPole, TEXT("Value")));
		const FString EndInGoal = W.TransformMetadata(TEXT("Entry.Goal"), LimbEndInGoal, 5, 6);
		const FString GoalInEnd = W.Unit(FRigVMFunction_MathTransformInverse(), 6, 6);
		W.Link(Pin(EndInGoal, TEXT("Value")), Pin(GoalInEnd, TEXT("Value")));
		const FString Goal = W.Unit(FRigVMFunction_MathTransformMul(), 7, 6);
		W.Link(Pin(GoalInEnd, TEXT("Result")), Pin(Goal, TEXT("A")));
		W.Link(Pin(Pose.End, TEXT("Transform")), Pin(Goal, TEXT("B")));
		FRigUnit_GetControlOffset OffsetDefaults;
		OffsetDefaults.Space = ERigVMTransformSpace::GlobalSpace;
		const FString GoalOffset = W.Unit(OffsetDefaults, 7, 7);
		W.Link(TEXT("Entry.Goal.Name"), Pin(GoalOffset, TEXT("Control")));
		const FString Local = W.Unit(FRigVMFunction_MathTransformMakeRelative(), 8, 6);
		W.Link(Pin(Goal, TEXT("Result")), Pin(Local, TEXT("Global")));
		W.Link(Pin(GoalOffset, TEXT("OffsetTransform")), Pin(Local, TEXT("Parent")));
		const FString SetGoal = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 9, 0);
		W.Link(TEXT("Entry.Goal"), Pin(SetGoal, TEXT("Item")));
		W.Link(Pin(Local, TEXT("Local")), Pin(SetGoal, TEXT("Value")));
		W.Finish(W.Then(W.Then(TEXT("Entry.ExecuteContext"), SetPole), SetGoal), 11);
	}
}

void DefineParts(FLibrary& Library, FFunctions& F)
{
	const TCHAR* Forward = TEXT("Forward");
	auto Chain = [&](const TCHAR* Name, const TCHAR* Description) -> URigVMLibraryNode*
	{
		FWriter W;
		URigVMLibraryNode* Function = Library.Define(Name, Forward, Description, {Keys(TEXT("Controls"))}, W);
		const FString Fk = W.Call(F.FKPass, 1, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Fk, TEXT("Controls")));
		W.Finish(W.ThenCall(TEXT("Entry.ExecuteContext"), Fk), 3);
		return Function;
	};
	F.Torso = Chain(TEXT("Torso"), TEXT("Root, pelvis and spine FK. The pelvis and the first spine joint follow body_ctrl."));
	F.NeckAndHead = Chain(TEXT("NeckAndHead"), TEXT("Neck, head, jaw and eye FK."));
	F.Shoulder = Chain(TEXT("Shoulder"), TEXT("Clavicle FK of one side."));
	F.Foot = Chain(TEXT("Foot"), TEXT("Toe FK of one side; it follows the foot, solved by FK or IK."));

	auto Limb = [&](const TCHAR* Name, const TCHAR* Description) -> URigVMLibraryNode*
	{
		FWriter W;
		URigVMLibraryNode* Function = Library.Define(Name, Forward, Description,
			{Keys(TEXT("Controls")), Key(TEXT("Upper")), Key(TEXT("Lower")), Key(TEXT("End")), Key(TEXT("Goal")), Key(TEXT("Pole")),
				NameInput(TEXT("Switch")), Keys(TEXT("ShownWhenIK")), Keys(TEXT("ShownWhenFK"))}, W);
		const FString Fk = W.Call(F.FKPass, 1, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Fk, TEXT("Controls")));
		const FString Switch = W.Unit(FRigUnit_GetControlBool(), 1, 2);
		W.Link(TEXT("Entry.Switch"), Pin(Switch, TEXT("Control")));
		const FString IfIK = W.Branch(2, 0);
		W.Link(Pin(Switch, TEXT("BoolValue")), Pin(IfIK, TEXT("Condition")));
		const FString Ik = W.Call(F.TwoBoneIK, 3, 1);
		for (const TCHAR* Input : {TEXT("Upper"), TEXT("Lower"), TEXT("End"), TEXT("Goal"), TEXT("Pole")})
		{
			W.Link(FString(TEXT("Entry.")) + Input, Pin(Ik, Input));
		}
		const FString Follow = W.Call(F.FollowSpaces, 4, 1);
		W.Link(TEXT("Entry.Controls"), Pin(Follow, TEXT("Controls")));
		const FString ShowIK = W.Call(F.ShowControls, 5, 0);
		W.Link(TEXT("Entry.ShownWhenIK"), Pin(ShowIK, TEXT("Controls")));
		W.Link(Pin(Switch, TEXT("BoolValue")), Pin(ShowIK, TEXT("Visible")));
		const FString Not = W.Unit(FRigVMFunction_MathBoolNot(), 5, 2);
		W.Link(Pin(Switch, TEXT("BoolValue")), Pin(Not, TEXT("Value")));
		const FString ShowFK = W.Call(F.ShowControls, 6, 0);
		W.Link(TEXT("Entry.ShownWhenFK"), Pin(ShowFK, TEXT("Controls")));
		W.Link(Pin(Not, TEXT("Result")), Pin(ShowFK, TEXT("Visible")));
		W.Then(W.ThenCall(TEXT("Entry.ExecuteContext"), Fk), IfIK, TEXT("ExecuteContext"), TEXT("True"));
		W.ThenCall(W.ThenCall(Pin(IfIK, TEXT("True")), Ik), Follow);
		W.Finish(W.ThenCall(W.ThenCall(Pin(IfIK, TEXT("Completed")), ShowIK), ShowFK), 8);
		return Function;
	};
	F.Arm = Limb(TEXT("Arm"), TEXT("Arm FK, then two-bone IK when the switch is on; shows the IK or the FK controls."));
	F.Leg = Limb(TEXT("Leg"), TEXT("Leg FK, then two-bone IK when the switch is on; shows the IK or the FK controls."));

	{
		FWriter W;
		F.Fingers = Library.Define(TEXT("Fingers"), Forward,
			TEXT("Applies the curl proxies (the hand proxy wins over finger proxies), returns them to zero, then runs finger FK and the finger display switch."),
			{Keys(TEXT("Controls")), Key(TEXT("HandProxy")), Keys(TEXT("FingerProxies")), NameInput(TEXT("Switch")), Keys(TEXT("Shown"))}, W);
		const FString Hand = W.Unit(GetTransform(ERigVMTransformSpace::LocalSpace), 0, 2);
		W.Link(TEXT("Entry.HandProxy"), Pin(Hand, TEXT("Item")));
		const FString HandMoved = W.Unit(FRigVMFunction_MathQuaternionNotEquals(), 1, 2);
		W.Link(Pin(Hand, TEXT("Transform.Rotation")), Pin(HandMoved, TEXT("A")));
		W.Set(Pin(HandMoved, TEXT("B")), TEXT("(X=0.000000,Y=0.000000,Z=0.000000,W=1.000000)"));
		const FString IfHand = W.Branch(1, 0);
		W.Link(Pin(HandMoved, TEXT("Result")), Pin(IfHand, TEXT("Condition")));
		// The hand proxy's roll about X becomes a curl about each joint's Y: turn the twist's axis by 90 degrees about Z.
		FRigVMFunction_MathQuaternionSwingTwist TwistDefaults;
		TwistDefaults.TwistAxis = FVector::XAxisVector;
		const FString Twist = W.Unit(TwistDefaults, 1, 3);
		W.Link(Pin(Hand, TEXT("Transform.Rotation")), Pin(Twist, TEXT("Input")));
		FRigVMFunction_MathQuaternionMul TurnIn;
		TurnIn.A = FQuat(FVector::ZAxisVector, HALF_PI);
		const FString Turned = W.Unit(TurnIn, 2, 3);
		W.Link(Pin(Twist, TEXT("Twist")), Pin(Turned, TEXT("B")));
		FRigVMFunction_MathQuaternionMul TurnOut;
		TurnOut.B = FQuat(FVector::ZAxisVector, -HALF_PI);
		const FString Curl = W.Unit(TurnOut, 3, 3);
		W.Link(Pin(Turned, TEXT("Result")), Pin(Curl, TEXT("A")));
		const FString CurlHand = W.Call(F.RotateDriven, 2, 1);
		W.Link(TEXT("Entry.HandProxy"), Pin(CurlHand, TEXT("Proxy")));
		W.Link(Pin(Curl, TEXT("Result")), Pin(CurlHand, TEXT("Rotation")));
		const FString ResetHand = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 3, 1);
		W.Link(TEXT("Entry.HandProxy"), Pin(ResetHand, TEXT("Item")));
		const FString ResetFingers = W.Call(F.ResetControls, 4, 1);
		W.Link(TEXT("Entry.FingerProxies"), Pin(ResetFingers, TEXT("Controls")));

		const FString Loop = W.KeyArray(ERigVMOpCode::ArrayIterator, 2, 5);
		W.Link(TEXT("Entry.FingerProxies"), Pin(Loop, TEXT("Array")));
		const FString Finger = W.Unit(GetTransform(ERigVMTransformSpace::LocalSpace), 2, 7);
		W.Link(Pin(Loop, TEXT("Element")), Pin(Finger, TEXT("Item")));
		const FString FingerMoved = W.Unit(FRigVMFunction_MathQuaternionNotEquals(), 3, 7);
		W.Link(Pin(Finger, TEXT("Transform.Rotation")), Pin(FingerMoved, TEXT("A")));
		W.Set(Pin(FingerMoved, TEXT("B")), TEXT("(X=0.000000,Y=0.000000,Z=0.000000,W=1.000000)"));
		const FString IfFinger = W.Branch(3, 5);
		W.Link(Pin(FingerMoved, TEXT("Result")), Pin(IfFinger, TEXT("Condition")));
		const FString CurlFinger = W.Call(F.RotateDriven, 4, 6);
		W.Link(Pin(Loop, TEXT("Element")), Pin(CurlFinger, TEXT("Proxy")));
		W.Link(Pin(Finger, TEXT("Transform.Rotation")), Pin(CurlFinger, TEXT("Rotation")));
		const FString ResetFinger = W.Unit(SetTransform(ERigVMTransformSpace::LocalSpace), 5, 6);
		W.Link(Pin(Loop, TEXT("Element")), Pin(ResetFinger, TEXT("Item")));

		const FString Fk = W.Call(F.FKPass, 6, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Fk, TEXT("Controls")));
		const FString Switch = W.Unit(FRigUnit_GetControlBool(), 6, 2);
		W.Link(TEXT("Entry.Switch"), Pin(Switch, TEXT("Control")));
		const FString Show = W.Call(F.ShowControls, 7, 0);
		W.Link(TEXT("Entry.Shown"), Pin(Show, TEXT("Controls")));
		W.Link(Pin(Switch, TEXT("BoolValue")), Pin(Show, TEXT("Visible")));

		W.Then(TEXT("Entry.ExecuteContext"), IfHand, TEXT("ExecuteContext"), TEXT("True"));
		W.ThenCall(W.Then(W.ThenCall(Pin(IfHand, TEXT("True")), CurlHand), ResetHand), ResetFingers);
		W.Then(Pin(IfHand, TEXT("False")), Loop, TEXT("ExecuteContext"), TEXT("ExecuteContext"));
		W.Then(Pin(Loop, TEXT("ExecuteContext")), IfFinger, TEXT("ExecuteContext"), TEXT("True"));
		W.Then(W.ThenCall(Pin(IfFinger, TEXT("True")), CurlFinger), ResetFinger);
		W.Finish(W.ThenCall(W.ThenCall(Pin(IfHand, TEXT("Completed")), Fk), Show), 9);
	}
	{
		FWriter W;
		F.AdditionalBones = Library.Define(TEXT("AdditionalBones"), Forward,
			TEXT("FK of bones without a Humanoid role (hair, ears, tail, accessories) and their display switch."),
			{Keys(TEXT("Controls")), NameInput(TEXT("Switch")), Keys(TEXT("Shown"))}, W);
		const FString Fk = W.Call(F.FKPass, 1, 0);
		W.Link(TEXT("Entry.Controls"), Pin(Fk, TEXT("Controls")));
		const FString Switch = W.Unit(FRigUnit_GetControlBool(), 1, 2);
		W.Link(TEXT("Entry.Switch"), Pin(Switch, TEXT("Control")));
		const FString Show = W.Call(F.ShowControls, 2, 0);
		W.Link(TEXT("Entry.Shown"), Pin(Show, TEXT("Controls")));
		W.Link(Pin(Switch, TEXT("BoolValue")), Pin(Show, TEXT("Visible")));
		W.Finish(W.ThenCall(W.ThenCall(TEXT("Entry.ExecuteContext"), Fk), Show), 4);
	}
}
}

bool BuildUnityHumanoidControlRigGraph(UControlRigEditorAsset& Editor, const FUnityHumanoidRigGraphSpec& Spec, FString& OutReason)
{
	TArray<FString> Errors;
	URigVMGraph* Graph = Editor.GetDefaultModel();
	URigVMFunctionLibrary* FunctionLibrary = Editor.GetLocalFunctionLibrary();
	URigVMController* Controller = Graph ? Editor.GetOrCreateController(Graph) : nullptr;
	URigVMController* LibraryController = FunctionLibrary ? Editor.GetOrCreateController(FunctionLibrary) : nullptr;
	if (!Controller || !LibraryController) { OutReason = TEXT("The new Control Rig has no graph or function library."); return false; }
	// The graph is assembled from straight chains; skip the per-link cycle search.
	FRigVMControllerASTLinkCheckGuard GraphGuard(Controller);
	Controller->RemoveNodes(Graph->GetNodes(), false, false);

	FRigVMControllerASTLinkCheckGuard LibraryGuard(LibraryController);
	FLibrary Library{&Editor, LibraryController, &Errors};
	FFunctions F;
	DefineUtilities(Library, F);
	DefineParts(Library, F);
	if (!Errors.IsEmpty()) { OutReason = FString::Join(Errors, TEXT(" ")); return false; }

	FWriter W{Controller, &Errors};
	auto CallPart = [&](URigVMLibraryNode* Function, const FString& Name, double Column, double Row, const FString& Exec,
		TFunctionRef<void(const FString&)> Configure) -> FString
	{
		const FString Node = W.Call(Function, Column, Row, Name);
		Configure(Node);
		return W.ThenCall(Exec, Node);
	};

	// Backwards Solve: from the incoming pose to control values (Bake To Control Rig).
	const double BackwardRow = 0.0, ForwardRow = 4.0;
	const FString BackwardEvent = W.Unit(FRigUnit_InverseExecution(), 0, BackwardRow);
	FString Exec = Pin(BackwardEvent, TEXT("ExecutePin"));
	double Column = 1;
	Exec = CallPart(F.ResetControls, TEXT("ResetPlacement"), Column++, BackwardRow, Exec,
		[&](const FString& Node) { W.Set(Pin(Node, TEXT("Controls")), KeysText(Spec.ResetControls)); });
	Exec = CallPart(F.BodyFromPose, TEXT("BodyFromPose"), Column++, BackwardRow, Exec, [&](const FString& Node)
	{
		W.Set(Pin(Node, TEXT("Body")), KeyText(Spec.Body));
		W.Set(Pin(Node, TEXT("Pelvis")), KeyText(Spec.Pelvis));
	});
	Exec = CallPart(F.PoseToFK, TEXT("PoseToFK"), Column++, BackwardRow, Exec,
		[&](const FString& Node) { W.Set(Pin(Node, TEXT("Controls")), KeysText(Spec.AllFK)); });
	TArray<const FUnityHumanoidRigLimb*> Limbs;
	for (const FUnityHumanoidRigLimb& Limb : Spec.Arms) { Limbs.Add(&Limb); }
	for (const FUnityHumanoidRigLimb& Limb : Spec.Legs) { Limbs.Add(&Limb); }
	auto SetLimbKeys = [&](const FString& Node, const FUnityHumanoidRigLimb& Limb)
	{
		W.Set(Pin(Node, TEXT("Upper")), KeyText(Limb.Upper));
		W.Set(Pin(Node, TEXT("Lower")), KeyText(Limb.Lower));
		W.Set(Pin(Node, TEXT("End")), KeyText(Limb.End));
		W.Set(Pin(Node, TEXT("Goal")), KeyText(Limb.Goal));
		W.Set(Pin(Node, TEXT("Pole")), KeyText(Limb.Pole));
	};
	for (const FUnityHumanoidRigLimb* Limb : Limbs)
	{
		Exec = CallPart(F.LimbFromPose, Limb->Node + TEXT("FromPose"), Column++, BackwardRow, Exec,
			[&](const FString& Node) { SetLimbKeys(Node, *Limb); });
	}
	const double BackwardEnd = Column;

	// Forwards Solve: body parts from the root outwards, so every part follows its parent's result.
	const FString ForwardEvent = W.Unit(FRigUnit_BeginExecution(), 0, ForwardRow);
	Exec = Pin(ForwardEvent, TEXT("ExecutePin"));
	Column = 1;
	auto Part = [&](URigVMLibraryNode* Function, const FUnityHumanoidRigPart& P)
	{
		if (P.Controls.IsEmpty()) { return; }
		Exec = CallPart(Function, P.Node, Column++, ForwardRow, Exec,
			[&](const FString& Node) { W.Set(Pin(Node, TEXT("Controls")), KeysText(P.Controls)); });
	};
	Part(F.Torso, Spec.Torso);
	Part(F.NeckAndHead, Spec.Head);
	for (const FUnityHumanoidRigPart& Shoulder : Spec.Shoulders) { Part(F.Shoulder, Shoulder); }
	auto LimbPart = [&](URigVMLibraryNode* Function, const FUnityHumanoidRigLimb& Limb)
	{
		Exec = CallPart(Function, Limb.Node, Column++, ForwardRow, Exec, [&](const FString& Node)
		{
			W.Set(Pin(Node, TEXT("Controls")), KeysText(Limb.Controls));
			SetLimbKeys(Node, Limb);
			W.Set(Pin(Node, TEXT("Switch")), Limb.Switch.ToString());
			W.Set(Pin(Node, TEXT("ShownWhenIK")), KeysText(Limb.ShownWhenIK));
			W.Set(Pin(Node, TEXT("ShownWhenFK")), KeysText(Limb.ShownWhenFK));
		});
	};
	for (const FUnityHumanoidRigLimb& Arm : Spec.Arms) { LimbPart(F.Arm, Arm); }
	for (const FUnityHumanoidRigHand& Hand : Spec.Hands)
	{
		Exec = CallPart(F.Fingers, Hand.Node, Column++, ForwardRow, Exec, [&](const FString& Node)
		{
			W.Set(Pin(Node, TEXT("Controls")), KeysText(Hand.Controls));
			W.Set(Pin(Node, TEXT("HandProxy")), KeyText(Hand.HandProxy));
			W.Set(Pin(Node, TEXT("FingerProxies")), KeysText(Hand.FingerProxies));
			W.Set(Pin(Node, TEXT("Switch")), Hand.Switch.ToString());
			W.Set(Pin(Node, TEXT("Shown")), KeysText(Hand.Shown));
		});
	}
	for (const FUnityHumanoidRigLimb& Leg : Spec.Legs) { LimbPart(F.Leg, Leg); }
	for (const FUnityHumanoidRigPart& Foot : Spec.Feet) { Part(F.Foot, Foot); }
	Exec = CallPart(F.AdditionalBones, Spec.Extras.Node, Column++, ForwardRow, Exec, [&](const FString& Node)
	{
		W.Set(Pin(Node, TEXT("Controls")), KeysText(Spec.Extras.Controls));
		W.Set(Pin(Node, TEXT("Switch")), Spec.ExtrasSwitch.ToString());
		W.Set(Pin(Node, TEXT("Shown")), KeysText(Spec.ExtrasShown));
	});

	Controller->AddCommentNode(TEXT("Backwards Solve: restores every control from the incoming pose (Bake To Control Rig)."),
		W.At(-0.3, BackwardRow - 0.8), FVector2D((BackwardEnd + 0.3) * ColumnWidth, 2.6 * RowHeight), FLinearColor(0.35f, 0.1f, 0.1f), TEXT("BackwardComment"), false, false);
	Controller->AddCommentNode(TEXT("Forwards Solve: body parts from the root outwards. Each node calls a function of the same name (My Blueprint > Functions)."),
		W.At(-0.3, ForwardRow - 0.8), FVector2D((Column + 0.3) * ColumnWidth, 2.6 * RowHeight), FLinearColor(0.1f, 0.15f, 0.35f), TEXT("ForwardComment"), false, false);
	if (!Errors.IsEmpty()) { OutReason = FString::Join(Errors, TEXT(" ")); return false; }
	return true;
}
