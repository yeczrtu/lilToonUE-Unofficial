#pragma once

#include "UnityImportReferenceTypes.h"
#include "UnityLocalTransformMapping.h"
#include "UnitySecondaryMotionTypes.h"

struct FUnityPrefabRendererData
{
	bool bRemoved = false;
	FUnityPackageFileEntry* Source = nullptr;
	FString Name;
	FString RendererPath;
	int64 UnityFileId = 0;
	int64 GameObjectFileId = 0;
	int64 TransformFileId = 0;
	FUnityObjectRefLite Mesh;
	/** Explicit skin Transform references, retained even after a ModelPrefab is unpacked. */
	TArray<FUnityObjectRefLite> Bones;
	FUnityObjectRefLite RootBone;
	TArray<FUnityObjectRefLite> Materials;
	/**
	 * Renderer state before the final alias-graph differential is applied. This
	 * preserves the established Prefab material baseline independently from the
	 * exact overrides stored below.
	 */
	TArray<FUnityObjectRefLite> BaselineMaterials;
	TArray<float> BaselineBlendShapeWeights;
	bool bHasBaselineRendererState = false;
	bool bBaselineActive = true;
	bool bBaselineRendererEnabled = true;
	/** True when m_Materials itself was serialized, including an empty list. */
	bool bHasSerializedMaterials = false;
	/** Material indices serialized or explicitly overridden for this renderer. */
	TSet<int32> SerializedMaterialIndices;
	/**
	 * Final values changed by resolved Prefab modifications. Combined-model
	 * consumers apply these as an exact differential overlay and leave the
	 * ordinary serialized m_Materials array untouched for baseline resolution.
	 */
	TMap<int32, FUnityObjectRefLite> EffectiveMaterialOverrides;
	/**
	 * Final elements created by Unity Array.size growth whose value was copied
	 * from an inherited renderer-material index. These are kept separate from
	 * explicit object-reference writes so a copied source-model material can be
	 * resolved from exact FBX provenance without inventing a GUID.
	 */
	TMap<int32, int32> EffectiveMaterialCopiedSourceIndices;
	/** Final m_Materials boundary written by resolved Prefab modifications. */
	bool bHasEffectiveMaterialArraySizeOverride = false;
	int32 EffectiveMaterialArraySizeOverride = 0;
	TArray<float> BlendShapeWeights;
	/** True when m_BlendShapeWeights itself was serialized, including an empty list. */
	bool bHasSerializedBlendShapeWeights = false;
	FUnityObjectRefLite CorrespondingSourceObject;
	/** Unique leaf object resolved by the alias graph after all prefab levels. */
	FUnityObjectRefLite CanonicalSourceObject;
	/**
	 * Stable nested-instance identity, ordered from the innermost placement to
	 * the outermost one. Every renderer section from the same placed prefab
	 * instance shares this value; different placements of the same source do not.
	 */
	FString PrefabInstanceIdentity;
	/** Source-prefab root Transform identity and default local TRS used when an outer PrefabInstance replaces it. */
	int64 PrefabRootTransformFileId = 0;
	TArray<FString> PrefabRootTransformTargetKeys;
	bool bHasPrefabRootDefaultTransform = false;
	FVector PrefabRootDefaultPosition = FVector::ZeroVector;
	FVector4 PrefabRootDefaultRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector PrefabRootDefaultScale = FVector::OneVector;
	/** Model GUID referenced by the hierarchy-root Unity Animator.m_Avatar in this prefab. */
	FString AnimatorAvatarGuid;
	/** Unity component fileID of that Animator, used to distinguish root and nested m_Avatar overrides. */
	int64 RootAnimatorComponentFileId = 0;
	/** Composite object identities for that Animator across a prefab-variant chain. */
	TArray<FString> RootAnimatorTargetKeys;
	bool bActive = true;
	bool bRendererEnabled = true;
	/** The final alias graph resolved this Renderer and its complete active hierarchy. */
	bool bHasResolvedFinalVisibility = false;
	bool bSkinned = false;
	bool bPrefabHasAvatarDescriptor = false;
	bool bSynthesizedFromModelPrefab = false;
	/** Serialized Renderer row inherited from an FBX ModelPrefab placement. */
	bool bModelPrefabRendererSection = false;
	bool bHasLocalTransform = false;
	FVector LocalPosition = FVector::ZeroVector;
	FVector4 LocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector LocalScale = FVector::OneVector;
	bool bHasPrefabTransform = false;
	FVector PrefabPosition = FVector::ZeroVector;
	FVector4 PrefabRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector PrefabScale = FVector::OneVector;
	/**
	 * Imported-model Transform at which this placed prefab is parented. Unity
	 * serializes an added child below an FBX bone as an ordinary Transform whose
	 * parent is a stripped source Transform. The stripped Transform has no local
	 * TRS in the prefab YAML, so PrefabAttachmentTransform remains relative to
	 * that source object and must be attached to the matching Unreal bone rather
	 * than flattened onto the actor root.
	 */
	FUnityObjectRefLite PrefabAttachmentSourceObject;
	/** Placement identity of the imported model component that owns the source object. */
	FString PrefabAttachmentInstanceIdentity;
	bool bHasPrefabAttachmentTransform = false;
	FVector PrefabAttachmentPosition = FVector::ZeroVector;
	FVector4 PrefabAttachmentRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector PrefabAttachmentScale = FVector::OneVector;
	int32 Score = 0;

