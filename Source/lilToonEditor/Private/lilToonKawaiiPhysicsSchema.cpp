#include "lilToonKawaiiPhysicsSchema.h"

#include "AnimGraphNode_Base.h"
#include "BoneContainer.h"
#include "EdGraph/EdGraph.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace lilToon::KawaiiPhysics
{
const TCHAR* const ValidatedVersion = TEXT("1.21.0");

namespace
{
const TCHAR* const PluginName = TEXT("KawaiiPhysics");
const TCHAR* const EditorModuleName = TEXT("KawaiiPhysicsEd");
const TCHAR* const GraphNodeClassPath = TEXT("/Script/KawaiiPhysicsEd.AnimGraphNode_KawaiiPhysics");
const TCHAR* const DeveloperSettingsClassPath = TEXT("/Script/KawaiiPhysics.KawaiiPhysicsDeveloperSettings");

/** EBoneForwardAxis values in ElilToonKawaiiPhysicsAxis order. */
const TCHAR* const AxisNames[] = {TEXT("X_Positive"), TEXT("X_Negative"), TEXT("Y_Positive"), TEXT("Y_Negative"), TEXT("Z_Positive"), TEXT("Z_Negative")};
const TCHAR* const SimulationSpaceNames[] = {TEXT("ComponentSpace")};
const TCHAR* const SphericalLimitTypeNames[] = {TEXT("Outer"), TEXT("Inner")};

/** FKawaiiPhysicsSettings fields and the node curves that scale them, in FlilToonKawaiiPhysicsNodeSettings order. */
const TCHAR* const SettingNames[] = {TEXT("Damping"), TEXT("Stiffness"), TEXT("WorldDampingLocation"), TEXT("WorldDampingRotation"), TEXT("Radius"), TEXT("LimitAngle")};
const TCHAR* const CurveNames[] = {TEXT("DampingCurveData"), TEXT("StiffnessCurveData"), TEXT("WorldDampingLocationCurveData"),
	TEXT("WorldDampingRotationCurveData"), TEXT("RadiusCurveData"), TEXT("LimitAngleCurveData")};
constexpr int32 NumSettings = UE_ARRAY_COUNT(SettingNames);

/** One of the node's limit arrays and the FCollisionLimitBase fields of its element struct. */
struct FLimitFields
{
	const FArrayProperty* Array = nullptr;
	const UScriptStruct* Struct = nullptr;
	const FStructProperty* DrivingBone = nullptr;
	const FStructProperty* OffsetLocation = nullptr;
	const FStructProperty* OffsetRotation = nullptr;
	/** Editor-only and optional: only left out of fingerprints. */
	const FStructProperty* Guid = nullptr;
};

/** Everything written to a node, resolved once. */
struct FSchema
{
	UClass* GraphNode = nullptr;
	const FStructProperty* Node = nullptr;

	const FStructProperty* RootBone = nullptr;
	const FArrayProperty* ExcludeBones = nullptr;
	const FArrayProperty* AdditionalRootBones = nullptr;
	const FStructProperty* AdditionalRootBone = nullptr;
	const FArrayProperty* OverrideExcludeBones = nullptr;
	const FBoolProperty* UseOverrideExcludeBones = nullptr;
	const FFloatProperty* DummyBoneLength = nullptr;
	const FProperty* BoneForwardAxis = nullptr;
	const FProperty* SimulationSpace = nullptr;
	const FIntProperty* TargetFramerate = nullptr;
	const FStructProperty* PhysicsSettings = nullptr;
	const FFloatProperty* Settings[NumSettings] = {};
	const FStructProperty* Curves[NumSettings] = {};
	const FStructProperty* Gravity = nullptr;
	const FBoolProperty* UseLegacyGravity = nullptr;
	const FBoolProperty* UseDefaultGravityZProjectSetting = nullptr;
	const FBoolProperty* UseWorldSpaceGravity = nullptr;

	FLimitFields Sphere, Capsule, Box, Plane;
	const FFloatProperty* SphereRadius = nullptr;
	const FProperty* SphereLimitType = nullptr;
	const FFloatProperty* CapsuleRadius = nullptr;
	const FFloatProperty* CapsuleLength = nullptr;
	const FStructProperty* BoxExtent = nullptr;

	const FArrayProperty* BoneConstraints = nullptr;
	const FStructProperty* Bone1 = nullptr;
	const FStructProperty* Bone2 = nullptr;

	const FLimitFields& LimitFields(FlilToonKawaiiPhysicsLimit::EShape Shape) const
	{
		switch (Shape)
		{
		case FlilToonKawaiiPhysicsLimit::EShape::Capsule: return Capsule;
		case FlilToonKawaiiPhysicsLimit::EShape::Box: return Box;
		case FlilToonKawaiiPhysicsLimit::EShape::Plane: return Plane;
		default: return Sphere;
		}
	}
};

const UEnum* EnumOf(const FProperty* Property)
{
	if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property)) { return Enum->GetEnum(); }
	if (const FByteProperty* Byte = CastField<FByteProperty>(Property)) { return Byte->Enum; }
	return nullptr;
}

