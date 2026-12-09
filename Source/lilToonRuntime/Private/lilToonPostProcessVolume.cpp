#include "lilToonPostProcessVolume.h"

#include "Components/BrushComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "lilToonRendererSettings.h"

namespace
{
float SanitizelilToonPostProcessOffsetEV(const float Value)
{
	return FMath::IsFinite(Value)
		? FMath::Clamp(Value, lilToon::PostProcess::MinReferenceIlluminanceOffsetEV, lilToon::PostProcess::MaxReferenceIlluminanceOffsetEV)
		: 0.0f;
}

float SanitizelilToonPostProcessFloat(const float Value, const float MinValue, const float MaxValue, const float Neutral)
{
	return FMath::IsFinite(Value) ? FMath::Clamp(Value, MinValue, MaxValue) : Neutral;
}

FLinearColor SanitizelilToonColorFilter(const FLinearColor& Value)
{
	const auto Channel = [](const float C)
	{
		return SanitizelilToonPostProcessFloat(C, 0.0f, lilToon::PostProcess::MaxColorGradingFilter, 1.0f);
	};
	return FLinearColor(Channel(Value.R), Channel(Value.G), Channel(Value.B), 1.0f);
}

// Like FPostProcessSettings, a full-weight volume replaces the value and a partial one interpolates toward it.
template <typename T>
void BlendlilToonPostProcessValue(T& Dest, const T& Value, const float Alpha)
{
	Dest = Alpha >= 1.0f ? Value : FMath::Lerp(Dest, Value, Alpha);
}

FVector2f SanitizelilToonParaPoint(const FVector2D& Value, const FVector2f& Neutral)
{
	using namespace lilToon::PostProcess;
	return FVector2f(
		SanitizelilToonPostProcessFloat(static_cast<float>(Value.X), MinParaPoint, MaxParaPoint, Neutral.X),
		SanitizelilToonPostProcessFloat(static_cast<float>(Value.Y), MinParaPoint, MaxParaPoint, Neutral.Y));
}

// The blend formulas are linear in the opacity and in the color premultiplied by it, so interpolating these keeps
// partial opacities and partial volume weights free of the neutral color.
FLinearColor PremultiplylilToonParaColor(const FLinearColor& Value)
{
	using namespace lilToon::PostProcess;
	const float Opacity = SanitizelilToonPostProcessFloat(Value.A, 0.0f, 1.0f, 0.0f);
	const auto Channel = [Opacity](const float C)
	{
		return SanitizelilToonPostProcessFloat(C, 0.0f, MaxParaColor, 0.0f) * Opacity;
	};
	return FLinearColor(Channel(Value.R), Channel(Value.G), Channel(Value.B), Opacity);
}

FLinearColor SanitizelilToonGlowTint(const FLinearColor& Value)
{
	const auto Channel = [](const float C)
	{
		return SanitizelilToonPostProcessFloat(C, 0.0f, lilToon::PostProcess::MaxGlowTint, 1.0f);
	};
	return FLinearColor(Channel(Value.R), Channel(Value.G), Channel(Value.B), 1.0f);
}

FLinearColor SanitizelilToonAmbientOcclusionColor(const FLinearColor& Value)
{
	const auto Channel = [](const float C)
	{
		return SanitizelilToonPostProcessFloat(C, 0.0f, 1.0f, 0.0f);
	};
	return FLinearColor(Channel(Value.R), Channel(Value.G), Channel(Value.B), 1.0f);
}

void BlendlilToonPara(FlilToonParaViewData& Dest, const FlilToonParaSettings& Para, const float Alpha)
{
	// Like FPostProcessSettings' enums, an overridden choice replaces the value at any weight.
	if (Para.bOverride_Shape)
	{
		Dest.Shape = Para.Shape;
	}
	if (Para.bOverride_Space)
	{
		Dest.Space = Para.Space;
	}
	if (Para.bOverride_BlendMode)
	{
		Dest.BlendMode = Para.BlendMode;
	}
	const FlilToonParaViewData Neutral;
	if (Para.bOverride_StartPoint)
	{
		BlendlilToonPostProcessValue(Dest.StartPoint, SanitizelilToonParaPoint(Para.StartPoint, Neutral.StartPoint), Alpha);
	}
	if (Para.bOverride_EndPoint)
	{
		BlendlilToonPostProcessValue(Dest.EndPoint, SanitizelilToonParaPoint(Para.EndPoint, Neutral.EndPoint), Alpha);
	}
	if (Para.bOverride_StartColor)
	{
		BlendlilToonPostProcessValue(Dest.StartColor, PremultiplylilToonParaColor(Para.StartColor), Alpha);
	}
	if (Para.bOverride_EndColor)
	{
		BlendlilToonPostProcessValue(Dest.EndColor, PremultiplylilToonParaColor(Para.EndColor), Alpha);
	}
}
}

