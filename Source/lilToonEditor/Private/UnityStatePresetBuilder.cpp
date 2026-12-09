#include "UnityStatePresetBuilder.h"
#include "UnityModelMaterialDefaults.h"
#include "UnityAnimationClipPlayback.h"

#include "UnityAnimationCurves.h"
#include "UnityAnimationSequenceBuilder.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityYamlPrimitives.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "UnityShaderConversion.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "lilToonUnityStatePreset.h"
#include "lilToonUnityController.h"
#include "lilToonUnityStateValue.h"
#include "lilToonMaterialInstance.h"
#include "UObject/Package.h"

namespace
{
UMaterialInterface* ResolveStateMaterial(const FlilToonUnityPackageImportContext& Context, const FUnityObjectRefLite& Reference)
{
	return FindImportedMaterialByRef(Context, Reference);
}

bool BuildMaterialWrite(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip, FUnityAnimationMorphCurveData& Curve,
	float Time, FlilToonUnityStateWrite& Write)
{
	if ((Curve.ClassId != 23 && Curve.ClassId != 137) || !Curve.Attribute.StartsWith(TEXT("material."))) { return false; }
	bool External = false;
	if (ConvertUnityShaderAnimation(Context, Clip, Curve, Write, External)) { return true; }
	if (External) { return false; }
	FString SourceKey = Curve.Attribute.Mid(9), Channel;
	int32 Dot = INDEX_NONE;
	if (SourceKey.FindLastChar(TEXT('.'), Dot)) { Channel = SourceKey.Mid(Dot + 1); SourceKey.LeftInline(Dot); }
	// These are explicit translator destinations. Packed/conditional properties
	// need their own write mask and must not be inferred from a value difference.
	static const TMap<FString, FString> Fields = {
		// lilToon's passes read _Color; its _BaseColor copy draws nothing.
		{TEXT("_Color"), TEXT("Main.BaseColor")},
		{TEXT("_Color2nd"), TEXT("Main.Main2ndColor")},
		{TEXT("_Color3rd"), TEXT("Main.Main3rdColor")},
		{TEXT("_MainTexHSVG"), TEXT("Main.MainTexHSVG")}, {TEXT("_Invisible"), TEXT("Main.bInvisible")},
		{TEXT("_UseMain2ndTex"), TEXT("Main.bUseMain2ndTex")}, {TEXT("_UseMain3rdTex"), TEXT("Main.bUseMain3rdTex")},
		{TEXT("_EmissionColor"), TEXT("Emission.EmissionColor")}, {TEXT("_Emission2ndColor"), TEXT("Emission.Emission2ndColor")},
		{TEXT("_UseEmission"), TEXT("Emission.bUseEmission")}, {TEXT("_UseEmission2nd"), TEXT("Emission.bUseEmission2nd")},
		{TEXT("_ShadowColor"), TEXT("Lighting.ShadowColor1")}, {TEXT("_Shadow2ndColor"), TEXT("Lighting.ShadowColor2")},
		{TEXT("_Shadow3rdColor"), TEXT("Lighting.ShadowColor3")},
		{TEXT("_OutlineColor"), TEXT("Outline.OutlineColor")}, {TEXT("_OutlineWidth"), TEXT("Outline.OutlineWidth")},
		{TEXT("_RimColor"), TEXT("Rim.RimColor")}, {TEXT("_MatCapColor"), TEXT("MatCap.MatCapColor")},
		{TEXT("_Cutoff"), TEXT("Main.AlphaCutoff")}
	};
	const FString* Field = Fields.Find(SourceKey);
	if (!Field) { return false; }
	FUnityMaterialData Material;
	const float Value = EvaluateUnityAnimationCurve(Curve, Time);
	FString Destination = *Field;
	if (!Channel.IsEmpty())
	{
		const int32 Axis = FString(TEXT("rgba")).Find(Channel);
		const int32 VectorAxis = FString(TEXT("xyzw")).Find(Channel);
		const int32 Index = Channel.Len() == 1 ? (Axis != INDEX_NONE ? Axis : VectorAxis) : INDEX_NONE;
		if (Index == INDEX_NONE) { return false; }
		FLinearColor Color(0, 0, 0, 0); (&Color.R)[Index] = Value; Material.Colors.Add(SourceKey, Color);
		Destination += TEXT(".") + FString::Chr(TEXT("RGBA")[Index]);
	}
	else { Material.Floats.Add(SourceKey, Value); }
	Write.MaterialValues = BuildlilToonMaterialDefinitionFromUnityMaterial(Context, Material);
	if (!Material.UsedProperties.Contains(SourceKey)) { return false; }
	Write.Kind = ElilToonUnityStateWriteKind::MaterialParameters; Write.MaterialFields.Add(Destination);
	return true;
}
}