/** Finds properties by name and type, and lists every one that is missing or of another type. */
struct FResolver
{
	TArray<FString> Missing;

	/** A null owner was reported when it was looked up, so its properties are not listed again. */
	template<typename T>
	const T* Find(const UStruct* Owner, const TCHAR* Name)
	{
		const T* Property = Owner ? FindFProperty<T>(Owner, Name) : nullptr;
		if (Owner && !Property) { Missing.Add(Owner->GetName() + TEXT(".") + Name); }
		return Property;
	}

	const FStructProperty* FindStruct(const UStruct* Owner, const TCHAR* Name, const UScriptStruct* Type = nullptr)
	{
		const FStructProperty* Property = Find<FStructProperty>(Owner, Name);
		if (Property && Type && Property->Struct != Type)
		{
			Missing.Add(FString::Printf(TEXT("%s.%s (as %s)"), *Owner->GetName(), Name, *Type->GetName()));
			return nullptr;
		}
		return Property;
	}

	/** An array of structs; OutStruct is its element struct, which must be Type when given. */
	const FArrayProperty* FindArray(const UStruct* Owner, const TCHAR* Name, const UScriptStruct*& OutStruct, const UScriptStruct* Type = nullptr)
	{
		OutStruct = nullptr;
		const FArrayProperty* Property = Find<FArrayProperty>(Owner, Name);
		const FStructProperty* Inner = Property ? CastField<FStructProperty>(Property->Inner) : nullptr;
		if (Property && (!Inner || (Type && Inner->Struct != Type)))
		{
			Missing.Add(FString::Printf(TEXT("%s.%s (as an array of %s)"), *Owner->GetName(), Name, Type ? *Type->GetName() : TEXT("structs")));
			return nullptr;
		}
		OutStruct = Inner ? Inner->Struct : nullptr;
		return Property;
	}

	/** An enum property that has every value in Values. */
	const FProperty* FindEnum(const UStruct* Owner, const TCHAR* Name, TConstArrayView<const TCHAR*> Values)
	{
		const FProperty* Property = Find<FProperty>(Owner, Name);
		const UEnum* Enum = EnumOf(Property);
		if (!Property) { return nullptr; }
		for (const TCHAR* Value : Values)
		{
			if (!Enum || Enum->GetValueByNameString(Value) == INDEX_NONE)
			{
				Missing.Add(FString::Printf(TEXT("%s.%s value %s"), *Owner->GetName(), Name, Value));
				return nullptr;
			}
		}
		return Property;
	}

	FLimitFields FindLimits(const UStruct* Node, const TCHAR* Name)
	{
		FLimitFields Fields;
		Fields.Array = FindArray(Node, Name, Fields.Struct);
		Fields.DrivingBone = FindStruct(Fields.Struct, TEXT("DrivingBone"), FBoneReference::StaticStruct());
		Fields.OffsetLocation = FindStruct(Fields.Struct, TEXT("OffsetLocation"), TBaseStructure<FVector>::Get());
		Fields.OffsetRotation = FindStruct(Fields.Struct, TEXT("OffsetRotation"), TBaseStructure<FRotator>::Get());
		const FStructProperty* Guid = Fields.Struct ? FindFProperty<FStructProperty>(Fields.Struct, TEXT("Guid")) : nullptr;
		Fields.Guid = Guid && Guid->Struct == TBaseStructure<FGuid>::Get() ? Guid : nullptr;
		return Fields;
	}
};

