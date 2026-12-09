#pragma once

#include "CoreMinimal.h"
#include "lilToonUnityAnimatorTypes.generated.h"

template<typename ValueType>
struct TLilToonAnimatorNameKeyFuncs : TDefaultMapHashableKeyFuncs<FString, ValueType, false>
{
	static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
	static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
};

template<typename ValueType>
using TLilToonAnimatorNameMap = TMap<FString, ValueType, FDefaultSetAllocator, TLilToonAnimatorNameKeyFuncs<ValueType>>;

/** Unity object identities and parameter names are case sensitive; UObject names are not. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorObjectRef
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Guid;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") int64 FileId = 0;
	bool IsValid() const { return FileId != 0; }
	FString Key() const { return Guid.ToLower() + TEXT(":") + LexToString(FileId); }
	bool operator==(const FlilToonAnimatorObjectRef& Other) const { return FileId == Other.FileId && Guid.Equals(Other.Guid, ESearchCase::IgnoreCase); }
};

UENUM(BlueprintType)
enum class ElilToonAnimatorParameterType : uint8
{
	Invalid = 0,
	Float = 1,
	Integer = 3,
	Bool = 4,
	Trigger = 9
};
UENUM(BlueprintType)
enum class ElilToonUnityBlendType : uint8
{
	Simple1D = 0,
	SimpleDirectional2D = 1,
	FreeformDirectional2D = 2,
	FreeformCartesian2D = 3,
	Direct = 4
};
UENUM(BlueprintType)
enum class ElilToonAnimatorConditionMode : uint8
{
	Invalid = 0,
	If = 1,
	IfNot = 2,
	Greater = 3,
	Less = 4,
	Equals = 6,
	NotEqual = 7
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorParameter
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") ElilToonAnimatorParameterType Type = ElilToonAnimatorParameterType::Float;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float FloatValue = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") int32 IntegerValue = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool BoolValue = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorCondition
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Parameter;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") ElilToonAnimatorConditionMode Mode = ElilToonAnimatorConditionMode::If;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Threshold = 0;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorTransition
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef DestinationState;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef DestinationMachine;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorCondition> Conditions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bExit = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bHasExitTime = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float ExitTime = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bFixedDuration = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Duration = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Offset = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bCanTransitionToSelf = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bSolo = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bMute = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorState
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Tag;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Motion;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorObjectRef> Transitions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Speed = 1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float CycleOffset = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bMirror = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bWriteDefaults = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator", meta=(DisplayName="Use Speed Parameter", ScriptName="use_speed_parameter")) bool bSpeedParameter = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator", meta=(DisplayName="Use Cycle Offset Parameter", ScriptName="use_cycle_offset_parameter")) bool bCycleOffsetParameter = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator", meta=(DisplayName="Use Mirror Parameter", ScriptName="use_mirror_parameter")) bool bMirrorParameter = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator", meta=(DisplayName="Use Time Parameter", ScriptName="use_time_parameter")) bool bTimeParameter = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString SpeedParameter;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString CycleOffsetParameter;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString MirrorParameter;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString TimeParameter;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorObjectRef> Behaviours;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bFootIK = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorChild
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Object;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FVector2D Position = FVector2D::ZeroVector;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorMachineExit
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Machine;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorObjectRef> Transitions;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorMachine
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef DefaultState;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorChild> States;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorChild> Machines;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorObjectRef> AnyTransitions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorObjectRef> EntryTransitions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorMachineExit> MachineTransitions;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorObjectRef> Behaviours;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityBlendChild
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Motion;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Threshold = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FVector2D Position = FVector2D::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float TimeScale = 1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float CycleOffset = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bMirror = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString DirectParameter;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityBlendTree
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") ElilToonUnityBlendType Type = ElilToonUnityBlendType::Simple1D;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString ParameterX;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString ParameterY;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityBlendChild> Children;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bNormalizeDirect = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorMotionOverride
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Original;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Replacement;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorLayer
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Machine;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Mask;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float DefaultWeight = 1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bAdditive = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") int32 SyncedLayerIndex = INDEX_NONE;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bSyncedLayerTiming = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorMotionOverride> SyncedMotions;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") bool bIKPass = false;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorMaskTransform
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Path;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") float Weight = 1;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorMask
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<int32> HumanoidParts;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorMaskTransform> Transforms;
};

/** Parsed once per import. Not stored as an executable definition on generated controllers. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAnimatorDefinition
{
	GENERATED_BODY()
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef Source;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") FString Name;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef BaseController;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorMotionOverride> Overrides;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorParameter> Parameters;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorLayer> Layers;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorState> States;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorTransition> Transitions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorMachine> Machines;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonUnityBlendTree> Trees;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FlilToonAnimatorMask> Masks;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") TArray<FString> Unresolved;
};
