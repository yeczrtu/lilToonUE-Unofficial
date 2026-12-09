#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Engine/DataAsset.h"
#include "lilToonSecondaryMotion.generated.h"

class USkeletalMesh;
class USkeleton;

/**
 * Source-independent secondary motion ("揺れ物") setup. Importers map each source format
 * (VRChat PhysBone, DynamicBone, later VRM SpringBone and MMD rigid bodies)
 * into physical units; converters (ControlRigDynamics first) read only this model.
 *
 * Units: lengths in cm, frequencies in Hz, angles in degrees, gravity as a multiple of
 * standard gravity. Bone-relative transforms use the owning bone's unscaled frame.
 */

UENUM(BlueprintType)
enum class ElilToonSecondaryMotionSourceKind : uint8
{
	Unknown = 0,
	VRChatPhysBone = 1,
	VRChatPhysBoneCollider = 2,
	DynamicBone = 3,
	DynamicBoneCollider = 4,
	DynamicBonePlaneCollider = 5,
	VRM0SpringBone = 9,
	VRM1SpringBone = 10,
	MMDRigidBody = 11,
	MMDJoint = 12
};

/** Chain position used to evaluate a multiplier curve; 0 is the chain root and 1 the farthest tip. */
UENUM(BlueprintType)
enum class ElilToonSecondaryMotionCurveDomain : uint8
{
	/** Bone depth divided by the deepest bone depth of the chain. */
	NormalizedDepth = 0,
	/** Accumulated bone length divided by the longest root-to-tip length of the chain. */
	NormalizedLength = 1
};

UENUM(BlueprintType)
enum class ElilToonSecondaryMotionAngleLimitType : uint8
{
	None = 0,
	/** Deviation from the animated direction is limited to AngleLimitDeg in every direction. */
	Cone = 1,
	/** AngleLimitDeg about the limit frame's X axis; AngleLimitDeg2 across it. */
	Hinge = 2,
	/** Elliptical limit with AngleLimitDeg and AngleLimitDeg2 as the two half-angles. */
	Polar = 3
};

UENUM(BlueprintType)
enum class ElilToonSecondaryMotionColliderShape : uint8
{
	Sphere = 0,
	/** Axis along local +Z; LengthCm excludes the hemispherical caps. */
	Capsule = 1,
	/** Normal along local +Z; the half-space below the plane is blocked. */
	Plane = 2,
	Box = 3
};

UENUM(BlueprintType)
enum class ElilToonSecondaryMotionLinkKind : uint8
{
	/** Soft distance constraint between two bones of different chains. */
	Distance = 0
};

/** What a secondary motion asset is converted into; each converter has its own post-process AnimBP. */
UENUM(BlueprintType)
enum class ElilToonSecondaryMotionConverter : uint8
{
	/** A ControlRigDynamics rig (UE 5.8, Experimental). */
	ControlRigDynamics = 0 UMETA(DisplayName = "Control Rig Dynamics"),
	/** KawaiiPhysics nodes; needs the KawaiiPhysics plugin in the project. */
	KawaiiPhysics = 1 UMETA(DisplayName = "KawaiiPhysics")
};