	bool IsVisible() const
	{
		return bActive && bRendererEnabled;
	}
};

struct FUnityParticleCurveKey
{
	float Time = 0.0f;
	float Value = 0.0f;
};

struct FUnityParticleFloatCurve
{
	float Scalar = 0.0f;
	float MinScalar = 0.0f;
	int32 MinMaxState = -1;
	TArray<FUnityParticleCurveKey> MaxCurveKeys;
	TArray<FUnityParticleCurveKey> MinCurveKeys;

	float GetCurveMaxValue(const TArray<FUnityParticleCurveKey>& Keys, float DefaultValue) const
	{
		bool bHasValue = false;
		float Result = DefaultValue;
		for (const FUnityParticleCurveKey& Key : Keys)
		{
			Result = bHasValue ? FMath::Max(Result, Key.Value) : Key.Value;
			bHasValue = true;
		}
		return Result;
	}

	float GetMaxCurveValue(float DefaultValue) const
	{
		bool bHasValue = false;
		float Result = DefaultValue;
		for (const FUnityParticleCurveKey& Key : MaxCurveKeys)
		{
			Result = bHasValue ? FMath::Max(Result, Key.Value) : Key.Value;
			bHasValue = true;
		}
		for (const FUnityParticleCurveKey& Key : MinCurveKeys)
		{
			Result = bHasValue ? FMath::Max(Result, Key.Value) : Key.Value;
			bHasValue = true;
		}
		return Result;
	}

	float GetFirstCurveValue(const TArray<FUnityParticleCurveKey>& Keys, float DefaultValue) const
	{
		return Keys.Num() > 0 ? Keys[0].Value : DefaultValue;
	}

	float GetConstant(float DefaultValue) const
	{
		if (MinMaxState < 0)
		{
			return DefaultValue;
		}
		if (MinMaxState == 0)
		{
			return Scalar;
		}
		if (MinMaxState == 1)
		{
			return Scalar;
		}
		if (MinMaxState == 2)
		{
			const float MaxValue = GetFirstCurveValue(MaxCurveKeys, 1.0f) * Scalar;
			const float MinValue = GetFirstCurveValue(MinCurveKeys, 1.0f) * MinScalar;
			return (MaxValue + MinValue) * 0.5f;
		}
		if (MinMaxState == 3)
		{
			return (Scalar + MinScalar) * 0.5f;
		}
		if (MaxCurveKeys.Num() > 0)
		{
			return MaxCurveKeys[0].Value;
		}
		if (MinScalar != 0.0f)
		{
			return MinScalar;
		}
		return DefaultValue;
	}

	float GetMaximum(float DefaultValue) const
	{
		if (MinMaxState < 0)
		{
			return DefaultValue;
		}
		if (MinMaxState == 0)
		{
			return Scalar;
		}
		if (MinMaxState == 1)
		{
			return Scalar * GetMaxCurveValue(1.0f);
		}
		if (MinMaxState == 2)
		{
			const float MaxValue = Scalar * GetCurveMaxValue(MaxCurveKeys, 1.0f);
			const float MinValue = MinScalar * GetCurveMaxValue(MinCurveKeys, 1.0f);
			return FMath::Max(MaxValue, MinValue);
		}
		if (MinMaxState == 3)
		{
			return FMath::Max(Scalar, MinScalar);
		}
		return GetConstant(DefaultValue);
	}

