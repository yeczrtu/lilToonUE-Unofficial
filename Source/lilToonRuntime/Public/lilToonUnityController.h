#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "lilToonUnityAnimatorTypes.h"
#include "lilToonUnityCurve.h"
#include "lilToonUnityStatePreset.h"
#include "lilToonUnityController.generated.h"

class UAnimSequence;
class USkeleton;
class UAnimInstance;

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityAnimatedWrite
{
	GENERATED_BODY()
	/** Exact target and translated field. Values are sampled in Unity units. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonUnityStateWrite Binding;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonUnityCurve Curve;
	/** Discrete tracks preserve null materials and source identities. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<float> ObjectTimes;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityStateWrite> ObjectValues;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityControllerMotion
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TObjectPtr<UAnimSequence> Sequence;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TObjectPtr<UlilToonUnityStatePreset> Preset;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityAnimatedWrite> Properties;
	UPROPERTY() FString Name;
	UPROPERTY() float SampleRate = 30;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float StartTime = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Duration = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bLoop = false;
	/** Skeleton indices, including explicitly authored reference-pose/zero writes. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<int32> WrittenBones;
	/** Per-bone authored Transform groups: translation=1, rotation=2, scale=4. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TMap<int32, uint8> WrittenBoneChannels;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FName> WrittenMorphs;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FString> Unresolved;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityParameterBinding
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FString SourceName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FName VariableName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") ElilToonAnimatorParameterType Type = ElilToonAnimatorParameterType::Float;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityPropertyBinding
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonUnityStateWrite Target;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FName ValueCurve;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FName PresenceCurve;
	/** Parallel arrays, in source order. A null material is a distinct value. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FName> CandidateCurves;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityStateWrite> Candidates;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityStateBinding
{
	GENERATED_BODY()
	UPROPERTY() FGuid GraphNodeGuid;
	UPROPERTY() FGuid LayerGraphGuid;
	UPROPERTY() TArray<FName> ParentMachines;
	UPROPERTY() TArray<FName> ParentStates;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bSelector = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FName SelectorParameter;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") int32 SelectorValue = 0;
	UPROPERTY() bool bSelectorFallback = false;
	UPROPERTY() TArray<int32> SelectorExplicitValues;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FString SourceName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FName MachineName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FName StateName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") int32 Layer = 0;
};

/** Routing and public controls only. The standard AnimBP is the editable playback authority. */
UCLASS(BlueprintType)
class LILTOONRUNTIME_API UlilToonUnityController : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TObjectPtr<USkeleton> Skeleton;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TSubclassOf<UAnimInstance> AnimationClass;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TSubclassOf<UAnimInstance> FollowerAnimationClass;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityParameterBinding> Parameters;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FName> LayerWeightVariables;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityPropertyBinding> PropertyBindings;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityStateBinding> States;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FName> ManagedMorphs;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FString> TargetPrefabGuids;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FString> BehaviorChanges;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FString> Unresolved;
};

UENUM(BlueprintType)
enum class ElilToonUnityAnimatorStateKind : uint8
{
 None = 0,
 StateMachine = 1,
 Selector = 2
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityAnimatorStateInfo
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") ElilToonUnityAnimatorStateKind Kind = ElilToonUnityAnimatorStateKind::None;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bHasTime = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") float NormalizedTime = 0;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FString DestinationName;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") float DestinationNormalizedTime = 0;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bHasDestinationTime = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bInTransition = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") float TransitionProgress = 0;
};