AlilToonPostProcessVolume::AlilToonPostProcessVolume(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Priority = 0.0f;
	BlendWeight = 1.0f;
	BlendRadius = 100.0f;
	bUnbound = false;
	bEnabled = true;
#if WITH_EDITORONLY_DATA
	EffectiveReferenceIlluminanceLux = 0.0f;
#endif

	// The world asks whether the view location lies inside the brush, which needs the
	// brush's physics shape even though nothing collides with it. The volume may move.
	UBrushComponent* VolumeBrush = GetBrushComponent();
	VolumeBrush->Mobility = EComponentMobility::Movable;
	VolumeBrush->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	VolumeBrush->bAlwaysCreatePhysicsState = true;

	// No engine setting is overridden here (every bOverride_ flag of FPostProcessSettings
	// starts false). The world's volume blending only hands the computed weight to this
	// volume, which blends the lilToon settings in OverrideBlendableSettings.
	BlendableOnlySettings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, this));
}

float AlilToonPostProcessVolume::GetEffectiveReferenceIlluminanceLux() const
{
	const UlilToonRendererSettings* ProjectSettings = GetDefault<UlilToonRendererSettings>();
	const float ReferenceLux = ProjectSettings && FMath::IsFinite(ProjectSettings->ReferenceIlluminanceLux) && ProjectSettings->ReferenceIlluminanceLux > 0.0f
		? FMath::Max(ProjectSettings->ReferenceIlluminanceLux, 0.0001f) : 3.14f;
	const float Offset = Settings.bOverride_ReferenceIlluminanceOffset
		? SanitizelilToonPostProcessOffsetEV(Settings.ReferenceIlluminanceOffset) : 0.0f;
	return ReferenceLux * FMath::Exp2(Offset);
}

FlilToonPostProcessViewData AlilToonPostProcessVolume::GetViewData(const FSceneView& View)
{
	// IterateBlendables only reads the view's copy. GetSingleFinalDataConst would write a shared static.
	FBlendableEntry* Iterator = nullptr;
	const FlilToonPostProcessViewData* Data =
		View.FinalPostProcessSettings.BlendableManager.IterateBlendables<FlilToonPostProcessViewData>(Iterator);
	return Data ? *Data : FlilToonPostProcessViewData();
}

bool AlilToonPostProcessVolume::EncompassesPoint(FVector Point, float SphereRadius, float* OutDistanceToPoint)
{
	return AVolume::EncompassesPoint(Point, SphereRadius, OutDistanceToPoint);
}

FPostProcessVolumeProperties AlilToonPostProcessVolume::GetProperties() const
{
	FPostProcessVolumeProperties Properties;
	Properties.Settings = &BlendableOnlySettings;
	Properties.Priority = Priority;
	Properties.BlendWeight = BlendWeight;
	Properties.BlendRadius = BlendRadius;
	Properties.bIsEnabled = IsVolumeEnabled();
	Properties.bIsUnbound = bUnbound != 0;
	// Equal-priority volumes are ordered by size, so an unbound volume counts as the largest.
	Properties.Size = Properties.bIsUnbound
		? TNumericLimits<double>::Max()
		: GetBounds().GetBox().GetVolume();
	Properties.VolumeGuid = VolumeGuid;
	return Properties;
}

