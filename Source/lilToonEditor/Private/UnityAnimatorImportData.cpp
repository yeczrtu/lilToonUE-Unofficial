#include "UnityAnimatorImportData.h"
#include "UnityPackageImportContext.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/Skeleton.h"
#include "Animation/BlendSpace.h"

void FUnityAnimatorImportData::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (auto& Pair : Motions)
	{
		for (auto& Entry : Pair.Value)
		{
			Collector.AddReferencedObject(Entry.Skeleton);
			FlilToonUnityControllerMotion::StaticStruct()->SerializeBin(Collector.GetVerySlowReferenceCollectorArchive(), &Entry.Motion);
		}
	}
	for (auto* Variants : {&AdditiveMotions, &MirrorMotions, &AdditiveMirrorMotions}) for (auto& Pair : *Variants)
	{
		for (auto& Entry : Pair.Value)
		{
			Collector.AddReferencedObject(Entry.Skeleton);
			FlilToonUnityControllerMotion::StaticStruct()->SerializeBin(Collector.GetVerySlowReferenceCollectorArchive(), &Entry.Motion);
		}
	}
	Collector.AddReferencedObjects(Controllers);
	for (auto& Pair : PreparedSequences) { Collector.AddReferencedObject(Pair.Value); }
	for (auto& Pair : FollowerBlueprints) { Collector.AddReferencedObject(Pair.Value); }
	for (auto& Pair : BlendSpaces) { Collector.AddReferencedObject(Pair.Value); }
	for (auto& Skeleton : MaterialCandidatesBySkeleton) for (auto& Channel : Skeleton.Value) for (auto& Value : Channel.Value)
	{ FlilToonUnityStateWrite::StaticStruct()->SerializeBin(Collector.GetVerySlowReferenceCollectorArchive(), &Value); }
}

void RegisterUnityAnimatorMotion(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	USkeleton* Skeleton, UAnimationAsset* Animation, UlilToonUnityStatePreset* Preset,
	const TArray<FString>& Unresolved, TConstArrayView<int32> WrittenBones, TConstArrayView<FName> WrittenMorphs,
	const TMap<int32, uint8>& WrittenBoneChannels)
{
	if (!Context.Options.bImportUnityAnimatorGraphs || !Clip.Source) { return; }
	if (!Context.AnimatorImportData) { Context.AnimatorImportData = MakeShared<FUnityAnimatorImportData>(); }
	const FlilToonAnimatorObjectRef Source{Clip.Source->UnityGuid, Clip.FileId};
	auto& Entries = Context.AnimatorImportData->Motions.FindOrAdd(Source.Key());
	auto* Entry = Entries.FindByPredicate([&](const auto& E) { return E.Skeleton == Skeleton; });
	if (!Entry) { Entry = &Entries.AddDefaulted_GetRef(); Entry->Skeleton = Skeleton; }
	auto& Motion = Entry->Motion;
	Motion.Name = Clip.Name; Motion.SampleRate = Clip.SampleRate;
	Motion.Source = Source; Motion.StartTime = Clip.StartTime; Motion.Duration = Clip.LengthSeconds; Motion.bLoop = Clip.bLoopTime;
	if (Animation) { Motion.Sequence = Cast<UAnimSequence>(Animation); Motion.Duration = Motion.Sequence ? Motion.Sequence->GetPlayLength() : Clip.LengthSeconds; }
	Entry->bUnconvertedPose = !Motion.Sequence && (!Clip.HumanoidCurvesByAttribute.IsEmpty() || !Clip.MorphCurves.IsEmpty() || (Skeleton && !Clip.TransformCurvesByPath.IsEmpty()));
	if (Preset) { Motion.Preset = Preset; }
	for (int32 Bone : WrittenBones) { Motion.WrittenBones.AddUnique(Bone); }
	for (const auto& Pair : WrittenBoneChannels) { Motion.WrittenBoneChannels.FindOrAdd(Pair.Key) |= Pair.Value; }
	for (FName Morph : WrittenMorphs) { Motion.WrittenMorphs.AddUnique(Morph); }
	for (const auto& Diagnostic : Unresolved) { Motion.Unresolved.AddUnique(Diagnostic); }
	for (const auto& Diagnostic : Clip.ParseWarnings) { Motion.Unresolved.AddUnique(Diagnostic); }
	if (Clip.bHasEvents) { Motion.Unresolved.AddUnique(TEXT("Animation events are not executed.")); }
	if (Clip.bHasUnsupportedSerializedData) { Motion.Unresolved.AddUnique(TEXT("Clip contains unsupported serialized animation data.")); }
}