	/**
	 * Per-particle value range at emission. Curve modes are sampled at their
	 * first key because Unity evaluates them at the system's normalized time.
	 */
	void GetStartRange(float DefaultValue, float& OutMin, float& OutMax) const
	{
		switch (MinMaxState)
		{
		case 0:
			OutMin = OutMax = Scalar;
			break;
		case 1:
			OutMin = OutMax = GetFirstCurveValue(MaxCurveKeys, 1.0f) * Scalar;
			break;
		case 2:
			OutMin = GetFirstCurveValue(MinCurveKeys, 1.0f) * MinScalar;
			OutMax = GetFirstCurveValue(MaxCurveKeys, 1.0f) * Scalar;
			break;
		case 3:
			OutMin = MinScalar;
			OutMax = Scalar;
			break;
		default:
			OutMin = OutMax = GetConstant(DefaultValue);
			break;
		}
		if (OutMin > OutMax)
		{
			Swap(OutMin, OutMax);
		}
	}
};

struct FUnityParticleGradientColorKey
{
	float Time = 0.0f;
	FLinearColor Color = FLinearColor::White;
};

struct FUnityParticleGradientAlphaKey
{
	float Time = 0.0f;
	float Alpha = 1.0f;
};

struct FUnityParticleGradient
{
	TArray<FUnityParticleGradientColorKey> ColorKeys;
	TArray<FUnityParticleGradientAlphaKey> AlphaKeys;
	/** Unity GradientMode.Fixed steps between keys instead of blending. */
	bool bFixed = false;

	bool IsValid() const
	{
		return ColorKeys.Num() > 0 || AlphaKeys.Num() > 0;
	}

	template <typename KeyType, typename ValueType>
	static ValueType EvaluateKeys(
		const TArray<KeyType>& Keys,
		float Time,
		bool bFixedKeys,
		ValueType DefaultValue,
		ValueType KeyType::* Member)
	{
		if (Keys.Num() == 0)
		{
			return DefaultValue;
		}
		if (Time <= Keys[0].Time)
		{
			return Keys[0].*Member;
		}
		for (int32 Index = 1; Index < Keys.Num(); ++Index)
		{
			const KeyType& Next = Keys[Index];
			if (Time <= Next.Time)
			{
				if (bFixedKeys)
				{
					return Next.*Member;
				}
				const KeyType& Previous = Keys[Index - 1];
				const float Span = Next.Time - Previous.Time;
				const float Alpha = Span > UE_SMALL_NUMBER ? (Time - Previous.Time) / Span : 1.0f;
				return FMath::Lerp(Previous.*Member, Next.*Member, Alpha);
			}
		}
		return Keys.Last().*Member;
	}

	FLinearColor Evaluate(float Time) const
	{
		FLinearColor Result = EvaluateKeys(
			ColorKeys,
			Time,
			bFixed,
			FLinearColor::White,
			&FUnityParticleGradientColorKey::Color);
		Result.A = EvaluateKeys(
			AlphaKeys,
			Time,
			bFixed,
			1.0f,
			&FUnityParticleGradientAlphaKey::Alpha);
		return Result;
	}

	/** Sorted union of the color and alpha key times, always including 0 and 1. */
	TArray<float> GetKeyTimes() const
	{
		TArray<float> Times = { 0.0f, 1.0f };
		for (const FUnityParticleGradientColorKey& Key : ColorKeys)
		{
			Times.AddUnique(FMath::Clamp(Key.Time, 0.0f, 1.0f));
		}
		for (const FUnityParticleGradientAlphaKey& Key : AlphaKeys)
		{
			Times.AddUnique(FMath::Clamp(Key.Time, 0.0f, 1.0f));
		}
		Times.Sort();
		return Times;
	}
};

struct FUnityParticleColorCurve
{
	/** Unity ParticleSystemGradientMode: Color, Gradient, TwoColors, TwoGradients, RandomColor. */
	int32 MinMaxState = -1;
	FLinearColor MaxColor = FLinearColor::White;
	FLinearColor MinColor = FLinearColor::White;
	FUnityParticleGradient MaxGradient;
	FUnityParticleGradient MinGradient;

