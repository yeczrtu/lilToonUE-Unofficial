#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "lilToonUnityAnimatorTypes.h"
#include "lilToonUnityGraphNodes.h"
#include "lilToonUnityAnimationImportData.generated.h"

/** Source provenance on a standard AnimSequence; never a playback implementation. */
UCLASS()
class LILTOONRUNTIME_API UlilToonUnityAnimationImportData : public UAssetUserData
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category="Unity Import") FString SourceGuid;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") int64 SourceFileId = 0;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") FString SourcePath;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") float SourceStartTime = 0;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") float SourceDuration = 0;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") bool bConstantPose = false;
	/** Source clip playback settings. Loop Pose, Cycle Offset and Mirror are baked into this sequence as Unity plays them. */
	UPROPERTY(VisibleAnywhere, Category="Unity Import") bool bSourceLoopPose = false;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") float SourceCycleOffset = 0;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") bool bSourceMirror = false;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") bool bSourceHasAdditiveReferencePose = false;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") FString SourceAdditiveReferenceGuid;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") int64 SourceAdditiveReferenceFileId = 0;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") float SourceAdditiveReferenceTime = 0;
	/** Additive layer variant: bone tracks are the Skeleton reference pose composed with the Unity additive delta. */
	UPROPERTY(VisibleAnywhere, Category="Unity Import") bool bAdditiveLayerVariant = false;
	/** State Mirror variant: the clip played with the opposite Mirror, as a mirrored Unity AnimatorState plays it. */
	UPROPERTY(VisibleAnywhere, Category="Unity Import") bool bStateMirrorVariant = false;
	/** Authored TRS groups: translation=1, rotation=2, scale=4. */
	UPROPERTY(VisibleAnywhere, Category="Unity Import") TMap<FName, uint8> BoneChannels;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") TArray<FName> MorphCurves;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") TArray<FString> Bindings;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") TArray<FString> ConversionNotes;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") FlilToonUnityWriteProfile WriteProfile;
	virtual bool IsEditorOnly() const override { return true; }
};

/** Original tree and unresolved samples on a standard editable BlendSpace. */
UCLASS()
class LILTOONRUNTIME_API UlilToonUnityBlendSpaceImportData : public UAssetUserData
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category="Unity Import") FlilToonUnityBlendTree SourceTree;
	UPROPERTY(VisibleAnywhere, Category="Unity Import") TArray<FString> ConversionNotes;
	virtual bool IsEditorOnly() const override { return true; }
};

#if WITH_EDITOR
class UAnimSequence;
/** Attaches provenance during construction, before UE eagerly selects its data model. */
LILTOONRUNTIME_API UAnimSequence* CreateLilToonUnityAnimationSequence(UObject* Outer, FName Name, EObjectFlags Flags);
#endif
