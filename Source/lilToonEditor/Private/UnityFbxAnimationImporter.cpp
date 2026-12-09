#include "UnityFbxAnimationImporter.h"
#include "UnityAnimatorParser.h"
#include "UnityPackageImportContext.h"
#include "UnityRawFbxMetadataReader.h"
#include "UnityModelMetaParser.h"
#include "UnityYamlRecord.h"
#include "Misc/FileHelper.h"
#include "Misc/FeedbackContext.h"
#include "lilToonUfbxBridge.h"

namespace
{
struct FSceneDeleter { void operator()(ltu_scene* Scene) const { ltu_scene_free(Scene); } };
using FUnityFbxScene = TUniquePtr<ltu_scene, FSceneDeleter>;
FString String(ltu_string Text)
{
	if (!Text.data) { return FString(); } const FUTF8ToTCHAR Converted(Text.data, static_cast<int32>(Text.length)); return FString(Converted.Length(), Converted.Get());
}
struct FChannel
{
	uint32 Element = 0;
	FString Path;
	uint32 Groups = 0;
};
struct FClipDefinition
{
	FUnityYamlRecord Settings;
	FString Name, TakeName;
	bool bWholeTake = false;
};
void AddValue(FUnityAnimationTransformCurveData& Transform, const TCHAR* Name, float Time, double Value)
{
	auto& Curve = Transform.ComponentCurves.FindOrAdd(Name);
	Curve.Path = Transform.Path; Curve.Attribute = Name; Curve.ClassId = 4;
	auto& Key = Curve.Keys.AddDefaulted_GetRef(); Key.Time = Time; Key.Value = static_cast<float>(Value);
	if (Curve.Keys.Num() > 1)
	{
		auto& Previous = Curve.Keys[Curve.Keys.Num() - 2];
		Previous.OutSlope = Key.InSlope = (Key.Value - Previous.Value) / (Key.Time - Previous.Time);
	}
}
}