void AlilToonPostProcessVolume::OverrideBlendableSettings(FSceneView& View, float Weight) const
{
	// Volumes arrive in ascending priority. Like FPostProcessSettings, only overridden settings blend, so
	// overlapping volumes can each change different settings. The base value pushed by GetSingleFinalData
	// is the project default (0 EV).
	FlilToonPostProcessViewData& Dest = View.FinalPostProcessSettings.BlendableManager.GetSingleFinalData<FlilToonPostProcessViewData>();
	const float Alpha = FMath::Clamp(Weight, 0.0f, 1.0f);
	if (Settings.bOverride_ReferenceIlluminanceOffset)
	{
		// Blending in EV interpolates the reference illuminance geometrically.
		const float Offset = SanitizelilToonPostProcessOffsetEV(Settings.ReferenceIlluminanceOffset);
		Dest.ReferenceIlluminanceOffsetEV = Alpha >= 1.0f ? Offset : FMath::Lerp(Dest.ReferenceIlluminanceOffsetEV, Offset, Alpha);
	}
	using namespace lilToon::PostProcess;
	if (Settings.bOverride_PostExposure)
	{
		BlendlilToonPostProcessValue(Dest.ColorGradingPostExposureEV,
			SanitizelilToonPostProcessFloat(Settings.PostExposure, MinColorGradingPostExposureEV, MaxColorGradingPostExposureEV, 0.0f), Alpha);
	}
	if (Settings.bOverride_Contrast)
	{
		BlendlilToonPostProcessValue(Dest.ColorGradingContrast,
			SanitizelilToonPostProcessFloat(Settings.Contrast, MinColorGradingContrast, MaxColorGradingContrast, 1.0f), Alpha);
	}
	if (Settings.bOverride_ColorFilter)
	{
		BlendlilToonPostProcessValue(Dest.ColorGradingFilter, SanitizelilToonColorFilter(Settings.ColorFilter), Alpha);
	}
	if (Settings.bOverride_HueShift)
	{
		BlendlilToonPostProcessValue(Dest.ColorGradingHueShiftDegrees,
			SanitizelilToonPostProcessFloat(Settings.HueShift, -180.0f, 180.0f, 0.0f), Alpha);
	}
	if (Settings.bOverride_Saturation)
	{
		BlendlilToonPostProcessValue(Dest.ColorGradingSaturation,
			SanitizelilToonPostProcessFloat(Settings.Saturation, 0.0f, MaxColorGradingSaturation, 1.0f), Alpha);
	}
	BlendlilToonPara(Dest.Para[0], Settings.Para1, Alpha);
	BlendlilToonPara(Dest.Para[1], Settings.Para2, Alpha);
	const FlilToonPostProcessViewData Neutral;
	if (Settings.bOverride_GlowIntensity)
	{
		BlendlilToonPostProcessValue(Dest.GlowIntensity,
			SanitizelilToonPostProcessFloat(Settings.GlowIntensity, 0.0f, MaxGlowIntensity, 0.0f), Alpha);
	}
	if (Settings.bOverride_GlowThreshold)
	{
		BlendlilToonPostProcessValue(Dest.GlowThreshold,
			SanitizelilToonPostProcessFloat(Settings.GlowThreshold, 0.0f, MaxGlowThreshold, Neutral.GlowThreshold), Alpha);
	}
	if (Settings.bOverride_GlowSize)
	{
		BlendlilToonPostProcessValue(Dest.GlowSize,
			SanitizelilToonPostProcessFloat(Settings.GlowSize, MinGlowSize, MaxGlowSize, Neutral.GlowSize), Alpha);
	}
	if (Settings.bOverride_GlowCoreTint)
	{
		BlendlilToonPostProcessValue(Dest.GlowCoreTint, SanitizelilToonGlowTint(Settings.GlowCoreTint), Alpha);
	}
	if (Settings.bOverride_GlowHaloTint)
	{
		BlendlilToonPostProcessValue(Dest.GlowHaloTint, SanitizelilToonGlowTint(Settings.GlowHaloTint), Alpha);
	}
	if (Settings.bOverride_LightWrapIntensity)
	{
		BlendlilToonPostProcessValue(Dest.LightWrapIntensity,
			SanitizelilToonPostProcessFloat(Settings.LightWrapIntensity, 0.0f, MaxLightWrapIntensity, 0.0f), Alpha);
	}
	if (Settings.bOverride_LightWrapSize)
	{
		BlendlilToonPostProcessValue(Dest.LightWrapSize,
			SanitizelilToonPostProcessFloat(Settings.LightWrapSize, MinBackgroundBlurSize, MaxBackgroundBlurSize, Neutral.LightWrapSize), Alpha);
	}
	if (Settings.bOverride_ColorCastAmount)
	{
		BlendlilToonPostProcessValue(Dest.ColorCastAmount,
			SanitizelilToonPostProcessFloat(Settings.ColorCastAmount, 0.0f, 1.0f, 0.0f), Alpha);
	}
	if (Settings.bOverride_ColorCastSize)
	{
		BlendlilToonPostProcessValue(Dest.ColorCastSize,
			SanitizelilToonPostProcessFloat(Settings.ColorCastSize, MinBackgroundBlurSize, MaxBackgroundBlurSize, Neutral.ColorCastSize), Alpha);
	}
	if (Settings.bOverride_DiffusionIntensity)
	{
		BlendlilToonPostProcessValue(Dest.DiffusionIntensity,
			SanitizelilToonPostProcessFloat(Settings.DiffusionIntensity, 0.0f, 1.0f, 0.0f), Alpha);
	}
	if (Settings.bOverride_DiffusionSize)
	{
		BlendlilToonPostProcessValue(Dest.DiffusionSize,
			SanitizelilToonPostProcessFloat(Settings.DiffusionSize, MinBackgroundBlurSize, MaxBackgroundBlurSize, Neutral.DiffusionSize), Alpha);
	}
	if (Settings.bOverride_DiffusionBlendMode)
	{
		// Like FPostProcessSettings' enums, an overridden choice replaces the value at any weight.
		Dest.DiffusionBlendMode = Settings.DiffusionBlendMode;
	}
	if (Settings.bOverride_DiffusionSpill)
	{
		BlendlilToonPostProcessValue(Dest.DiffusionSpill,
			SanitizelilToonPostProcessFloat(Settings.DiffusionSpill, 0.0f, 1.0f, Neutral.DiffusionSpill), Alpha);
	}
	if (Settings.bOverride_BokehCameraScale)
	{
		BlendlilToonPostProcessValue(Dest.BokehCameraScale,
			SanitizelilToonPostProcessFloat(Settings.BokehCameraScale, 0.0f, MaxBokehCameraScale, 0.0f), Alpha);
	}
	if (Settings.bOverride_BokehUniformSize)
	{
		BlendlilToonPostProcessValue(Dest.BokehUniformSize,
			SanitizelilToonPostProcessFloat(Settings.BokehUniformSize, 0.0f, MaxBokehUniformSize, 0.0f), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionIntensity)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionIntensity,
			SanitizelilToonPostProcessFloat(Settings.AmbientOcclusionIntensity, 0.0f, MaxAmbientOcclusionIntensity, 0.0f), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionRadius)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionRadius,
			SanitizelilToonPostProcessFloat(Settings.AmbientOcclusionRadius, MinAmbientOcclusionRadius, MaxAmbientOcclusionRadius, Neutral.AmbientOcclusionRadius), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionThickness)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionThickness,
			SanitizelilToonPostProcessFloat(Settings.AmbientOcclusionThickness, MinAmbientOcclusionThickness, MaxAmbientOcclusionThickness, Neutral.AmbientOcclusionThickness), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionColor)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionColor, SanitizelilToonAmbientOcclusionColor(Settings.AmbientOcclusionColor), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionBounce)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionBounce,
			SanitizelilToonPostProcessFloat(Settings.AmbientOcclusionBounce, 0.0f, 1.0f, Neutral.AmbientOcclusionBounce), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionThreshold)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionThreshold,
			SanitizelilToonPostProcessFloat(Settings.AmbientOcclusionThreshold, 0.0f, 1.0f, Neutral.AmbientOcclusionThreshold), Alpha);
	}
	if (Settings.bOverride_AmbientOcclusionSoftness)
	{
		BlendlilToonPostProcessValue(Dest.AmbientOcclusionSoftness,
			SanitizelilToonPostProcessFloat(Settings.AmbientOcclusionSoftness, MinAmbientOcclusionSoftness, 1.0f, Neutral.AmbientOcclusionSoftness), Alpha);
	}
	if (Settings.bOverride_CavityValley)
	{
		BlendlilToonPostProcessValue(Dest.CavityValley,
			SanitizelilToonPostProcessFloat(Settings.CavityValley, 0.0f, MaxAmbientOcclusionCavity, Neutral.CavityValley), Alpha);
	}
	if (Settings.bOverride_CavityRidge)
	{
		BlendlilToonPostProcessValue(Dest.CavityRidge,
			SanitizelilToonPostProcessFloat(Settings.CavityRidge, 0.0f, MaxAmbientOcclusionCavity, Neutral.CavityRidge), Alpha);
	}
}