/** Where a chain, collider or link came from. Raw fields allow re-mapping without re-import. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionSource
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	ElilToonSecondaryMotionSourceKind Kind = ElilToonSecondaryMotionSourceKind::Unknown;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString ScriptGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int64 ScriptFileId = 0;

	/** Source asset (prefab, scene or model) that owns the component. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString AssetGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int64 ComponentFileId = 0;

	/** Human-readable hierarchy path of the owning object. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString ComponentPath;

	/** Serialized source values keyed by Unity propertyPath, after prefab overrides. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TMap<FString, FString> RawProperties;

	/** Object references keyed by Unity propertyPath, as "guid:fileID". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TMap<FString, FString> RawReferences;
};

/** A per-bone value: PerBone overrides, otherwise Value scaled by Curve at the bone's chain position. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionScalar
{
	GENERATED_BODY()

	FlilToonSecondaryMotionScalar() = default;
	explicit FlilToonSecondaryMotionScalar(float InValue) : Value(InValue) {}

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	float Value = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	bool bUseCurve = false;

	/** Multiplier of Value over the chain position selected by Domain. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (EditCondition = "bUseCurve"))
	FRuntimeFloatCurve Curve;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (EditCondition = "bUseCurve"))
	ElilToonSecondaryMotionCurveDomain Domain = ElilToonSecondaryMotionCurveDomain::NormalizedLength;

	/** Absolute values for individual bones, for sources that author values per joint. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TMap<FName, float> PerBone;

	float Evaluate(FName Bone, float NormalizedDepth, float NormalizedLength) const;
	bool IsFinite() const;
};

/** Chain dynamics. Each scalar is evaluated per bone. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionParameters
{
	GENERATED_BODY()

	FlilToonSecondaryMotionParameters();

	/** Natural frequency of the spring that returns each bone to its animated pose (Hz). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar RestoreFrequencyHz;

	/** Damping ratio of that spring; 1 is critically damped. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar RestoreDampingRatio;

	/** Rate at which velocity relaxes toward still air (Hz). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar AirDampingHz;

	/** Multiple of standard gravity. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar GravityScale;

	/** Unit gravity direction in UE world space. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FVector GravityDirection = FVector(0.0, 0.0, -1.0);

	/** How much movement of the whole character drives the chain; 0 follows the character rigidly. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar InertiaAmount;

	/** 0 tracks the absolute animated position, 1 tracks the animated direction from the parent. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar DirectionalFollow;

	/** Collision radius of each bone (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar CollisionRadiusCm;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	ElilToonSecondaryMotionAngleLimitType AngleLimitType = ElilToonSecondaryMotionAngleLimitType::None;

	/** Maximum deviation from the animated direction (degrees). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar AngleLimitDeg;

	/** Second half-angle for Hinge and Polar limits (degrees). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar AngleLimitDeg2;

	/** Orientation of the limit relative to each bone's animated frame. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FRotator AngleLimitFrame = FRotator::ZeroRotator;

	/** How firmly the angle limit is enforced (Hz). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar AngleLimitStiffnessHz;

	/** Collision friction, 0..1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar Friction;

	/** Allowed stretch as a fraction of the rest length; 0 keeps bone lengths. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionScalar MaxStretchRatio;

	bool IsFinite() const;
};

/** One simulated element of a chain, ordered so parents precede children. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionChainBone
{
	GENERATED_BODY()

	/** Skeleton bone name, or a generated name for a virtual tip. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName Bone;

	/** Parent element in this chain; None for the chain root. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName Parent;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0", ClampMax = "1"))
	float NormalizedDepth = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0", ClampMax = "1"))
	float NormalizedLength = 0.f;

	/** A point beyond a leaf bone that lets the leaf rotate; it is not a skeleton bone. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	bool bVirtualTip = false;

	/** Virtual tip position in the parent bone's unscaled frame (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (EditCondition = "bVirtualTip"))
	FVector TipOffsetCm = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionChain
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	bool bEnabled = true;

	/** Animated anchor of the chain; it is not simulated. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName RootBone;

	/** Bones whose subtrees are excluded from the chain. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FName> ExcludedBones;

	/** Resolved chain elements, root first. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FlilToonSecondaryMotionChainBone> Bones;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FlilToonSecondaryMotionParameters Parameters;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	bool bAllowCollision = true;

	/** Ids of colliders that push this chain out. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FName> Colliders;

	/** Ids of colliders that keep every element of this chain inside. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FName> InsideColliders;

	/** Index into UlilToonSecondaryMotionAsset::Sources. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int32 SourceIndex = INDEX_NONE;

	const FlilToonSecondaryMotionChainBone* FindBone(FName Bone) const;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionCollider
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName Id;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	ElilToonSecondaryMotionColliderShape Shape = ElilToonSecondaryMotionColliderShape::Sphere;

	/** Keeps chains inside the shape instead of outside. Planes cannot be inside colliders. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	bool bInside = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName Bone;

	/** Shape frame in the bone's unscaled frame (cm). Scale is ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FTransform LocalTransform = FTransform::Identity;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0"))
	float RadiusCm = 0.f;

	/** Radius at the +Z end of a tapered capsule; 0 uses RadiusCm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0"))
	float Radius2Cm = 0.f;

	/** Capsule core length, excluding the caps (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0"))
	float LengthCm = 0.f;

	/** Full box extents (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FVector BoxExtentCm = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int32 SourceIndex = INDEX_NONE;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionLink
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName BoneA;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FName BoneB;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	ElilToonSecondaryMotionLinkKind Kind = ElilToonSecondaryMotionLinkKind::Distance;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0"))
	float StiffnessHz = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0"))
	float DampingRatio = 1.f;

	/** Target length relative to the rest distance. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion", meta = (ClampMin = "0"))
	float LengthMultiplier = 1.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int32 SourceIndex = INDEX_NONE;
};

/** A source setting that was kept as raw data but not converted. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonSecondaryMotionUnsupported
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int32 SourceIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString Property;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString Reason;
};

/** Secondary motion of one source asset (for example a prefab) bound to one skeleton. */
UCLASS(BlueprintType)
class LILTOONRUNTIME_API UlilToonSecondaryMotionAsset : public UDataAsset
{
	GENERATED_BODY()
public:
	static constexpr int32 CurrentSchemaVersion = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	int32 SchemaVersion = CurrentSchemaVersion;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TSoftObjectPtr<USkeleton> Skeleton;