	FLinearColor GetConstant(const FLinearColor& DefaultValue) const
	{
		if (MinMaxState < 0)
		{
			return DefaultValue;
		}
		if (MinMaxState == 2)
		{
			return FLinearColor(
				(MinColor.R + MaxColor.R) * 0.5f,
				(MinColor.G + MaxColor.G) * 0.5f,
				(MinColor.B + MaxColor.B) * 0.5f,
				(MinColor.A + MaxColor.A) * 0.5f);
		}
		if ((MinMaxState == 1 || MinMaxState == 3 || MinMaxState == 4) && MaxGradient.IsValid())
		{
			return MaxGradient.Evaluate(0.0f);
		}
		return MaxColor;
	}

	/** Per-particle color range at emission; gradient modes sample time 0. */
	void GetStartRange(const FLinearColor& DefaultValue, FLinearColor& OutMin, FLinearColor& OutMax) const
	{
		switch (MinMaxState)
		{
		case 2:
			OutMin = MinColor;
			OutMax = MaxColor;
			break;
		case 3:
			OutMin = MinGradient.IsValid() ? MinGradient.Evaluate(0.0f) : MinColor;
			OutMax = MaxGradient.IsValid() ? MaxGradient.Evaluate(0.0f) : MaxColor;
			break;
		case 4:
			OutMin = MaxGradient.IsValid() ? MaxGradient.Evaluate(0.0f) : MinColor;
			OutMax = MaxGradient.IsValid() ? MaxGradient.Evaluate(1.0f) : MaxColor;
			break;
		default:
			OutMin = OutMax = GetConstant(DefaultValue);
			break;
		}
	}

	/** Gradient sampled over particle lifetime by Color over Lifetime. */
	const FUnityParticleGradient* GetLifetimeGradient() const
	{
		if ((MinMaxState == 1 || MinMaxState == 3) && MaxGradient.IsValid())
		{
			return &MaxGradient;
		}
		return nullptr;
	}
};

struct FUnityParticleBurst
{
	float Time = 0.0f;
	FUnityParticleFloatCurve Count;
	int32 CycleCount = 1;
	float RepeatInterval = 0.01f;
	float Probability = 1.0f;
};

/**
 * One Transform the effective particle hierarchy passes through, nearest
 * first. After a ParentConstraint the chain continues at the constraint
 * source, because that source drives the particle at runtime.
 */
struct FUnityParticlePlacementAnchor
{
	FString Name;
	FString Path;
	FVector PrefabPosition = FVector::ZeroVector;
	FVector4 PrefabRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector PrefabScale = FVector::OneVector;
};

struct FUnityParticleVectorCurve
{
	FUnityParticleFloatCurve X;
	FUnityParticleFloatCurve Y;
	FUnityParticleFloatCurve Z;
};