/** Empty when every class and property was found; otherwise why KawaiiPhysics cannot be used. */
FString Resolve(FSchema& S)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindEnabledPlugin(PluginName);
	if (!Plugin) { return TEXT("The KawaiiPhysics plugin is not enabled in this project."); }
	const FString Version = Plugin->GetDescriptor().VersionName;
	if (!FModuleManager::Get().IsModuleLoaded(EditorModuleName) && !FModuleManager::Get().LoadModule(EditorModuleName))
	{
		return FString::Printf(TEXT("KawaiiPhysics %s is enabled, but its editor module %s could not be loaded."), *Version, EditorModuleName);
	}
	FResolver R;
	S.GraphNode = FindObject<UClass>(nullptr, GraphNodeClassPath);
	if (!S.GraphNode || !S.GraphNode->IsChildOf(UAnimGraphNode_Base::StaticClass()))
	{
		S.GraphNode = nullptr;
		R.Missing.Add(GraphNodeClassPath);
	}
	S.Node = R.FindStruct(S.GraphNode, TEXT("Node"));
	const UScriptStruct* Node = S.Node ? S.Node->Struct : nullptr;
	const UScriptStruct* BoneReference = FBoneReference::StaticStruct();
	const UScriptStruct* Element = nullptr;

	S.RootBone = R.FindStruct(Node, TEXT("RootBone"), BoneReference);
	S.ExcludeBones = R.FindArray(Node, TEXT("ExcludeBones"), Element, BoneReference);
	const UScriptStruct* RootSetting = nullptr;
	S.AdditionalRootBones = R.FindArray(Node, TEXT("AdditionalRootBones"), RootSetting);
	S.AdditionalRootBone = R.FindStruct(RootSetting, TEXT("RootBone"), BoneReference);
	S.OverrideExcludeBones = R.FindArray(RootSetting, TEXT("OverrideExcludeBones"), Element, BoneReference);
	S.UseOverrideExcludeBones = R.Find<FBoolProperty>(RootSetting, TEXT("bUseOverrideExcludeBones"));
	S.DummyBoneLength = R.Find<FFloatProperty>(Node, TEXT("DummyBoneLength"));
	S.BoneForwardAxis = R.FindEnum(Node, TEXT("BoneForwardAxis"), MakeArrayView(AxisNames));
	S.SimulationSpace = R.FindEnum(Node, TEXT("SimulationSpace"), MakeArrayView(SimulationSpaceNames));
	S.TargetFramerate = R.Find<FIntProperty>(Node, TEXT("TargetFramerate"));
	S.PhysicsSettings = R.FindStruct(Node, TEXT("PhysicsSettings"));
	const UScriptStruct* Settings = S.PhysicsSettings ? S.PhysicsSettings->Struct : nullptr;
	for (int32 Index = 0; Index < NumSettings; ++Index)
	{
		S.Settings[Index] = R.Find<FFloatProperty>(Settings, SettingNames[Index]);
		S.Curves[Index] = R.FindStruct(Node, CurveNames[Index], FRuntimeFloatCurve::StaticStruct());
	}
	S.Gravity = R.FindStruct(Node, TEXT("Gravity"), TBaseStructure<FVector>::Get());
	S.UseLegacyGravity = R.Find<FBoolProperty>(Node, TEXT("bUseLegacyGravity"));
	S.UseDefaultGravityZProjectSetting = R.Find<FBoolProperty>(Node, TEXT("bUseDefaultGravityZProjectSetting"));
	S.UseWorldSpaceGravity = R.Find<FBoolProperty>(Node, TEXT("bUseWorldSpaceGravity"));

	S.Sphere = R.FindLimits(Node, TEXT("SphericalLimits"));
	S.Capsule = R.FindLimits(Node, TEXT("CapsuleLimits"));
	S.Box = R.FindLimits(Node, TEXT("BoxLimits"));
	S.Plane = R.FindLimits(Node, TEXT("PlanarLimits"));
	S.SphereRadius = R.Find<FFloatProperty>(S.Sphere.Struct, TEXT("Radius"));
	S.SphereLimitType = R.FindEnum(S.Sphere.Struct, TEXT("LimitType"), MakeArrayView(SphericalLimitTypeNames));
	S.CapsuleRadius = R.Find<FFloatProperty>(S.Capsule.Struct, TEXT("Radius"));
	S.CapsuleLength = R.Find<FFloatProperty>(S.Capsule.Struct, TEXT("Length"));
	S.BoxExtent = R.FindStruct(S.Box.Struct, TEXT("Extent"), TBaseStructure<FVector>::Get());

	const UScriptStruct* Constraint = nullptr;
	S.BoneConstraints = R.FindArray(Node, TEXT("BoneConstraints"), Constraint);
	S.Bone1 = R.FindStruct(Constraint, TEXT("Bone1"), BoneReference);
	S.Bone2 = R.FindStruct(Constraint, TEXT("Bone2"), BoneReference);

	if (!R.Missing.IsEmpty())
	{
		return FString::Printf(TEXT("KawaiiPhysics %s does not have what lilToonUE writes (validated with %s): %s."),
			*Version, ValidatedVersion, *FString::Join(R.Missing, TEXT(", ")));
	}
	return FString();
}