bool AlilToonPostProcessVolume::IsVolumeEnabled() const
{
	if (!bEnabled)
	{
		return false;
	}
#if WITH_EDITOR
	// A volume brush is never visible in game, so in game and PIE worlds an enabled volume
	// always applies. In an editor viewport it follows the editor's visibility toggle.
	const UWorld* World = GetWorld();
	if (World && World->UsesGameHiddenFlags())
	{
		return true;
	}
	return GIsEditor && !IsHiddenEd();
#else
	return true;
#endif
}

void AlilToonPostProcessVolume::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	// The world keeps its volumes sorted; joining the list here makes this volume
	// affect the views of this world.
	UWorld* World = GetWorld();
	if (World)
	{
		World->AddPostProcessVolume(this);
	}
#if WITH_EDITOR
	// The world sorted this volume by its size when it joined the list. Editor moves
	// and resizes, including ones made by editor tools, announce themselves through
	// the actor-moved notification. Game worlds keep the order the volumes were added in.
	if (GEngine && World && World->WorldType == EWorldType::Editor && !EditorActorMovedHandle.IsValid())
	{
		EditorActorMovedHandle = GEngine->OnActorMoved().AddUObject(
			this,
			&AlilToonPostProcessVolume::HandleEditorActorMoved);
	}