struct FUnityParticleSystemData
{
	FUnityPackageFileEntry* Source = nullptr;
	FString Name;
	FString ParticlePath;
	int64 UnityFileId = 0;
	int64 RendererFileId = 0;
	int64 GameObjectFileId = 0;
	int64 TransformFileId = 0;
	FUnityObjectRefLite RendererMaterial;
	bool bActive = true;
	bool bRendererEnabled = true;
	bool bLooping = true;
	bool bPlayOnAwake = true;
	bool bPrewarm = false;
	float LengthInSeconds = 5.0f;
	float SimulationSpeed = 1.0f;
	/** Unity ParticleSystemScalingMode: Hierarchy, Local, Shape. */
	int32 ScalingMode = 0;
	/** Unity moveWithTransform (ParticleSystemSimulationSpace): Local, World, Custom. */
	int32 SimulationSpace = 0;
	int32 RenderMode = 0;
	/** Unity ParticleSystemRenderSpace: View, World, Local, Facing, Velocity. */
	int32 RenderAlignment = 0;
	int32 MaxParticles = 1000;
	FUnityParticleFloatCurve StartDelay;
	FUnityParticleFloatCurve StartLifetime;
	FUnityParticleFloatCurve StartSpeed;
	FUnityParticleFloatCurve StartSize;
	FUnityParticleFloatCurve StartSizeY;
	bool bStartSize3D = false;
	FUnityParticleFloatCurve StartRotation;
	FUnityParticleColorCurve StartColor;
	FUnityParticleFloatCurve GravityModifier;
	FUnityParticleFloatCurve EmissionRateOverTime;
	TArray<FUnityParticleBurst> Bursts;
	bool bShapeEnabled = false;
	int32 ShapeType = 0;
	float ShapeAngleDegrees = 0.0f;
	float ShapeRadius = 0.0f;
	float ShapeRandomDirectionAmount = 0.0f;
	float ShapeSphericalDirectionAmount = 0.0f;
	/** ShapeModule m_Position/m_Rotation (Euler degrees)/m_Scale, in particle-system local space. */
	FVector ShapePosition = FVector::ZeroVector;
	FVector ShapeRotationEuler = FVector::ZeroVector;
	FVector ShapeScale = FVector::OneVector;
	bool bColorOverLifetimeEnabled = false;
	FUnityParticleColorCurve ColorOverLifetime;
	bool bSizeOverLifetimeEnabled = false;
	bool bSizeOverLifetimeSeparateAxes = false;
	FUnityParticleFloatCurve SizeOverLifetime;
	FUnityParticleFloatCurve SizeOverLifetimeY;
	bool bRotationOverLifetimeEnabled = false;
	FUnityParticleVectorCurve RotationOverLifetime;
	bool bVelocityOverLifetimeEnabled = false;
	bool bVelocityOverLifetimeInWorldSpace = false;
	FUnityParticleVectorCurve VelocityOverLifetime;
	bool bForceOverLifetimeEnabled = false;
	bool bForceOverLifetimeInWorldSpace = false;
	FUnityParticleVectorCurve ForceOverLifetime;
	bool bTextureSheetAnimationEnabled = false;
	FUnityParticleFloatCurve TextureSheetFrameOverTime;
	FUnityParticleFloatCurve TextureSheetStartFrame;
	int32 TextureSheetTilesX = 1;
	int32 TextureSheetTilesY = 1;
	int32 TextureSheetAnimationType = 0;
	int32 TextureSheetCycles = 1;
	int32 TextureSheetRowMode = 0;
	int32 TextureSheetRowIndex = 0;
	bool bHasLocalTransform = false;
	FVector LocalPosition = FVector::ZeroVector;
	FVector4 LocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector LocalScale = FVector::OneVector;
	/**
	 * Prefab-root TRS after active ParentConstraints are applied. Scale is the
	 * particle's own hierarchy scale, which ParentConstraint never changes.
	 */
	bool bHasPrefabTransform = false;
	FVector PrefabPosition = FVector::ZeroVector;
	FVector4 PrefabRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector PrefabScale = FVector::OneVector;
	/** Ancestors of the effective hierarchy, nearest first, used to find a bone to follow. */
	TArray<FUnityParticlePlacementAnchor> PlacementAnchors;
	bool bPlacementUsesParentConstraint = false;
	/** A constraint used weights, axis masks or several sources that are only approximated. */
	bool bPlacementConstraintApproximated = false;
	/** Same meaning as the FUnityPrefabRendererData fields of the same name. */
	FUnityObjectRefLite PrefabAttachmentSourceObject;
	FString PrefabAttachmentInstanceIdentity;
	bool bHasPrefabAttachmentTransform = false;
	FVector PrefabAttachmentPosition = FVector::ZeroVector;
	FVector4 PrefabAttachmentRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector PrefabAttachmentScale = FVector::OneVector;
};

struct FUnityPrefabMaterialOverrideData
{
	FUnityObjectRefLite Target;
	int32 MaterialIndex = INDEX_NONE;
	FUnityObjectRefLite Material;
	int32 Order = 0;
};

struct FUnityPrefabActiveOverrideData
{
	FUnityObjectRefLite Target;
	bool bActive = true;
	int32 Order = 0;
};

struct FUnityPrefabRendererEnabledOverrideData
{
	FUnityObjectRefLite Target;
	bool bEnabled = true;
	int32 Order = 0;
};

struct FUnityPrefabBlendShapeOverrideData
{
	FUnityObjectRefLite Target;
	int32 BlendShapeIndex = INDEX_NONE;
	float Weight = 0.0f;
	int32 Order = 0;
};

struct FUnityPrefabAnimatorAvatarOverrideData
{
	FUnityObjectRefLite Target;
	FString AvatarGuid;
	int32 Order = 0;
};

struct FUnityPrefabAnimatorControllerOverrideData
{
	FUnityObjectRefLite Target;
	FUnityObjectRefLite Controller;
	int32 Order = 0;
};