UlilToonUnityStatePreset* CreateUnityStatePreset(FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip, const TArray<USkeletalMesh*>& Targets, TArray<FString>& OutUnresolved)
{
	TArray<FlilToonUnityStateWrite> Writes;
	const float End = Clip.StartTime + Clip.LengthSeconds;
	for (auto Curve : Clip.PropertyCurves)
	{
		if (!IsUnityAnimationCurveConstant(Curve, Clip.StartTime, End))
		{
			OutUnresolved.AddUnique(TEXT("Time-varying or invalid state binding: ") + DescribeUnityAnimationBinding(Curve)); continue;
		}
		FlilToonUnityStateWrite Write;
		Write.Path = Curve.Path; Write.ClassId = Curve.ClassId; Write.Property = Curve.Attribute;
		Write.ScriptGuid = Curve.Script.Guid; Write.ScriptFileId = Curve.Script.FileId;
		Write.bEnabled = EvaluateUnityAnimationCurve(Curve, Clip.StartTime) != 0.0f;
		if (Curve.ClassId == 1 && Curve.Attribute == TEXT("m_IsActive")) { Write.Kind = ElilToonUnityStateWriteKind::GameObjectActive; }
		else if ((Curve.ClassId == 23 || Curve.ClassId == 137) && Curve.Attribute == TEXT("m_Enabled")) { Write.Kind = ElilToonUnityStateWriteKind::RendererEnabled; }
		else if (BuildMaterialWrite(Context, Clip, Curve, Clip.StartTime, Write)) {}
		else { OutUnresolved.AddUnique(TEXT("Unsupported state binding: ") + DescribeUnityAnimationBinding(Curve)); continue; }
		Writes.Add(MoveTemp(Write));
	}
	for (const auto& Curve : Clip.ObjectCurves)
	{
		const FString Description = Curve.Path + TEXT(" [") + LexToString(Curve.ClassId) + TEXT("] ") + Curve.Attribute;
		if (!IsUnityAnimationObjectCurveConstant(Curve, Clip.StartTime, End))
		{
			OutUnresolved.AddUnique(TEXT("Time-varying or invalid reference binding: ") + Description); continue;
		}
		const auto* Ref = EvaluateUnityAnimationObjectCurve(Curve, Clip.StartTime);
		const int32 Index = ParseUnityArrayDataIndex(Curve.Attribute);
		if (!Ref || (Curve.ClassId != 23 && Curve.ClassId != 137) || !Curve.Attribute.StartsWith(TEXT("m_Materials.Array.data[")) || Index < 0)
		{
			OutUnresolved.AddUnique(TEXT("Unsupported reference binding: ") + Description); continue;
		}
		UMaterialInterface* Material = nullptr;
		if (Ref->FileId != 0)
		{
			Material = ResolveStateMaterial(Context, *Ref);
			if (!Material) { OutUnresolved.AddUnique(TEXT("Unresolved material ") + Ref->Guid + TEXT(": ") + Description); continue; }
		}
		else { Material = UE::lilToon::UnityPackage::Private::GetOrCreateInvisibleMaterial(Context); }
		FlilToonUnityStateWrite Write; Write.Path = Curve.Path; Write.ClassId = Curve.ClassId; Write.Property = Curve.Attribute;
		Write.ScriptGuid = Curve.Script.Guid; Write.ScriptFileId = Curve.Script.FileId;
		Write.Kind = ElilToonUnityStateWriteKind::MaterialReference; Write.MaterialIndex = Index; Write.Material = Material;
		Write.bUnityNullMaterial = Ref->FileId == 0; Write.MaterialSourceGuid = Ref->Guid; Write.MaterialSourceFileId = Ref->FileId;
		Writes.Add(MoveTemp(Write));
	}
	for (const auto& Pair : Clip.TransformCurvesByPath)
	{
		if (IsUnityAnimationTransformBoundToBone(Context, Clip, Pair.Key, Targets)) { continue; }
		FlilToonUnityStateWrite Write; Write.Path = Pair.Key; Write.ClassId = 4;
		Write.Kind = ElilToonUnityStateWriteKind::LocalTransform; Write.bUnityLocalTransform = true;
		FVector Position = FVector::ZeroVector, Scale = FVector::OneVector; FQuat Rotation = FQuat::Identity;
		for (const auto& Component : Pair.Value.ComponentCurves)
		{
			const auto& Curve = Component.Value;
			const int32 Axis = FString(TEXT("xyzw")).Find(Component.Key.Right(1));
			if (!IsUnityAnimationCurveConstant(Curve, Clip.StartTime, End) || Axis == INDEX_NONE)
			{
				OutUnresolved.AddUnique(TEXT("Time-varying or invalid non-bone Transform: ") + DescribeUnityAnimationBinding(Curve)); continue;
			}
			const float Value = EvaluateUnityAnimationCurve(Curve, Clip.StartTime);
			if (Component.Key.StartsWith(TEXT("m_LocalPosition.")) && Axis < 3) { Position[Axis] = Value; Write.PositionMask |= 1 << Axis; }
			else if (Component.Key.StartsWith(TEXT("m_LocalScale.")) && Axis < 3) { Scale[Axis] = Value; Write.ScaleMask |= 1 << Axis; }
			else if (Component.Key.StartsWith(TEXT("m_LocalRotation.")))
			{
				double* Values[] = {&Rotation.X, &Rotation.Y, &Rotation.Z, &Rotation.W}; *Values[Axis] = Value; Write.RotationMask |= 1 << Axis;
			}
			else if (Component.Key.StartsWith(TEXT("localEulerAnglesRaw.")) && Axis < 3)
			{
				if (Curve.RotationOrder < 0 || Curve.RotationOrder > 5 || (Write.EulerMask && Write.RotationOrder != Curve.RotationOrder))
				{
					OutUnresolved.AddUnique(TEXT("Invalid or inconsistent Euler rotation order: ") + DescribeUnityAnimationBinding(Curve)); continue;
				}
				Write.LocalEulerAngles[Axis] = Value; Write.EulerMask |= 1 << Axis; Write.RotationOrder = Curve.RotationOrder;
			}
			else { OutUnresolved.AddUnique(TEXT("Unsupported non-bone rotation binding: ") + DescribeUnityAnimationBinding(Curve)); }
		}
		Write.LocalTransform = FTransform(Rotation, Position, Scale); Write.Property = TEXT("LocalTransform");
		if (Write.PositionMask || Write.RotationMask || Write.ScaleMask || Write.EulerMask) { Writes.Add(MoveTemp(Write)); }
	}
	if (Writes.IsEmpty()) { return nullptr; }
	const FString SubPath = Clip.Source ? MakeUnitySourceSubPath(Context, *Clip.Source, TEXT("Animations")) : TEXT("Animations");
	const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, SubPath, TEXT("DA_"), Clip.Name + TEXT("_State"));
	UPackage* Package = CreatePackage(*PackageName);
	auto* Preset = NewObject<UlilToonUnityStatePreset>(Package, *GetPackageObjectName(PackageName), RF_Public | RF_Standalone | RF_Transactional);
	Preset->UnityClipName = Clip.Name; Preset->UnityGuid = Clip.Source ? Clip.Source->UnityGuid : FString(); Preset->UnityFileId = Clip.FileId;
	Preset->Writes = MoveTemp(Writes); Preset->UnconvertedBindings = OutUnresolved;
	Preset->PostEditChange(); FAssetRegistryModule::AssetCreated(Preset); Package->MarkPackageDirty();
	if (Clip.Source)
	{
		Context.ImportedAssetsByGuid.Add(Clip.Source->UnityGuid + TEXT(":State:") + LexToString(Clip.FileId), Preset);
		AddGeneratedAsset(Context, TEXT("UnityStatePreset"), Clip.Source->UnityGuid, Clip.Source->UnityPath, Preset);
		AddGuidMapping(Context, Clip.Source->UnityGuid, Clip.Source->UnityPath, Clip.Source->AssetHash, Preset);
	}
	return Preset;
}

