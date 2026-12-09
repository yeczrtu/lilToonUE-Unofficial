#pragma once
#include "CoreMinimal.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/BlendProfile.h"
#include "Animation/AnimSubsystem.h"
#include "lilToonUnityAnimatorTypes.h"
#include "lilToonUnityGraphNodes.generated.h"

/** Capture after the Event Graph, before parallel animation work begins. */
USTRUCT()
struct LILTOONRUNTIME_API FAnimSubsystem_lilToonUnityParameters : public FAnimSubsystem
{
 GENERATED_BODY()
 virtual void OnPostUpdate_GameThread(FAnimSubsystemUpdateContext& Context) const override;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityConditionRow
{
 GENERATED_BODY()
 UPROPERTY(EditAnywhere, Category="Condition", meta=(GetOptions="GetParameterOptions")) FName Parameter;
 UPROPERTY(EditAnywhere, Category="Condition") ElilToonAnimatorParameterType Type = ElilToonAnimatorParameterType::Bool;
 UPROPERTY(EditAnywhere, Category="Condition") ElilToonAnimatorConditionMode Comparison = ElilToonAnimatorConditionMode::If;
 UPROPERTY(EditAnywhere, Category="Condition") double Threshold = 0;
};
/** Value data copied to the generated animation instance defaults. */
USTRUCT()
struct LILTOONRUNTIME_API FlilToonUnityConditionSet
{
 GENERATED_BODY()
 UPROPERTY() TArray<FlilToonUnityConditionRow> Conditions;
 UPROPERTY() bool bHasExitTime = false;
 UPROPERTY() double ExitTimeSeconds = 0;
};
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityWrittenBone
{
 GENERATED_BODY()
 UPROPERTY(EditAnywhere, Category="Write Profile") FName Bone;
 UPROPERTY(EditAnywhere, Category="Write Profile", meta=(Bitmask)) uint8 Channels = 7;
};
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityWriteProfile
{
 GENERATED_BODY()
 UPROPERTY(EditAnywhere, Category="Write Profile") FName Curve;
 UPROPERTY(EditAnywhere, Category="Write Profile") TArray<FlilToonUnityWrittenBone> Bones;
 UPROPERTY(EditAnywhere, Category="Write Profile") TArray<FName> Curves;
};
USTRUCT(BlueprintInternalUseOnly)
struct LILTOONRUNTIME_API FAnimNode_lilToonUnityLayerCompose : public FAnimNode_Base
{
 GENERATED_BODY()
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Links) FPoseLink BasePose;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Links) FPoseLink LayerPose;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PinShownByDefault)) float Weight = 1;
 UPROPERTY(EditAnywhere, Category=Settings) bool bAdditive = false;
 /**
  * Unity additive layers: the layer pose is the Skeleton reference pose composed with Unity's additive delta.
  * Rotation is applied on the right with Unity's weighting, translation and scale differences add. When false, the
  * earlier behavior is kept: the delta from the reference pose is applied on the left and scale multiplies.
  */
 UPROPERTY(EditAnywhere, Category=Settings, meta=(EditCondition="bAdditive")) bool bUnityAdditiveDelta = false;
 UPROPERTY(EditAnywhere, Category=Settings) TObjectPtr<UBlendProfile> Mask;
 UPROPERTY(EditAnywhere, Category=Settings) TArray<FlilToonUnityWriteProfile> Profiles;
 virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
 virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
 virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
 virtual void Evaluate_AnyThread(FPoseContext& Output) override;
 virtual void GatherDebugData(FNodeDebugData& DebugData) override;
private:
 struct FCachedWrittenBone { int32 Index; uint8 Channels; };
 TArray<TArray<FCachedWrittenBone>> CachedBones;
 TArray<float> CachedMask;
 float RootMotionMaskWeight = 0;
};