enum class EUnityPrefabRendererArrayKind : uint8
{
	Materials,
	BlendShapeWeights
};

/** One serialized Renderer Array.size modification, retained in Unity order. */
struct FUnityPrefabRendererArraySizeOverrideData
{
	FUnityObjectRefLite Target;
	EUnityPrefabRendererArrayKind ArrayKind = EUnityPrefabRendererArrayKind::Materials;
	int32 ArraySize = 0;
	int32 Order = 0;
};

/** Object kinds whose local fileIDs can be addressed by Prefab modifications. */
enum class EUnityPrefabObjectKind : uint8
{
	Unknown,
	GameObject,
	Transform,
	Renderer,
	Animator,
	MonoBehaviour,
	MeshFilter,
	Light
};

struct FUnityAnimatorDescriptorSlot
{
	int32 Type = 0;
	bool bDefault = true;
	FUnityObjectRefLite Controller;
};

struct FUnityAnimatorDescriptorData
{
	bool bPresent = false;
	bool bCustomize = false;
	TArray<FUnityAnimatorDescriptorSlot> BaseLayers;
	TArray<FUnityAnimatorDescriptorSlot> SpecialLayers;
	TArray<FString> Unresolved;
};

struct FUnityAnimatorDescriptorOverride
{
	FUnityObjectRefLite Target;
	FString Property;
	int32 Value = 0;
	FUnityObjectRefLite Reference;
};

struct FUnityPrefabTransformOverrideData
{
	FUnityObjectRefLite Target;
	FVector LocalPosition = FVector::ZeroVector;
	FVector4 LocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector LocalScale = FVector::OneVector;
	/** Bit 0/1/2 are X/Y/Z; rotation additionally uses bit 3 for W. */
	uint8 LocalPositionMask = 0;
	uint8 LocalRotationMask = 0;
	uint8 LocalScaleMask = 0;

	bool HasAnyOverride() const
	{
		return LocalPositionMask != 0 || LocalRotationMask != 0 || LocalScaleMask != 0;
	}
};

/** One serialized Transform component modification, retained in Unity order. */
struct FUnityPrefabTransformComponentOverrideData
{
	FUnityObjectRefLite Target;
	/** 0=position, 1=rotation, 2=scale. */
	uint8 TransformGroup = 0;
	uint8 ComponentIndex = 0;
	float Value = 0.0f;
};