	/** Meshes that receive the converted setup. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<TSoftObjectPtr<USkeletalMesh>> TargetMeshes;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TSoftObjectPtr<USkeletalMesh> PreviewMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString SourceAssetGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString SourceAssetPath;

	/** ComputeContentHash() when the asset was written by an importer. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	FString ImportedContentHash;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FlilToonSecondaryMotionSource> Sources;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FlilToonSecondaryMotionChain> Chains;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FlilToonSecondaryMotionCollider> Colliders;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FlilToonSecondaryMotionLink> Links;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion")
	TArray<FlilToonSecondaryMotionUnsupported> Unsupported;

	/** Outputs of the last conversion. Soft paths keep this module free of converter dependencies. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion|Generated")
	FSoftObjectPath GeneratedControlRig;

	/** Runs GeneratedControlRig. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion|Generated")
	FSoftObjectPath GeneratedPostProcessAnimBlueprint;

	/** KawaiiPhysics nodes; set only by converting to KawaiiPhysics. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Secondary Motion|Generated")
	FSoftObjectPath GeneratedKawaiiPhysicsAnimBlueprint;

	/** The generated post-process AnimBP of Converter. */
	const FSoftObjectPath& GetGeneratedPostProcess(ElilToonSecondaryMotionConverter Converter) const;
	FSoftObjectPath& GetGeneratedPostProcess(ElilToonSecondaryMotionConverter Converter);

	const FlilToonSecondaryMotionChain* FindChain(FName Name) const;
	const FlilToonSecondaryMotionCollider* FindCollider(FName Id) const;
	const FlilToonSecondaryMotionSource* FindSource(int32 Index) const;

	/** Hash of skeleton, meshes, chains, colliders and links; excludes provenance and outputs. */
	FString ComputeContentHash() const;

	/** True when the authored content differs from what the importer wrote. */
	bool HasUserEdits() const;

	/** Structural checks shared by the importer, converters and data validation. */
	bool Validate(TArray<FText>& OutErrors) const;

	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};