bool PrepareUnityFbxAnimationClips(FlilToonUnityPackageImportContext& Context)
{
	if (!Context.Options.bImportUnityAnimatorGraphs || !Context.UnityAnimatorSources) { return true; }
	TMap<FString, TSet<int64>> Required;
	auto Need = [&](const FlilToonAnimatorObjectRef& Ref)
	{
		const auto* Entry = Context.EntriesByGuid.FindRef(Ref.Guid);
		if (Ref.IsValid() && Entry && Entry->Extension.Equals(TEXT("fbx"), ESearchCase::IgnoreCase)) { Required.FindOrAdd(Ref.Guid).Add(Ref.FileId); }
	};
	for (const auto& Pair : Context.UnityAnimatorSources->ResolvedControllers)
	{
		for (const auto& State : Pair.Value.States) { Need(State.Motion); }
		for (const auto& Tree : Pair.Value.Trees) { for (const auto& Child : Tree.Children) { Need(Child.Motion); } }
		for (const auto& Layer : Pair.Value.Layers) { for (const auto& Motion : Layer.SyncedMotions) { Need(Motion.Replacement); } }
	}
	// Additive layers subtract a reference pose that may come from an embedded FBX clip.
	for (const auto& Clip : Context.UnityAnimationClips)
	{
		if (Clip.bHasAdditiveReferencePose && Clip.AdditiveReferencePoseClip.IsValid()) { Need({Clip.AdditiveReferencePoseClip.Guid, Clip.AdditiveReferencePoseClip.FileId}); }
	}
	for (const auto& Pair : Required)
	{
		if (GWarn && GWarn->ReceivedUserCancel()) { return false; }
		auto* Entry = Context.EntriesByGuid.FindRef(Pair.Key); if (!Entry) { continue; }
		FUnityYamlRecord Root; Root.Lines = MakeShared<TArray<FString>>(); Entry->MetaText.ParseIntoArrayLines(*Root.Lines); Root.End = Root.Lines->Num(); Root.Level = 0;
		const auto Model = Root.Child(TEXT("ModelImporter")); const auto Animations = Model.Child(TEXT("animations"));
		const bool bBakeAxis = Model.Child(TEXT("meshes")).Bool(TEXT("bakeAxisConversion"));
		const auto Clips = Animations.Array(TEXT("clipAnimations"));
		TMap<int64, TArray<FClipDefinition>> ClipsById;
		const auto* ExplicitNames = Context.ModelExplicitSubassetNamesByGuid.Find(Pair.Key);
		for (const auto& Clip : Clips)
		{
			int64 Id = ParseInt64Value(Clip.Get(TEXT("internalID")), 0); const FString Name = Clip.Get(TEXT("name"));
			if (!Id && ExplicitNames)
			{
				int32 Count = 0;
				for (const auto& Explicit : *ExplicitNames)
				{
					if (!Explicit.Value.bConflict && (!Explicit.Value.bHasClassId || Explicit.Value.ClassId == 74) && Explicit.Value.Name.Equals(Name, ESearchCase::CaseSensitive)) { Id = Explicit.Key; ++Count; }
				}
				if (Count != 1) { Id = 0; }
			}
			if (Id) { ClipsById.FindOrAdd(Id).Add({Clip, Name, Clip.Get(TEXT("takeName")), false}); }
		}
		TArray<uint8> Bytes = Entry->AssetBytes;
		if (Bytes.IsEmpty()) { FFileHelper::LoadFileToArray(Bytes, *Entry->AssetTempFilename); }
		ltu_load_options Options = {}; Options.flags = LTU_LOAD_IGNORE_EMBEDDED | LTU_LOAD_SKIP_SKIN_VERTICES | LTU_LOAD_SKIP_MESH_PARTS;
		ltu_error Error = {}; FUnityFbxScene Scene(ltu_scene_load_memory(Bytes.GetData(), Bytes.Num(), &Options, &Error)); Bytes.Reset();
		if (Clips.IsEmpty() && Scene)
		{
			for (size_t I = 0; I < ltu_scene_animation_count(Scene.Get()); ++I)
			{
				const FString Name = String(ltu_scene_animation_name(Scene.Get(), I)); int64 Id = 0; int32 Count = 0;
				if (ExplicitNames)
				{
					for (const auto& Explicit : *ExplicitNames)
					{
						if (!Explicit.Value.bConflict && (!Explicit.Value.bHasClassId || Explicit.Value.ClassId == 74) && Explicit.Value.Name.Equals(Name, ESearchCase::CaseSensitive)) { Id = Explicit.Key; ++Count; }
					}
				}
				if (Count == 0 && Model.Child(TEXT("meshes")).Int(TEXT("fileIdsGeneration"), INDEX_NONE) == 2)
				{
					// Unity's registered AnimationClip name for an untrimmed default
					// take is its exact take name, using the existing importer hash.
					Id = MakeUnityModelImporterLocalFileId(TEXT("AnimationClip"), Name); Count = 1;
				}
				if (Count == 1 && Id)
				{
					FUnityYamlRecord Empty{Root.Lines, Root.End, Root.End, 0, false};
					ClipsById.FindOrAdd(Id).Add({Empty, Name, Name, true});
				}
			}
		}
		const auto Metadata = ReadUnityRawFbxMetadata(Entry->AssetTempFilename, Entry->AssetHash, ResolveUnityNodeNameCollisionStrategy(Context, *Entry));
		TMap<uint32, const FUnityRawFbxObjectNode*> Nodes;
		if (Metadata.IsSuccess()) { for (const auto& Node : Metadata.Metadata->ObjectNodes) { Nodes.Add(Node.SourceElementId, &Node); } }
		for (int64 Id : Pair.Value)
		{
			if (Context.UnityAnimationClips.ContainsByPredicate([&](const auto& C) { return C.Source == Entry && C.FileId == Id; })) { continue; }
			auto& Clip = Context.UnityAnimationClips.AddDefaulted_GetRef(); Clip.Source = Entry; Clip.FileId = Id; Clip.Name = TEXT("FBX_") + LexToString(Id);
			auto Fail = [&](const FString& Reason) { Clip.bHasUnsupportedSerializedData = true; Clip.ParseWarnings.Add(Reason); };
			const auto* Matches = ClipsById.Find(Id);
			if (!Matches || Matches->Num() != 1) { Fail(TEXT("FBX clip fileID has no unique ModelImporter clip or default-take identity mapping: ") + LexToString(Id)); continue; }
			const auto& Definition = (*Matches)[0]; const auto& Settings = Definition.Settings; Clip.Name = Definition.Name;
			if (!Model.Bool(TEXT("importAnimation"), true)) { Fail(TEXT("ModelImporter disables embedded animation import.")); continue; }
			if (!Scene || !Metadata.IsSuccess()) { Fail(TEXT("FBX animation scene or exact node metadata could not be read: ") + FString(UTF8_TO_TCHAR(Error.description))); continue; }
			int32 Take = INDEX_NONE; const FString TakeName = Definition.TakeName;
			for (size_t I = 0; I < ltu_scene_animation_count(Scene.Get()); ++I)
			{
				if (String(ltu_scene_animation_name(Scene.Get(), I)).Equals(TakeName, ESearchCase::CaseSensitive)) { if (Take != INDEX_NONE) { Take = -2; break; } Take = static_cast<int32>(I); }
			}
			if (Take < 0) { Fail(TEXT("FBX take is missing or ambiguous: ") + TakeName); continue; }
			if (ltu_scene_animation_other_property_count(Scene.Get(), Take)) { Fail(TEXT("FBX take contains unconverted non-TRS animation properties.")); }
			const double Rate = ltu_scene_frame_rate(Scene.Get());
			const double Start = Definition.bWholeTake ? ltu_scene_animation_begin(Scene.Get(), Take) : Settings.Float(TEXT("firstFrame")) / Rate;
			const double Stop = Definition.bWholeTake ? ltu_scene_animation_end(Scene.Get(), Take) : Settings.Float(TEXT("lastFrame")) / Rate;
			if (!FMath::IsFinite(Rate) || Rate <= 0 || !FMath::IsFinite(Start) || !FMath::IsFinite(Stop) || Stop < Start || Start < ltu_scene_animation_begin(Scene.Get(), Take) - 1.e-5 || Stop > ltu_scene_animation_end(Scene.Get(), Take) + 1.e-5)
			{ Fail(TEXT("FBX clip has an invalid take frame interval.")); continue; }
			Clip.SampleRate = static_cast<float>(FMath::Clamp(Rate, 120.0, 240.0)); Clip.LengthSeconds = static_cast<float>(Stop - Start); Clip.bLoopTime = Settings.Bool(TEXT("loopTime"));
			Clip.bLoopBlend = Settings.Bool(TEXT("loopBlend")); Clip.CycleOffset = Settings.Float(TEXT("cycleOffset")); Clip.bMirror = Settings.Bool(TEXT("mirror"));
			Clip.bHasAdditiveReferencePose = Settings.Bool(TEXT("hasAdditiveReferencePose"));
			// The reference frame counts in the take and may lie outside firstFrame..lastFrame.
			const double ReferenceTime = Settings.Float(TEXT("additiveReferencePoseFrame")) / Rate;
			if (Clip.bHasAdditiveReferencePose && (!FMath::IsFinite(ReferenceTime) || ReferenceTime < ltu_scene_animation_begin(Scene.Get(), Take) - 1.e-5 || ReferenceTime > ltu_scene_animation_end(Scene.Get(), Take) + 1.e-5))
			{
				Fail(TEXT("FBX additive reference frame lies outside its take."));
			}
			Clip.FbxSourceUnitsToMeters = ltu_scene_unit_meters(Scene.Get());
			if (!FMath::IsFinite(Clip.FbxSourceUnitsToMeters) || Clip.FbxSourceUnitsToMeters <= 0) { Fail(TEXT("FBX has no valid source unit scale.")); continue; }
			if (Model.Int(TEXT("animationType")) == 3) { Fail(TEXT("Embedded Humanoid FBX tracks retain source transforms; muscle retargeting accuracy is not validated.")); }
			if (Model.Child(TEXT("meshes")).Float(TEXT("globalScale"), 1) != 1 || !Model.Child(TEXT("meshes")).Bool(TEXT("useFileScale"), true)) { Fail(TEXT("FBX animation with overridden ModelImporter unit scale is not validated.")); }
			if (!Settings.Array(TEXT("transformMask")).IsEmpty() || !Settings.Array(TEXT("curves")).IsEmpty()) { Fail(TEXT("FBX clip has unconverted mask or custom-curve settings.")); }
			Clip.bHasEvents = !Settings.Array(TEXT("events")).IsEmpty();
			TArray<FChannel> Channels; TSet<FString> Paths;
			for (size_t I = 0; I < ltu_scene_node_count(Scene.Get()); ++I)
			{
				const auto* Node = ltu_scene_node_at(Scene.Get(), I); const uint32 Groups = ltu_node_animation_groups(Scene.Get(), Take, Node);
				if (!Groups) { continue; }
				const auto* const* Raw = Nodes.Find(ltu_node_element_id(Node));
				if (!Raw || Paths.Contains((*Raw)->RelativePath)) { Fail(TEXT("FBX animation node has no unique source path.")); continue; }
				Paths.Add((*Raw)->RelativePath); Channels.Add({ltu_node_element_id(Node), (*Raw)->RelativePath, Groups});
			}
			const double FrameCount = FMath::CeilToDouble(Clip.LengthSeconds * Clip.SampleRate);
			int64 ScalarChannels = 0;
			for (const auto& Channel : Channels)
			{
				ScalarChannels += ((Channel.Groups & 1) ? 3 : 0) + ((Channel.Groups & 2) ? 4 : 0) + ((Channel.Groups & 4) ? 3 : 0);
			}
			if (FrameCount > 1000000 || ScalarChannels * (FrameCount + 1) > 5000000) { Fail(TEXT("FBX animation exceeds the sampled scalar-key budget.")); continue; }
			const int32 Frames = static_cast<int32>(FrameCount);
			auto Sample = [&](TMap<FString, FUnityAnimationTransformCurveData>& Out, double TakeTime, float Time)
			{
				FUnityFbxScene Evaluated(ltu_scene_evaluate_animation(Scene.Get(), Take, TakeTime, &Error));
				if (!Evaluated) { Fail(TEXT("FBX take evaluation failed: ") + FString(UTF8_TO_TCHAR(Error.description))); Out.Reset(); return false; }
				TMap<uint32, const ltu_node*> EvaluatedNodes;
				for (size_t I = 0; I < ltu_scene_node_count(Evaluated.Get()); ++I) { const auto* Node = ltu_scene_node_at(Evaluated.Get(), I); EvaluatedNodes.Add(ltu_node_element_id(Node), Node); }
				for (const auto& Channel : Channels)
				{
					const auto* Node = EvaluatedNodes.FindRef(Channel.Element); if (!Node) { Fail(TEXT("FBX evaluation lost a source node identity.")); continue; }
					auto Transform = bBakeAxis ? ltu_node_baked_local_transform(Node) : ltu_node_local_transform(Node);
					auto& Curve = Out.FindOrAdd(Channel.Path); Curve.Path = Channel.Path;
					if (Channel.Groups & 2)
					{
						if (const auto* W = Curve.ComponentCurves.Find(TEXT("m_LocalRotation.w")); W && !W->Keys.IsEmpty())
						{
							const double Dot = Curve.ComponentCurves.FindChecked(TEXT("m_LocalRotation.x")).Keys.Last().Value * Transform.rotation.x +
								Curve.ComponentCurves.FindChecked(TEXT("m_LocalRotation.y")).Keys.Last().Value * Transform.rotation.y +
								Curve.ComponentCurves.FindChecked(TEXT("m_LocalRotation.z")).Keys.Last().Value * Transform.rotation.z + W->Keys.Last().Value * Transform.rotation.w;
							if (Dot < 0) { Transform.rotation.x *= -1; Transform.rotation.y *= -1; Transform.rotation.z *= -1; Transform.rotation.w *= -1; }
						}
					}
					if (Channel.Groups & 1) { AddValue(Curve,TEXT("m_LocalPosition.x"),Time,Transform.translation.x*Clip.FbxSourceUnitsToMeters); AddValue(Curve,TEXT("m_LocalPosition.y"),Time,Transform.translation.y*Clip.FbxSourceUnitsToMeters); AddValue(Curve,TEXT("m_LocalPosition.z"),Time,Transform.translation.z*Clip.FbxSourceUnitsToMeters); }
					if (Channel.Groups & 2) { AddValue(Curve,TEXT("m_LocalRotation.x"),Time,Transform.rotation.x); AddValue(Curve,TEXT("m_LocalRotation.y"),Time,Transform.rotation.y); AddValue(Curve,TEXT("m_LocalRotation.z"),Time,Transform.rotation.z); AddValue(Curve,TEXT("m_LocalRotation.w"),Time,Transform.rotation.w); }
					if (Channel.Groups & 4) { AddValue(Curve,TEXT("m_LocalScale.x"),Time,Transform.scale.x); AddValue(Curve,TEXT("m_LocalScale.y"),Time,Transform.scale.y); AddValue(Curve,TEXT("m_LocalScale.z"),Time,Transform.scale.z); }
				}
				return true;
			};
			for (int32 Frame = 0; Frame <= Frames; ++Frame)
			{
				if ((Frame & 31) == 0 && GWarn && GWarn->ReceivedUserCancel()) { return false; }
				const float Time = Frames ? Clip.LengthSeconds * Frame / Frames : 0;
				if (!Sample(Clip.TransformCurvesByPath, Start + Time, Time)) { break; }
			}
			if (Clip.bHasAdditiveReferencePose && !Clip.TransformCurvesByPath.IsEmpty()) { Sample(Clip.FbxAdditiveReferencePose, ReferenceTime, 0); }
		}
	}
	return true;
}