struct FUnityPrefabVariantData
{
	struct FLightOverride
	{
		FUnityObjectRefLite Target;
		FString Property;
		FString Value;
	};
	TArray<FLightOverride> LightOverrides;
	struct FReferenceOverride
	{
		FUnityObjectRefLite Target;
		FString Property;
		FUnityObjectRefLite Reference;
		int32 ArraySize = -1;
	};
	TArray<FReferenceOverride> ReferenceOverrides;
	TArray<FUnityObjectRefLite> RemovedObjects;
	FUnityPackageFileEntry* Source = nullptr;
	FString Name;
	FString SourcePrefabGuid;
	/** Locally serialized root Animator.m_Avatar; presence distinguishes an explicit clear. */
	FString AnimatorAvatarGuid;
	bool bHasLocalRootAnimatorAvatar = false;
	int64 LocalRootAnimatorComponentFileId = 0;
	int64 PrefabInstanceFileId = 0;
	/** Parent Transform serialized by this outer PrefabInstance modification. */
	FUnityObjectRefLite TransformParent;
	/**
	 * Unity PrefabInstance.m_AddedGameObjects maps an added local Transform to
	 * the corresponding source-model Transform that owns it. This is the
	 * authoritative parent link for GameObjects added below imported FBX bones.
	 */
	TMap<int64, FUnityObjectRefLite> AddedGameObjectParentSourcesByTransform;
	TMap<int64, FUnityPrefabTransformOverrideData> TransformOverridesByTarget;
	TMap<FString, FUnityPrefabTransformOverrideData> TransformOverridesByTargetKey;
	/** Resolved outer-parent transform, retained after ParseUnityPrefab's local hierarchy maps are released. */
	bool bHasResolvedTransformParent = false;
	FVector ResolvedTransformParentPosition = FVector::ZeroVector;
	FVector4 ResolvedTransformParentRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector ResolvedTransformParentScale = FVector::OneVector;
	/** Unserialized imported-model parent at which the resolved transform chain terminates. */
	FUnityObjectRefLite ResolvedTransformParentSourceObject;
	/** Placement identity of the imported model parent. */
	FString ResolvedTransformParentInstanceIdentity;
	/** Root Transform of the resulting outer prefab, when it can be identified locally. */
	int64 OuterRootTransformFileId = 0;
	FUnityObjectRefLite OuterRootCorrespondingSourceObject;
	bool bHasOuterRootDefaultTransform = false;
	FVector OuterRootDefaultPosition = FVector::ZeroVector;
	FVector4 OuterRootDefaultRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector OuterRootDefaultScale = FVector::OneVector;
	TArray<FUnityPrefabMaterialOverrideData> OrderedMaterialOverrides;
	TArray<FUnityPrefabActiveOverrideData> OrderedActiveOverrides;
	TArray<FUnityPrefabRendererEnabledOverrideData> OrderedRendererEnabledOverrides;
	TArray<FUnityPrefabBlendShapeOverrideData> OrderedBlendShapeOverrides;
	TArray<FUnityPrefabRendererArraySizeOverrideData> OrderedRendererArraySizeOverrides;
	TArray<FUnityPrefabAnimatorAvatarOverrideData> OrderedAnimatorAvatarOverrides;
	TArray<FUnityPrefabAnimatorControllerOverrideData> OrderedAnimatorControllerOverrides;
	TArray<TPair<FUnityObjectRefLite, bool>> OrderedAnimatorRootMotionOverrides;
	TArray<FUnityAnimatorDescriptorOverride> OrderedAnimatorDescriptorOverrides;
	/** Secondary motion field modifications in Unity order; targets are resolved at composition. */
	TArray<FUnitySecondaryMotionOverride> SecondaryMotionOverrides;
	TArray<TPair<FUnityObjectRefLite, FString>> OrderedNameOverrides;
	TArray<FUnityPrefabTransformComponentOverrideData> OrderedTransformOverrides;
};

/**
 * One Unity object identity in an asset namespace, resolved to the leaf object
 * from which it was inherited. The same record is used for serialized stripped
 * objects and for deterministic forward-composed aliases.
 */
struct FUnityPrefabObjectAliasData
{
	/** Present serialized Light fields, composed before numeric validation at Scene creation. */
	TMap<FString, FString> LightProperties;
	bool bRemoved = false;
	bool bHasMeshReference = false;
	FUnityObjectRefLite MeshReference;
	/**
	 * A ModelPrefab node Renderer whose m_Mesh no longer names the node's own
	 * mesh (None or another mesh). The node's own geometry is then not drawn.
	 */
	bool bSourceMeshReplaced = false;
	bool bHasBoneReferences = false;
	TArray<FUnityObjectRefLite> BoneReferences;
	bool bHasRootBoneReference = false;
	FUnityObjectRefLite RootBoneReference;
	FString AssetGuid;
	int64 LocalFileId = 0;
	FString CanonicalGuid;
	int64 CanonicalFileId = 0;
	EUnityPrefabObjectKind Kind = EUnityPrefabObjectKind::Unknown;
	FUnityObjectRefLite CorrespondingSourceObject;
	/** Canonical owning GameObject and parent GameObject; used for exact active hierarchy evaluation. */
	FUnityObjectRefLite CanonicalGameObject;
	FUnityObjectRefLite CanonicalParentGameObject;
	/**
	 * True when the canonical GameObject's parent relationship is known. An
	 * invalid CanonicalParentGameObject then means a proven hierarchy root;
	 * false means that the parent could not be recovered and must not be guessed.
	 */
	bool bCanonicalParentResolved = false;
	/** Placement identity of CanonicalParentGameObject; it may be shorter across a nested Prefab boundary. */
	FString CanonicalParentPrefabInstanceIdentity;
	/** Parse-only local Transform parent, resolved before the asset inventory is released. */
	int64 SerializedParentTransformFileId = 0;
	/** Distinguishes an explicitly serialized root (m_Father fileID 0) from an omitted m_Father. */
	bool bHasSerializedParentTransform = false;
	/**
	 * Current-asset parent Transform used when its owning GameObject is not
	 * serialized locally (for example a stripped inherited parent). Resolved only
	 * after local objects and every sibling Prefab placement have entered the
	 * alias graph.
	 */
	int64 PlacementParentTransformFileId = 0;
	int64 PrefabInstanceFileId = 0;
	FString PrefabInstanceIdentity;
	FString Name;
	FString Path;
	/** Effective GameObject hierarchy, separate from immutable model identity paths. */
	FString HierarchyPath;
	bool bHasHierarchyPath = false;
	TArray<FString> TargetKeys;
	bool bExplicitSerializedMapping = false;
	bool bAmbiguous = false;

