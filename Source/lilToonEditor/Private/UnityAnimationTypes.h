#pragma once

#include "UnityImportReferenceTypes.h"
#include "lilToonUnityCurve.h"

using FUnityAnimationCurveKey = FlilToonUnityCurveKey;

struct FUnityAnimationMorphCurveData
{
	FString MorphName;
	FString Attribute;
	FString Path;
	int32 ClassId = 0;
	FUnityObjectRefLite Script;
	int32 PreInfinity = 2;
	int32 PostInfinity = 2;
	int32 RotationOrder = 4;
	TArray<FUnityAnimationCurveKey> Keys;
	bool bFromEditorCurve = false;
	bool bValid = true;
};

struct FUnityAnimationObjectKey
{
	float Time = 0.0f;
	FUnityObjectRefLite Value;
};

struct FUnityAnimationObjectCurveData
{
	FString Attribute;
	FString Path;
	int32 ClassId = 0;
	FUnityObjectRefLite Script;
	TArray<FUnityAnimationObjectKey> Keys;
	bool bValid = true;
};

struct FUnityAnimationTransformCurveData
{
	FString Path;
	/** Canonical Unity TRS component names; includes scalar editor-only bindings. */
	TMap<FString, FUnityAnimationMorphCurveData> ComponentCurves;
};

struct FUnityAnimationClipData
{
	FUnityPackageFileEntry* Source = nullptr;
	FString Name;
	int64 FileId = 0;
	int32 SerializedVersion = 0;
	float SampleRate = 60.0f;
	float StartTime = 0.0f;
	float LengthSeconds = 0.0f;
	/** Embedded FBX curves use metres; its immutable raw reference metadata uses source units. */
	double FbxSourceUnitsToMeters = 0;
	bool bLoopTime = false;
	bool bLoopBlend = false;
	bool bBakeRootRotation = true;
	bool bBakeRootPositionY = true;
	bool bBakeRootPositionXZ = true;
	bool bKeepOriginalOrientation = true;
	bool bKeepOriginalPositionY = true;
	bool bKeepOriginalPositionXZ = true;
	bool bHeightFromFeet = false;
	float OrientationOffsetY = 0.0f;
	float Level = 0.0f;
	/** Unity applies Cycle Offset and Loop Pose only with Loop Time, and Mirror only to Humanoid curves. */
	float CycleOffset = 0.0f;
	bool bMirror = false;
	bool bHasAdditiveReferencePose = false;
	/** Invalid when unset (Unity then uses the clip start); a same-file reference carries this file's GUID. */
	FUnityObjectRefLite AdditiveReferencePoseClip;
	float AdditiveReferencePoseTime = 0.0f;
	/** FBX: the take at the additive reference frame, as single-key curves. The frame may lie outside the clip interval. */
	TMap<FString, FUnityAnimationTransformCurveData> FbxAdditiveReferencePose;
	bool bHasEvents = false;
	bool bHasUnsupportedSerializedData = false;
	/** Compressed quaternion tangents need denser sampling into linear UE bone tracks. */
	bool bHasDecodedCompressedRotations = false;
	/** m_UseHighQualityCurve. When off, eligible runtime curves were replaced by Unity's dense samples. */
	bool bUseHighQualityCurve = true;
	int32 DenseCurveCount = 0;
	TArray<FString> ParseWarnings;
	TArray<FUnityAnimationMorphCurveData> MorphCurves;
	TMap<FString, FUnityAnimationMorphCurveData> HumanoidCurvesByAttribute;
	TMap<FString, FUnityAnimationTransformCurveData> TransformCurvesByPath;
	TArray<FUnityAnimationMorphCurveData> PropertyCurves;
	TArray<FUnityAnimationObjectCurveData> ObjectCurves;
	int32 SkippedCurveCount = 0;
};
