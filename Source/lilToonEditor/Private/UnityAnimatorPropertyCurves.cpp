#include "UnityAnimatorPropertyCurves.h"
#include "UnityAnimationCurves.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UnityAnimatorGraphBuilder.h"
#include "UnityAnimatorImportData.h"
#include "UnityPackageImportContext.h"
#include "UnityPackagePathResolver.h"
#include "UnityPackageDiagnostics.h"
#include "lilToonUnityAnimationImportData.h"
#include "lilToonUnityStateValue.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimCurveCompressionSettings.h"
#include "Animation/AnimCurveCompressionCodec_CompressedRichCurve.h"
#include "lilToonUnityPackageImportData.h"
#include "Animation/Skeleton.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/CurveIdentifier.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/SecureHash.h"
#include "UObject/Package.h"

namespace
{
FString StableName(const FString& Value)
{
	FTCHARToUTF8 Utf8(*Value); FSHAHash Hash; FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash.Hash);
	return TEXT("__UnityState_") + Hash.ToString();
}
FString CandidateKey(const FlilToonUnityStateWrite& W) { return W.bUnityNullMaterial ? TEXT("null") : W.MaterialSourceGuid.ToLower() + TEXT(":") + LexToString(W.MaterialSourceFileId); }
TArray<FlilToonUnityAnimatedWrite> TracksFor(const FlilToonUnityControllerMotion& Motion)
{
	TArray<FlilToonUnityAnimatedWrite> Result;
	if (Motion.Preset) for (const auto& W : Motion.Preset->Writes)
	{
		TArray<FlilToonUnityStateWrite> Channels; SplitLilToonUnityStateWrite(W, Channels);
		for (const auto& Channel : Channels)
		{
			auto& Track = Result.AddDefaulted_GetRef(); Track.Binding = Channel;
			if (Channel.Kind == ElilToonUnityStateWriteKind::MaterialReference) { Track.ObjectTimes.Add(Motion.StartTime); Track.ObjectValues.Add(Channel); }
			else { float Value = 0; if (GetLilToonUnityStateScalar(Channel, Value)) { FlilToonUnityCurveKey Key; Key.Time = Motion.StartTime; Key.Value = Value; Track.Curve.Keys.Add(Key); } }
		}
	}
	Result.Append(Motion.Properties); return Result;
}
TArray<FRichCurveKey> ConvertKeys(const FlilToonUnityCurve& Curve, float Start)
{
	TArray<FRichCurveKey> Result;
	for (int32 I = 0; I < Curve.Keys.Num(); ++I)
	{
		const auto& K = Curve.Keys[I]; FRichCurveKey Key(K.Time - Start, K.Value);
		Key.InterpMode = !FMath::IsFinite(K.OutSlope) || (I + 1 < Curve.Keys.Num() && !FMath::IsFinite(Curve.Keys[I + 1].InSlope)) ? RCIM_Constant : RCIM_Cubic;
		Key.TangentMode = RCTM_Break; Key.TangentWeightMode = static_cast<ERichCurveTangentWeightMode>(K.WeightedMode);
		Key.ArriveTangent = FMath::IsFinite(K.InSlope) ? K.InSlope : 0; Key.LeaveTangent = FMath::IsFinite(K.OutSlope) ? K.OutSlope : 0;
		Key.ArriveTangentWeight = (I > 0 ? K.Time - Curve.Keys[I - 1].Time : 0) * K.InWeight * FMath::Sqrt(1 + FMath::Square(Key.ArriveTangent));
		Key.LeaveTangentWeight = (I + 1 < Curve.Keys.Num() ? Curve.Keys[I + 1].Time - K.Time : 0) * K.OutWeight * FMath::Sqrt(1 + FMath::Square(Key.LeaveTangent));
		Result.Add(Key);
	}
	return Result;
}
}