	// Effective object state, composed from the model outwards in Unity order.
	bool bActive = true;
	bool bHasActiveOverride = false;
	/** True only for m_IsActive written by a Prefab modification, not ordinary source serialization. */
	bool bHasPrefabActiveOverride = false;
	/** Final activeInHierarchy result for CanonicalGameObject in this exact placement. */
	bool bHasResolvedHierarchyActive = false;
	bool bHierarchyActive = true;
	/** True when any GameObject in the resolved parent chain was changed by a Prefab modification. */
	bool bHierarchyHasPrefabActiveOverride = false;
	bool bRendererEnabled = true;
	bool bHasRendererEnabledOverride = false;
	/** True only for m_Enabled written by a Prefab modification, not ordinary source serialization. */
	bool bHasPrefabRendererEnabledOverride = false;
	TMap<int32, FUnityObjectRefLite> MaterialOverrides;
	/** Array.size-grown element -> inherited material index copied by Unity. */
	TMap<int32, int32> MaterialCopiedSourceIndices;
	TMap<int32, float> BlendShapeOverrides;
	/** Dense canonical Renderer array lengths used as the first resize baseline. */
	bool bHasKnownMaterialArrayBaselineSize = false;
	int32 KnownMaterialArrayBaselineSize = 0;
	bool bHasKnownBlendShapeArrayBaselineSize = false;
	int32 KnownBlendShapeArrayBaselineSize = 0;
	/** Final dense-array boundaries after ordered inner-to-outer composition. */
	bool bHasMaterialArraySizeOverride = false;
	int32 MaterialArraySizeOverride = 0;
	bool bHasBlendShapeArraySizeOverride = false;
	int32 BlendShapeArraySizeOverride = 0;
	bool bHasSourceLocalTransform = false;
	FVector SourceLocalPosition = FVector::ZeroVector;
	FVector4 SourceLocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector SourceLocalScale = FVector::OneVector;
	FUnityToUnrealLocalTransformMapping SourceToUnrealLocalMapping;
	/** Canonical joint identity in the translated UE 5.8 scene graph. */
	FString ImportedJointUid;
	/** Final local TRS after serialized state and Prefab modifications are composed. */
	FUnityPrefabTransformOverrideData TransformOverride;
	/** Components whose final value comes from PrefabInstance.m_Modification. */
	uint8 PrefabModifiedLocalPositionMask = 0;
	uint8 PrefabModifiedLocalRotationMask = 0;
	uint8 PrefabModifiedLocalScaleMask = 0;

	bool HasPrefabTransformModification() const
	{
		return PrefabModifiedLocalPositionMask != 0 ||
			PrefabModifiedLocalRotationMask != 0 ||
			PrefabModifiedLocalScaleMask != 0;
	}
	FString AnimatorAvatarGuid;
	bool bHasAnimatorAvatarOverride = false;
	FUnityObjectRefLite AnimatorController;
	bool bHasAnimatorControllerOverride = false;
	bool bAnimatorApplyRootMotion = true;
	bool bHasAnimatorRootMotionOverride = false;
	FUnityAnimatorDescriptorData AnimatorDescriptor;
	FUnitySecondaryMotionComponentData SecondaryMotion;
};

struct FUnityPrefabGameObjectData
{
	FString Name;
	bool bActive = true;
};

struct FUnityPrefabTransformData
{
	int64 UnityFileId = 0;
	FUnityObjectRefLite GameObject;
	FUnityObjectRefLite Father;
	FUnityObjectRefLite CorrespondingSourceObject;
	int64 PrefabInstanceFileId = 0;
	FVector LocalPosition = FVector::ZeroVector;
	FVector4 LocalRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	FVector LocalScale = FVector::OneVector;
};

struct FUnityPrefabMeshFilterData
{
	FUnityObjectRefLite GameObject;
	FUnityObjectRefLite Mesh;
};