#endif
}

void AlilToonPostProcessVolume::PostUnregisterAllComponents()
{
#if WITH_EDITOR
	if (EditorActorMovedHandle.IsValid())
	{
		if (GEngine)
		{
			GEngine->OnActorMoved().Remove(EditorActorMovedHandle);
		}
		EditorActorMovedHandle.Reset();
	}
#endif
	Super::PostUnregisterAllComponents();
	// Leave the world's list again. The world is already gone during the exit purge.
	if (UWorld* World = GetWorld())
	{
		World->RemovePostProcessVolume(this);
	}
}

#if WITH_EDITOR
void AlilToonPostProcessVolume::HandleEditorActorMoved(AActor* const MovedActor)
{
	if (MovedActor != this)
	{
		return;
	}
	// Join again so the order follows the new bounds; a volume that is not in the list
	// stays out of it.
	UWorld* World = GetWorld();
	if (World && World->WorldType == EWorldType::Editor && World->RemovePostProcessVolume(this))
	{
		World->AddPostProcessVolume(this);
	}
}
#endif

void AlilToonPostProcessVolume::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	UpdateEffectiveReferenceIlluminanceDisplay();
}

void AlilToonPostProcessVolume::PostInitProperties()
{
	Super::PostInitProperties();
#if WITH_EDITOR
	// A stable identity breaks ties between otherwise equal volumes the same way on
	// every load, so it is derived from the actor's path rather than generated randomly.
	if (!IsTemplate() && !VolumeGuid.IsValid())
	{
		VolumeGuid = FGuid::NewDeterministicGuid(GetPathName());
	}
#endif
}

void AlilToonPostProcessVolume::PostLoad()
{
	Super::PostLoad();
	UpdateEffectiveReferenceIlluminanceDisplay();
}

void AlilToonPostProcessVolume::UpdateEffectiveReferenceIlluminanceDisplay()
{
#if WITH_EDITORONLY_DATA
	EffectiveReferenceIlluminanceLux = GetEffectiveReferenceIlluminanceLux();
#endif
}

#if WITH_EDITOR
void AlilToonPostProcessVolume::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	// A volume that covers the whole world must stay loaded wherever the view is.
	if (PropertyName == GET_MEMBER_NAME_CHECKED(AlilToonPostProcessVolume, bUnbound) && bUnbound)
	{
		bIsSpatiallyLoaded = false;
	}
	UpdateEffectiveReferenceIlluminanceDisplay();
}

bool AlilToonPostProcessVolume::CanEditChange(const FProperty* InProperty) const
{
	if (InProperty)
	{
		const FName PropertyName = InProperty->GetFName();
		if (PropertyName == GET_MEMBER_NAME_CHECKED(AlilToonPostProcessVolume, bEnabled))
		{
			return true;
		}
		if (!bEnabled && (InProperty->GetOwnerClass() == AlilToonPostProcessVolume::StaticClass() ||
			InProperty->GetOwnerStruct() == FlilToonPostProcessSettings::StaticStruct() ||
			InProperty->GetOwnerStruct() == FlilToonParaSettings::StaticStruct()))
		{
			return false;
		}
		if (PropertyName == GET_MEMBER_NAME_CHECKED(AlilToonPostProcessVolume, BlendRadius) && bUnbound)
		{
			return false;
		}
	}
	return Super::CanEditChange(InProperty);
}
#endif
