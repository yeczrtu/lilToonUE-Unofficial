#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"

class UAnimGraphNode_Base;
class UEdGraph;
class UEdGraphNode;

/** A KawaiiPhysics collision limit. Offsets are in the driving bone's frame as KawaiiPhysics applies it, which includes the bone's scale. */
struct FlilToonKawaiiPhysicsLimit
{
	enum class EShape : uint8 { Sphere, Capsule, Box, Plane };

	EShape Shape = EShape::Sphere;
	FName DrivingBone;
	FVector OffsetLocation = FVector::ZeroVector;
	FRotator OffsetRotation = FRotator::ZeroRotator;
	float Radius = 0.f;
	/** Capsules: distance between the cap centres. */
	float Length = 0.f;
	/** Boxes: half extents. */
	FVector Extent = FVector::ZeroVector;
	/** Spheres: keeps the bones inside instead of outside. */
	bool bInner = false;
};

/** A root whose descendants are simulated, except ExcludeBones and their subtrees. */
struct FlilToonKawaiiPhysicsRoot
{
	FName Bone;
	TArray<FName> ExcludeBones;
};

/** The bone axis along which KawaiiPhysics places tip dummies beyond leaf bones. */
enum class ElilToonKawaiiPhysicsAxis : uint8 { XPositive, XNegative, YPositive, YNegative, ZPositive, ZNegative };

/** What lilToonUE sets on one KawaiiPhysics node; every other property keeps KawaiiPhysics' default. */
struct FlilToonKawaiiPhysicsNodeSettings
{
	/** The first root is the node's RootBone; the others are AdditionalRootBones with their own exclusions. */
	TArray<FlilToonKawaiiPhysicsRoot> Roots;
	float DummyBoneLength = 0.f;
	ElilToonKawaiiPhysicsAxis BoneForwardAxis = ElilToonKawaiiPhysicsAxis::XPositive;
	int32 TargetFramerate = 60;

	/** PhysicsSettings, each multiplied per bone by its curve over the bone's length rate from its root. */
	float Damping = 0.f;
	float Stiffness = 0.f;
	float WorldDampingLocation = 0.f;
	float WorldDampingRotation = 0.f;
	float Radius = 0.f;
	float LimitAngle = 0.f;
	FRuntimeFloatCurve DampingCurve;
	FRuntimeFloatCurve StiffnessCurve;
	FRuntimeFloatCurve WorldDampingLocationCurve;
	FRuntimeFloatCurve WorldDampingRotationCurve;
	FRuntimeFloatCurve RadiusCurve;
	FRuntimeFloatCurve LimitAngleCurve;

	/** World-space gravity (cm/s^2). */
	FVector Gravity = FVector::ZeroVector;
	TArray<FlilToonKawaiiPhysicsLimit> Limits;
	TArray<TPair<FName, FName>> BoneConstraints;
};

/**
 * KawaiiPhysics (github.com/pafuhana1213/KawaiiPhysics) as lilToonUE uses it. lilToonUE has no
 * build or plugin dependency on it: its classes and properties are found by name when the plugin
 * is enabled in the project, and this is the only code that names them. A version that lacks one
 * of them is reported as unavailable instead of being written to.
 */
namespace lilToon::KawaiiPhysics
{
/** The version this integration was validated with. Other versions are used when every property is found. */
extern const TCHAR* const ValidatedVersion;

/** True when KawaiiPhysics is enabled and has every class and property written here; otherwise OutReason says why. */
bool IsAvailable(FString* OutReason = nullptr);

/** VersionName of the enabled plugin; empty when it is not enabled. */
FString GetVersion();

/** False when the project turned off KawaiiPhysics' fixed substepping, which makes one step 1/TargetFramerate. */
bool UsesFixedSubstepping();

/** A new KawaiiPhysics node in Graph with Settings written before its pins are made; null with OutError on failure. */
UAnimGraphNode_Base* CreateGraphNode(UEdGraph& Graph, const FlilToonKawaiiPhysicsNodeSettings& Settings, FString& OutError);

/** The node's saved anim node properties as text, without the limits' editor-only GUIDs; empty for other nodes. */
FString ExportNodeSettings(const UEdGraphNode& Node);
}