/** Plugins are only enabled or disabled with a restart, so the first answer holds. */
const FSchema* GetSchema(FString* OutReason)
{
	static FSchema Schema;
	static TOptional<FString> Reason;
	if (!Reason.IsSet()) { Reason = Resolve(Schema); }
	if (OutReason) { *OutReason = Reason.GetValue(); }
	return Reason->IsEmpty() ? &Schema : nullptr;
}

void SetBone(const FStructProperty* Property, void* Container, FName Bone)
{
	Property->ContainerPtrToValuePtr<FBoneReference>(Container)->BoneName = Bone;
}

void SetBones(const FArrayProperty* Property, void* Container, const TArray<FName>& Bones)
{
	FScriptArrayHelper Array(Property, Property->ContainerPtrToValuePtr<void>(Container));
	Array.EmptyValues();
	for (const FName Bone : Bones) { reinterpret_cast<FBoneReference*>(Array.GetRawPtr(Array.AddValue()))->BoneName = Bone; }
}

template<typename T>
void SetStruct(const FStructProperty* Property, void* Container, const T& Value)
{
	*Property->ContainerPtrToValuePtr<T>(Container) = Value;
}

void SetEnum(const FProperty* Property, void* Container, const TCHAR* Name)
{
	// Every value written was checked when the property was resolved.
	const int64 Value = EnumOf(Property)->GetValueByNameString(Name);
	void* Data = Property->ContainerPtrToValuePtr<void>(Container);
	if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property)) { Enum->GetUnderlyingProperty()->SetIntPropertyValue(Data, Value); }
	else { CastFieldChecked<FByteProperty>(Property)->SetIntPropertyValue(Data, Value); }
}

/** Appends a default-constructed element. Set it before adding another: adding may move the array. */
void* AddElement(const FArrayProperty* Property, void* Container)
{
	FScriptArrayHelper Array(Property, Property->ContainerPtrToValuePtr<void>(Container));
	return Array.GetRawPtr(Array.AddValue());
}

void Write(const FSchema& S, UAnimGraphNode_Base& GraphNode, const FlilToonKawaiiPhysicsNodeSettings& In)
{
	void* Node = S.Node->ContainerPtrToValuePtr<void>(&GraphNode);
	SetBone(S.RootBone, Node, In.Roots[0].Bone);
	SetBones(S.ExcludeBones, Node, In.Roots[0].ExcludeBones);
	FScriptArrayHelper(S.AdditionalRootBones, S.AdditionalRootBones->ContainerPtrToValuePtr<void>(Node)).EmptyValues();
	for (int32 Index = 1; Index < In.Roots.Num(); ++Index)
	{
		void* Root = AddElement(S.AdditionalRootBones, Node);
		SetBone(S.AdditionalRootBone, Root, In.Roots[Index].Bone);
		SetBones(S.OverrideExcludeBones, Root, In.Roots[Index].ExcludeBones);
		S.UseOverrideExcludeBones->SetPropertyValue_InContainer(Root, true);
	}
	S.DummyBoneLength->SetPropertyValue_InContainer(Node, In.DummyBoneLength);
	SetEnum(S.BoneForwardAxis, Node, AxisNames[static_cast<int32>(In.BoneForwardAxis)]);
	// World damping and the mapped stiffness assume these; they are KawaiiPhysics' defaults, set in case those change.
	SetEnum(S.SimulationSpace, Node, TEXT("ComponentSpace"));
	S.TargetFramerate->SetPropertyValue_InContainer(Node, In.TargetFramerate);
	void* Physics = S.PhysicsSettings->ContainerPtrToValuePtr<void>(Node);
	const float Values[NumSettings] = {In.Damping, In.Stiffness, In.WorldDampingLocation, In.WorldDampingRotation, In.Radius, In.LimitAngle};
	const FRuntimeFloatCurve* Curves[NumSettings] = {&In.DampingCurve, &In.StiffnessCurve, &In.WorldDampingLocationCurve,
		&In.WorldDampingRotationCurve, &In.RadiusCurve, &In.LimitAngleCurve};
	for (int32 Index = 0; Index < NumSettings; ++Index)
	{
		S.Settings[Index]->SetPropertyValue_InContainer(Physics, Values[Index]);
		SetStruct(S.Curves[Index], Node, *Curves[Index]);
	}
	SetStruct(S.Gravity, Node, In.Gravity);
	S.UseLegacyGravity->SetPropertyValue_InContainer(Node, false);
	S.UseDefaultGravityZProjectSetting->SetPropertyValue_InContainer(Node, false);
	S.UseWorldSpaceGravity->SetPropertyValue_InContainer(Node, true);

	for (const FLimitFields* Fields : {&S.Sphere, &S.Capsule, &S.Box, &S.Plane})
	{
		FScriptArrayHelper(Fields->Array, Fields->Array->ContainerPtrToValuePtr<void>(Node)).EmptyValues();
	}
	for (const FlilToonKawaiiPhysicsLimit& Limit : In.Limits)
	{
		const FLimitFields& Fields = S.LimitFields(Limit.Shape);
		void* Element = AddElement(Fields.Array, Node);
		SetBone(Fields.DrivingBone, Element, Limit.DrivingBone);
		SetStruct(Fields.OffsetLocation, Element, Limit.OffsetLocation);
		SetStruct(Fields.OffsetRotation, Element, Limit.OffsetRotation);
		switch (Limit.Shape)
		{
		case FlilToonKawaiiPhysicsLimit::EShape::Sphere:
			S.SphereRadius->SetPropertyValue_InContainer(Element, Limit.Radius);
			SetEnum(S.SphereLimitType, Element, Limit.bInner ? TEXT("Inner") : TEXT("Outer"));
			break;
		case FlilToonKawaiiPhysicsLimit::EShape::Capsule:
			S.CapsuleRadius->SetPropertyValue_InContainer(Element, Limit.Radius);
			S.CapsuleLength->SetPropertyValue_InContainer(Element, Limit.Length);
			break;
		case FlilToonKawaiiPhysicsLimit::EShape::Box:
			SetStruct(S.BoxExtent, Element, Limit.Extent);
			break;
		case FlilToonKawaiiPhysicsLimit::EShape::Plane:
			break;
		}
	}
	FScriptArrayHelper(S.BoneConstraints, S.BoneConstraints->ContainerPtrToValuePtr<void>(Node)).EmptyValues();
	for (const TPair<FName, FName>& Pair : In.BoneConstraints)
	{
		void* Element = AddElement(S.BoneConstraints, Node);
		SetBone(S.Bone1, Element, Pair.Key);
		SetBone(S.Bone2, Element, Pair.Value);
	}
}
}