bool BuildUnityAnimatorPropertyCurves(FlilToonUnityPackageImportContext& Context, UlilToonUnityController& Controller, FUnityNativeAnimatorBuildData& Data)
{
	// Material candidate names are source-derived and independent of Controller use.
	// Collect once from the source motion inventory before editing any sequence.
	const FString SkeletonKey = Controller.Skeleton->GetPathName();
 const bool BuildCandidates = !Context.AnimatorImportData->MaterialCandidatesBySkeleton.Contains(SkeletonKey);
 auto& MaterialCandidates = Context.AnimatorImportData->MaterialCandidatesBySkeleton.FindOrAdd(SkeletonKey);
 if (BuildCandidates)
 {
	TArray<FString> SourceKeys; Context.AnimatorImportData->Motions.GetKeys(SourceKeys); SourceKeys.Sort();
	for (const auto& SourceKey : SourceKeys) for (const auto& Imported : Context.AnimatorImportData->Motions.FindChecked(SourceKey))
	{
		if (Imported.Skeleton && Imported.Skeleton != Controller.Skeleton) { continue; }
		for (const auto& Track : TracksFor(Imported.Motion)) for (const auto& Candidate : Track.ObjectValues)
		{
			auto& Values = MaterialCandidates.FindOrAdd(LilToonUnityStateChannelKey(Track.Binding));
			if (!Values.ContainsByPredicate([&](const auto& Value) { return CandidateKey(Value) == CandidateKey(Candidate); })) { Values.Add(Candidate); }
		}
	}
 }
	// Additive layer and State Mirror variants carry the same properties and footprint as their clips.
	TArray<FlilToonUnityControllerMotion*> AllMotions;
	for (auto* Motions : {&Data.Motions, &Data.AdditiveMotions, &Data.MirrorMotions, &Data.AdditiveMirrorMotions}) for (auto& Motion : *Motions) { AllMotions.Add(&Motion); }
	for (const auto* Motion : AllMotions) for (const auto& Track : TracksFor(*Motion))
	{
		const FString Key = LilToonUnityStateChannelKey(Track.Binding), Prefix = StableName(Key);
		if (Controller.PropertyBindings.ContainsByPredicate([&](const auto& B) { return LilToonUnityStateChannelKey(B.Target) == Key; })) { continue; }
		auto& Binding = Controller.PropertyBindings.AddDefaulted_GetRef(); Binding.Target = Track.Binding;
		Binding.PresenceCurve = FName(*(Prefix + TEXT("_Present"))); Binding.ValueCurve = FName(*(Prefix + TEXT("_Value")));
		if (const auto* Candidates = MaterialCandidates.Find(Key)) for (const auto& Candidate : *Candidates) { Binding.Candidates.Add(Candidate); Binding.CandidateCurves.Add(FName(*(Prefix + TEXT("_") + StableName(CandidateKey(Candidate))))); }
	}
	TMap<UAnimSequence*, TUniquePtr<IAnimationDataController::FScopedBracket>> SequenceEdits;
	auto BeginSequenceEdit = [&](UAnimSequence* Sequence)
	{
		if (!SequenceEdits.Contains(Sequence)) { SequenceEdits.Add(Sequence, MakeUnique<IAnimationDataController::FScopedBracket>(Sequence->GetController(), NSLOCTEXT("lilToonUE", "CompleteControllerCurves", "Prepare controller curves and write profile"), false)); }
	};
	for (auto* MotionPointer : AllMotions)
	{
		auto& Motion = *MotionPointer;
		const auto Tracks = TracksFor(Motion);
  auto Fingerprint = Motion; Fingerprint.Sequence = nullptr; Fingerprint.Preset = nullptr; Fingerprint.Properties = Tracks;
  TArray<uint8> Bytes; FMemoryWriter Memory(Bytes); FObjectAndNameAsStringProxyArchive Archive(Memory, false);
  FlilToonUnityControllerMotion::StaticStruct()->SerializeItem(Archive, &Fingerprint, nullptr); FSHAHash Hash; FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Hash.Hash);
  const FString CacheKey = Motion.Source.Key() + TEXT("|") + Controller.Skeleton->GetPathName() + TEXT("|") + Hash.ToString();
  if (auto* Cached = Context.AnimatorImportData->PreparedSequences.FindRef(CacheKey).Get()) { Motion.Sequence = Cached; }
		if (Motion.Sequence && Context.AnimatorImportData->FinalizedPropertySequences.Contains(Motion.Sequence)) { continue; }
		if (Tracks.IsEmpty() && Motion.Sequence) { continue; }
		if (!Motion.Sequence)
		{
			const auto* Source = Context.EntriesByGuid.FindRef(Motion.Source.Guid); if (!Source) { return false; }
			const FString Package = MakeLongPackagePath(Context.DestinationRoot, MakeUnitySourceSubPath(Context, *Source, TEXT("Animations")), TEXT("A_"), Motion.Name);
			Motion.Sequence = CreateLilToonUnityAnimationSequence(CreatePackage(*Package), FName(*GetPackageObjectName(Package)), RF_Public | RF_Standalone | RF_Transactional);
			Context.TrackCreatedAsset(Motion.Sequence);
			auto* Compression = NewObject<UAnimCurveCompressionSettings>(Motion.Sequence, TEXT("UnityCurveCompression"));
			auto* Codec = NewObject<UAnimCurveCompressionCodec_CompressedRichCurve>(Compression, TEXT("UnityCurveCodec"));
			Codec->MaxCurveError = 0; Compression->Codec = Codec; Motion.Sequence->CurveCompressionSettings = Compression;
			auto* Info = CastChecked<UlilToonUnityAnimationImportData>(Motion.Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())); Info->SourceGuid = Motion.Source.Guid; Info->SourceFileId = Motion.Source.FileId;
			Info->SourcePath = Source->UnityPath; Info->SourceStartTime = Motion.StartTime; Info->SourceDuration = Motion.Duration;
   Info->bConstantPose = !Tracks.IsEmpty() && Motion.Unresolved.IsEmpty();
   for (const auto& Track : Tracks)
   {
    FUnityAnimationMorphCurveData Curve; Curve.Keys = Track.Curve.Keys; Curve.PreInfinity = Track.Curve.PreInfinity; Curve.PostInfinity = Track.Curve.PostInfinity;
    if (!Track.Curve.Keys.IsEmpty() && !IsUnityAnimationCurveConstant(Curve, Motion.StartTime, Motion.StartTime + Motion.Duration)) { Info->bConstantPose = false; }
    for (const auto& Value : Track.ObjectValues) if (CandidateKey(Value) != CandidateKey(Track.ObjectValues[0])) { Info->bConstantPose = false; }
   }
			Motion.Sequence->SetSkeleton(Controller.Skeleton); Motion.Sequence->bLoop = Motion.bLoop;
			const double Duration = Motion.Duration > 0 ? Motion.Duration : 1.0 / (Motion.SampleRate > 0 ? Motion.SampleRate : 30);
			if (Motion.Duration <= 0) { Info->ConversionNotes.Add(TEXT("Zero-length clip duration expanded to one source frame (30 FPS when unspecified).")); }
			auto& Writer = Motion.Sequence->GetController(); Writer.InitializeModel(); BeginSequenceEdit(Motion.Sequence);
			{
				// UE must observe the new frame rate and duration together; otherwise
				// a compression task can sample the short clip at the previous rate.
				IAnimationDataController::FScopedBracket Initial(Writer, NSLOCTEXT("lilToonUE", "StateCurveDuration", "Initialize state sequence"), false);
				const double Rate = 1.0 / Duration;
				const int32 Denominator = FMath::Max(1, FMath::Min(1000000, FMath::FloorToInt((MAX_int32 - 1.0) / Rate)));
				Writer.SetFrameRate(FFrameRate(FMath::Max(1, FMath::RoundToInt(Rate * Denominator)), Denominator), false);
				Writer.SetNumberOfFrames(FFrameNumber(1), false);
			}
			Motion.Duration = Motion.Sequence->GetDataModel()->GetPlayLength();
			FAssetRegistryModule::AssetCreated(Motion.Sequence); AddGeneratedAsset(Context, TEXT("UnityAnimationSequence"), Source->UnityGuid, Source->UnityPath, Motion.Sequence);
			AddGuidMapping(Context, Source->UnityGuid, Source->UnityPath, Source->AssetHash, Motion.Sequence);
			// Share this exact source/Skeleton sequence with subsequent Controllers.
			auto& Entries = Context.AnimatorImportData->Motions.FindOrAdd(Motion.Source.Key());
			auto* Existing = Entries.FindByPredicate([&](const auto& E) { return E.Skeleton == Controller.Skeleton; });
			if (!Existing) { Existing = &Entries.AddDefaulted_GetRef(); Existing->Skeleton = Controller.Skeleton; }
			Existing->Motion = Motion;
			Context.AnimationSequencesByGuid.FindOrAdd(Source->UnityGuid).AddUnique(Motion.Sequence);
			if (Motion.Preset) { Motion.Preset->RelatedAssets.AddUnique(FSoftObjectPath(Motion.Sequence)); Motion.Preset->MarkPackageDirty(); }
			if (Context.Report)
			{
				auto& Summary = Context.Report->AnimationSummaries.AddDefaulted_GetRef();
				Summary.UnityGuid = Motion.Source.Guid; Summary.UnityFileId = Motion.Source.FileId; Summary.UnityClipName = Motion.Name; Summary.UnityPath = Source->UnityPath;
				Summary.TargetSkeleton = FSoftObjectPath(Controller.Skeleton); Summary.UEAssetPath = FSoftObjectPath(Motion.Sequence); Summary.GeneratedAssetPaths.Add(Summary.UEAssetPath);
				if (Motion.Preset) { Summary.GeneratedAssetPaths.AddUnique(FSoftObjectPath(Motion.Preset)); }
				Summary.ConversionKind = TEXT("AnimSequence"); Summary.ClassificationReason = TEXT("Controller timing and state properties evaluated by a standard animation sequence.");
				Summary.LengthSeconds = Info->SourceDuration; Summary.SampleRate = Motion.SampleRate; Summary.bLoopTime = Motion.bLoop; Summary.UnresolvedBindings = Motion.Unresolved;
				Summary.bConversionComplete = Summary.UnresolvedBindings.IsEmpty();
			}
		}
		Context.AnimatorImportData->PreparedSequences.Add(CacheKey, Motion.Sequence);
		BeginSequenceEdit(Motion.Sequence);
		auto& Writer = Motion.Sequence->GetController();
		IAnimationDataController::FScopedBracket Bracket(Writer, NSLOCTEXT("lilToonUE", "StateCurves", "Import state property curves"), false);
		auto WriteCurve = [&](FName Name, const TArray<FRichCurveKey>& Keys, int32 Pre = 2, int32 Post = 2)
		{
			const FAnimationCurveIdentifier Id(Name, ERawCurveTrackTypes::RCT_Float);
			if (!Motion.Sequence->GetDataModel()->FindFloatCurve(Id)) { if (!Writer.AddCurve(Id, AACF_DefaultCurve, false)) { return false; } }
			auto Extrapolation = [](int32 Mode) { return Mode == 0 ? RCCE_Oscillate : Mode == 1 ? RCCE_Cycle : RCCE_Constant; };
			return Writer.SetCurveKeys(Id, Keys, false) && Writer.SetCurveAttributes(Id, FCurveAttributes().SetPreExtrapolation(Extrapolation(Pre)).SetPostExtrapolation(Extrapolation(Post)), false);
		};
		if (Tracks.IsEmpty())
		{
			// A valid empty clip still supplies native state timing when referenced by a Controller.
			if (!WriteCurve(FName(*StableName(TEXT("Clock:") + Motion.Source.Key())), {FRichCurveKey(0, 0), FRichCurveKey(Motion.Duration, 1)})) { return false; }
		}
		for (const auto& Track : Tracks)
		{
			const FString Key = LilToonUnityStateChannelKey(Track.Binding), Prefix = StableName(Key);
			if (auto* Info = Cast<UlilToonUnityAnimationImportData>(Motion.Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass()))) { Info->Bindings.AddUnique(Key); }
			auto* Binding = Controller.PropertyBindings.FindByPredicate([&](const auto& B) { return LilToonUnityStateChannelKey(B.Target) == Key; });
			if (!Binding) { Binding = &Controller.PropertyBindings.AddDefaulted_GetRef(); Binding->Target = Track.Binding; Binding->PresenceCurve = FName(*(Prefix + TEXT("_Present"))); Binding->ValueCurve = FName(*(Prefix + TEXT("_Value"))); }
			if (!WriteCurve(Binding->PresenceCurve, {FRichCurveKey(0, 1)})) { return false; }
			if (!Track.ObjectValues.IsEmpty())
			{
				// The Skeleton-wide inventory was resolved before any sequence edits.
				// Emit the entire channel, including explicit zero candidates, once.
				for (int32 Index = 0; Index < Binding->Candidates.Num(); ++Index)
				{
					const FString Identity = CandidateKey(Binding->Candidates[Index]);
					TArray<FRichCurveKey> Keys;
					for (int32 I = 0; I < Track.ObjectTimes.Num(); ++I)
					{
						FRichCurveKey K(Track.ObjectTimes[I] - Motion.StartTime, CandidateKey(Track.ObjectValues[I]) == Identity ? 1 : 0); K.InterpMode = RCIM_Constant; Keys.Add(K);
					}
					if (!WriteCurve(Binding->CandidateCurves[Index], Keys)) { return false; }
				}
			}
			else if (!WriteCurve(Binding->ValueCurve, ConvertKeys(Track.Curve, Motion.StartTime), Track.Curve.PreInfinity, Track.Curve.PostInfinity)) { return false; }
		}
		Motion.Sequence->MarkPackageDirty();
	}
	// One profile curve per distinct authored footprint, not per bone or state.
	for (const auto* MotionPointer : AllMotions)
	{
		const auto& Motion = *MotionPointer;
		if (!Motion.Sequence) { continue; }
		FlilToonUnityWriteProfile Profile;
		TArray<int32> Bones; Motion.WrittenBoneChannels.GetKeys(Bones); Bones.Sort(); FString Key;
		for (int32 Index : Bones)
		{
			if (!Controller.Skeleton->GetReferenceSkeleton().IsValidIndex(Index)) { continue; }
			auto& Bone = Profile.Bones.AddDefaulted_GetRef(); Bone.Bone = Controller.Skeleton->GetReferenceSkeleton().GetBoneName(Index); Bone.Channels = Motion.WrittenBoneChannels.FindChecked(Index);
			Key += Bone.Bone.ToString() + TEXT(":") + LexToString(Bone.Channels) + TEXT(";");
		}
		Profile.Curves = Motion.WrittenMorphs;
		for (const auto& Track : TracksFor(Motion))
		{
			const auto* Binding = Controller.PropertyBindings.FindByPredicate([&](const auto& B) { return LilToonUnityStateChannelKey(B.Target) == LilToonUnityStateChannelKey(Track.Binding); }); if (!Binding) { continue; }
			Profile.Curves.AddUnique(Binding->PresenceCurve);
			if (Track.ObjectValues.IsEmpty()) { Profile.Curves.AddUnique(Binding->ValueCurve); }
			else { for (FName Curve : Binding->CandidateCurves) { Profile.Curves.AddUnique(Curve); } }
		}
		Profile.Curves.Sort(FNameLexicalLess()); for (FName Curve : Profile.Curves) { Key += Curve.ToString() + TEXT(";"); }
		Profile.Curve = FName(*(TEXT("__UnityWrite_") + StableName(Key)));
		// Keyed by the played sequence: a State Mirror variant can write other bones than its clip.
		Data.MotionProfiles.Add(Motion.Sequence->GetPathName(), Profile.Curve);
		if (auto* Info = Cast<UlilToonUnityAnimationImportData>(Motion.Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())))
		{
			Info->WriteProfile = Profile;
			for (const auto& Track : TracksFor(Motion))
			{
				FUnityAnimationMorphCurveData Curve; Curve.Keys = Track.Curve.Keys; Curve.PreInfinity = Track.Curve.PreInfinity; Curve.PostInfinity = Track.Curve.PostInfinity;
				if (!Curve.Keys.IsEmpty() && !IsUnityAnimationCurveConstant(Curve, Motion.StartTime, Motion.StartTime + Motion.Duration)) { Info->bConstantPose = false; }
				for (const auto& Value : Track.ObjectValues) if (CandidateKey(Value) != CandidateKey(Track.ObjectValues[0])) { Info->bConstantPose = false; }
			}
		}
		if (!Data.WriteProfiles.ContainsByPredicate([&](const auto& P) { return P.Curve == Profile.Curve; })) { Data.WriteProfiles.Add(Profile); }
		const FAnimationCurveIdentifier Id(Profile.Curve, ERawCurveTrackTypes::RCT_Float);
		if (!Motion.Sequence->GetDataModel()->FindFloatCurve(Id))
		{
			BeginSequenceEdit(Motion.Sequence);
			auto& Writer = Motion.Sequence->GetController(); IAnimationDataController::FScopedBracket Bracket(Writer, NSLOCTEXT("lilToonUE", "WriteProfile", "Import authored write profile"), false);
			if (!Writer.AddCurve(Id, AACF_DefaultCurve, false) || !Writer.SetCurveKeys(Id, {FRichCurveKey(0, 1)}, false)) { return false; }
			Motion.Sequence->MarkPackageDirty();
		}
	}
	// Closing the outer bracket resamples/compresses each sequence only after all
	// property and profile curves have been supplied, never between those phases.
	for (auto& Edit : SequenceEdits) { Edit.Key->GetController().NotifyPopulated(); Edit.Value.Reset(); Context.AnimatorImportData->FinalizedPropertySequences.Add(Edit.Key); }
	return true;
}