void BuildUnityAnimatorPropertyTracks(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	const TArray<USkeletalMesh*>& Targets, FlilToonUnityControllerMotion& Motion)
{
	Motion.Properties.Reset(); const float End = Clip.StartTime + Clip.LengthSeconds;
	// Property tracks play on the sequence timeline, which bakes Cycle Offset and Loop Pose.
	const FUnityClipPlayback Playback(Clip);
	auto Bind = [](const FUnityAnimationMorphCurveData& Curve)
	{
		FlilToonUnityStateWrite W; W.Path = Curve.Path; W.ClassId = Curve.ClassId; W.Property = Curve.Attribute;
		W.ScriptGuid = Curve.Script.Guid; W.ScriptFileId = Curve.Script.FileId; return W;
	};
	auto AddNumeric = [&](const FUnityAnimationMorphCurveData& Curve, FlilToonUnityStateWrite Write, const FString& ResolvedDiagnostic)
	{
		if (!Curve.bValid || Curve.Keys.IsEmpty() || !SetLilToonUnityStateScalar(Write, EvaluateUnityAnimationCurve(Curve, Clip.StartTime)))
		{
			Motion.Unresolved.AddUnique(TEXT("Invalid numeric property playback binding: ") + DescribeUnityAnimationBinding(Curve)); return;
		}
		auto& Track = Motion.Properties.AddDefaulted_GetRef(); Track.Binding = MoveTemp(Write);
		const auto Played = MakeUnityPlaybackCurve(Playback, Curve);
		Track.Curve.Keys = Played.Keys; Track.Curve.PreInfinity = Played.PreInfinity; Track.Curve.PostInfinity = Played.PostInfinity;
		Motion.Unresolved.Remove(ResolvedDiagnostic);
	};
	for (auto Curve : Clip.PropertyCurves)
	{
		if (IsUnityAnimationCurveConstant(Curve, Clip.StartTime, End)) { continue; }
		auto Write = Bind(Curve);
		if (Curve.ClassId == 1 && Curve.Attribute == TEXT("m_IsActive")) { Write.Kind = ElilToonUnityStateWriteKind::GameObjectActive; }
		else if ((Curve.ClassId == 23 || Curve.ClassId == 137) && Curve.Attribute == TEXT("m_Enabled")) { Write.Kind = ElilToonUnityStateWriteKind::RendererEnabled; }
		else if (!BuildMaterialWrite(Context, Clip, Curve, Clip.StartTime, Write))
		{
			Motion.Unresolved.AddUnique(TEXT("Unsupported property playback binding: ") + DescribeUnityAnimationBinding(Curve)); continue;
		}
		AddNumeric(Curve, MoveTemp(Write), TEXT("Time-varying or invalid state binding: ") + DescribeUnityAnimationBinding(Curve));
	}
	for (const auto& Curve : Clip.ObjectCurves)
	{
		if (IsUnityAnimationObjectCurveConstant(Curve, Clip.StartTime, End)) { continue; }
		const FString Description = Curve.Path + TEXT(" [") + LexToString(Curve.ClassId) + TEXT("] ") + Curve.Attribute;
		const int32 Index = ParseUnityArrayDataIndex(Curve.Attribute);
		if (!Curve.bValid || Curve.Keys.IsEmpty() || (Curve.ClassId != 23 && Curve.ClassId != 137) || !Curve.Attribute.StartsWith(TEXT("m_Materials.Array.data[")) || Index < 0)
		{
			Motion.Unresolved.AddUnique(TEXT("Unsupported reference playback binding: ") + Description); continue;
		}
		FlilToonUnityAnimatedWrite Track;
		Track.Binding.Path = Curve.Path; Track.Binding.ClassId = Curve.ClassId; Track.Binding.Property = Curve.Attribute;
		Track.Binding.ScriptGuid = Curve.Script.Guid; Track.Binding.ScriptFileId = Curve.Script.FileId;
		Track.Binding.Kind = ElilToonUnityStateWriteKind::MaterialReference; Track.Binding.MaterialIndex = Index;
		bool bValid = true;
		for (const auto& Key : MakeUnityPlaybackObjectKeys(Playback, Curve.Keys))
		{
			auto Value = Track.Binding; Value.MaterialSourceGuid = Key.Value.Guid; Value.MaterialSourceFileId = Key.Value.FileId; Value.bUnityNullMaterial = Key.Value.FileId == 0;
			if (Value.bUnityNullMaterial) { Value.Material = UE::lilToon::UnityPackage::Private::GetOrCreateInvisibleMaterial(Context); }
			else { Value.Material = ResolveStateMaterial(Context, Key.Value); }
			if (!Value.Material) { bValid = false; Motion.Unresolved.AddUnique(TEXT("Unresolved material playback reference: ") + Key.Value.Guid + TEXT(":") + LexToString(Key.Value.FileId)); }
			Track.ObjectTimes.Add(Key.Time); Track.ObjectValues.Add(MoveTemp(Value));
		}
		if (bValid)
		{
			Motion.Properties.Add(MoveTemp(Track)); Motion.Unresolved.Remove(TEXT("Time-varying or invalid reference binding: ") + Description);
		}
	}
	for (const auto& Pair : Clip.TransformCurvesByPath)
	{
		if (IsUnityAnimationTransformBoundToBone(Context, Clip, Pair.Key, Targets)) { continue; }
		for (const auto& Component : Pair.Value.ComponentCurves)
		{
			const auto& Curve = Component.Value; if (IsUnityAnimationCurveConstant(Curve, Clip.StartTime, End)) { continue; }
			const int32 Axis = FString(TEXT("xyzw")).Find(Component.Key.Right(1)); if (Axis == INDEX_NONE) { continue; }
			auto Write = Bind(Curve); Write.Path = Pair.Key; Write.ClassId = 4; Write.Kind = ElilToonUnityStateWriteKind::LocalTransform; Write.bUnityLocalTransform = true;
			if (Component.Key.StartsWith(TEXT("m_LocalPosition.")) && Axis < 3) { Write.PositionMask = 1 << Axis; }
			else if (Component.Key.StartsWith(TEXT("m_LocalScale.")) && Axis < 3) { Write.ScaleMask = 1 << Axis; }
			else if (Component.Key.StartsWith(TEXT("m_LocalRotation."))) { Write.RotationMask = 1 << Axis; }
			else if (Component.Key.StartsWith(TEXT("localEulerAnglesRaw.")) && Axis < 3 && Curve.RotationOrder >= 0 && Curve.RotationOrder <= 5) { Write.EulerMask = 1 << Axis; Write.RotationOrder = Curve.RotationOrder; }
			else { Motion.Unresolved.AddUnique(TEXT("Unsupported Transform playback binding: ") + DescribeUnityAnimationBinding(Curve)); continue; }
			if (Playback.bLoopPose && (Write.RotationMask || Write.EulerMask))
			{
				Motion.Unresolved.AddUnique(TEXT("Loop Pose of a non-bone rotation is applied per component, not as Unity's rotation blend: ") + DescribeUnityAnimationBinding(Curve));
			}
			AddNumeric(Curve, MoveTemp(Write), TEXT("Time-varying or invalid non-bone Transform: ") + DescribeUnityAnimationBinding(Curve));
		}
	}
}