bool IsAvailable(FString* OutReason)
{
	return GetSchema(OutReason) != nullptr;
}

FString GetVersion()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindEnabledPlugin(PluginName);
	return Plugin ? Plugin->GetDescriptor().VersionName : FString();
}

bool UsesFixedSubstepping()
{
	// Versions without the setting step by the frame's delta time.
	const UClass* Class = FindObject<UClass>(nullptr, DeveloperSettingsClassPath);
	const FBoolProperty* Property = Class ? FindFProperty<FBoolProperty>(Class, TEXT("bUseFixedSubstepping")) : nullptr;
	return Property && Property->GetPropertyValue_InContainer(Class->GetDefaultObject());
}

UAnimGraphNode_Base* CreateGraphNode(UEdGraph& Graph, const FlilToonKawaiiPhysicsNodeSettings& Settings, FString& OutError)
{
	const FSchema* S = GetSchema(&OutError);
	if (!S) { return nullptr; }
	if (Settings.Roots.IsEmpty())
	{
		OutError = TEXT("A KawaiiPhysics node needs a root bone.");
		return nullptr;
	}
	FGraphNodeCreator<UAnimGraphNode_Base> Creator(Graph);
	UAnimGraphNode_Base* Node = Creator.CreateNode(false, S->GraphNode);
	// Before the pins are made, so that they match the settings.
	Write(*S, *Node, Settings);
	Creator.Finalize();
	return Node;
}

FString ExportNodeSettings(const UEdGraphNode& GraphNode)
{
	const FSchema* S = GetSchema(nullptr);
	if (!S || !GraphNode.IsA(S->GraphNode)) { return FString(); }
	const UScriptStruct* Struct = S->Node->Struct;
	// A copy without the limits' GUIDs: they identify limits for the editor and are renewed on duplicates.
	FStructOnScope Copy(Struct);
	Struct->CopyScriptStruct(Copy.GetStructMemory(), S->Node->ContainerPtrToValuePtr<void>(&GraphNode));
	for (const FLimitFields* Fields : {&S->Sphere, &S->Capsule, &S->Box, &S->Plane})
	{
		if (!Fields->Guid) { continue; }
		FScriptArrayHelper Array(Fields->Array, Fields->Array->ContainerPtrToValuePtr<void>(Copy.GetStructMemory()));
		for (int32 Index = 0; Index < Array.Num(); ++Index) { *Fields->Guid->ContainerPtrToValuePtr<FGuid>(Array.GetRawPtr(Index)) = FGuid(); }
	}
	FString Text;
	Struct->ExportText(Text, Copy.GetStructMemory(), nullptr, nullptr, PPF_None, nullptr);
	return Text;
}
}
