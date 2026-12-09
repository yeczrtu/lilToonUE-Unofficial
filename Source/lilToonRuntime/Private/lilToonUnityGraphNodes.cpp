#include "lilToonUnityGraphNodes.h"
#include "Animation/AnimInstanceProxy.h"
#include "AnimationRuntime.h"
#include "Animation/AttributesRuntime.h"
#include "lilToonUnityAnimInstance.h"

namespace LilToonLayerComposePrivate
{
FQuat RemoveReferenceContribution(FQuat Value, const FQuat& Reference, double Presence)
{
 if (Presence >= 1.0 - UE_DOUBLE_SMALL_NUMBER) { return Value; }
 if ((Value | Reference) < 0) { Value = Value * -1; }
 const double Missing = 1 - Presence, Dot = FMath::Clamp(Value | Reference, 0.0, 1.0);
 const double Magnitude = Missing * Dot + FMath::Sqrt(FMath::Max(0.0, Presence * Presence - Missing * Missing * (1 - Dot * Dot)));
 return (Value * Magnitude + Reference * -Missing).GetNormalized();
}
// Unity's additive weighting: the vector part scaled by the weight, w kept, renormalized.
FQuat WeightUnityQuaternion(FQuat Delta, double Weight)
{
 if (Delta.W < 0) { Delta = Delta * -1.0; }
 return FQuat(Delta.X * Weight, Delta.Y * Weight, Delta.Z * Weight, Delta.W).GetNormalized();
}
}

void FAnimSubsystem_lilToonUnityParameters::OnPostUpdate_GameThread(FAnimSubsystemUpdateContext& Context) const
{
 if (auto* Instance = Cast<UlilToonUnityAnimInstance>(Context.AnimInstance)) { Instance->CaptureParameterSnapshot(); }
}

void FAnimNode_lilToonUnityLayerCompose::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{ FAnimNode_Base::Initialize_AnyThread(Context); BasePose.Initialize(Context); LayerPose.Initialize(Context); }
void FAnimNode_lilToonUnityLayerCompose::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
 BasePose.CacheBones(Context); LayerPose.CacheBones(Context);
 const auto& Container = Context.AnimInstanceProxy->GetRequiredBones();
 CachedBones.SetNum(Profiles.Num());
 for (int32 I = 0; I < Profiles.Num(); ++I)
 {
  CachedBones[I].Reset();
  for (const auto& Bone : Profiles[I].Bones)
  {
   const int32 MeshIndex = Container.GetPoseBoneIndexForBoneName(Bone.Bone);
   if (MeshIndex == INDEX_NONE) { continue; }
   const auto Index = Container.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIndex));
   if (Index != INDEX_NONE) { CachedBones[I].Add({Index.GetInt(), Bone.Channels}); }
  }
 }
 CachedMask.Init(1.f, Container.GetCompactPoseNumBones());
 if (Mask) for (int32 I = 0; I < CachedMask.Num(); ++I) { CachedMask[I] = Mask->GetBoneBlendScale(Container.GetSkeletonIndex(FCompactPoseBoneIndex(I))); }
 RootMotionMaskWeight = 0;
 for (const auto& Profile : CachedBones) for (const auto& Bone : Profile) if (Bone.Index == 0 && (Bone.Channels & 3)) { RootMotionMaskWeight = CachedMask[0]; }
}
void FAnimNode_lilToonUnityLayerCompose::Update_AnyThread(const FAnimationUpdateContext& Context)
{
 GetEvaluateGraphExposedInputs().Execute(Context); const float Alpha = FMath::Clamp(Weight, 0.f, 1.f);
 // Unity additive layer sequences carry no root trajectory: the layer must not take the base's root motion away.
 const float LayerRootMotion = bAdditive && bUnityAdditiveDelta ? 0.f : RootMotionMaskWeight;
 BasePose.Update(Context.FractionalWeightAndRootMotion(1.f, 1.f - Alpha * LayerRootMotion));
 if (FAnimWeight::IsRelevant(Alpha)) { LayerPose.Update(Context.FractionalWeightAndRootMotion(Alpha, LayerRootMotion)); }
}
void FAnimNode_lilToonUnityLayerCompose::Evaluate_AnyThread(FPoseContext& Output)
{
 BasePose.Evaluate(Output); const float Alpha = FMath::Clamp(Weight, 0.f, 1.f); if (!FAnimWeight::IsRelevant(Alpha)) { return; }
 FPoseContext Layer(Output); LayerPose.Evaluate(Layer);
 const auto& Container = Output.Pose.GetBoneContainer();
 TMap<FName, float> CurveCoverage;
 TArray<FVector3f, TInlineAllocator<256>> Coverage; Coverage.Init(FVector3f::ZeroVector, Output.Pose.GetNumBones());
 for (int32 ProfileIndex = 0; ProfileIndex < Profiles.Num(); ++ProfileIndex)
 {
  const auto& Profile = Profiles[ProfileIndex];
  const float Presence = FMath::Clamp(Layer.Curve.Get(Profile.Curve), 0.f, 1.f); if (Presence <= 0) { continue; }
  for (FName Curve : Profile.Curves) { CurveCoverage.FindOrAdd(Curve) += Presence; }
  for (const auto& Bone : CachedBones[ProfileIndex])
  {
   auto& Value = Coverage[Bone.Index];
   if (Bone.Channels & 1) { Value.X += Presence; } if (Bone.Channels & 2) { Value.Y += Presence; } if (Bone.Channels & 4) { Value.Z += Presence; }
  }
 }
 TArray<float, TInlineAllocator<256>> AttributeWeights; AttributeWeights.Init(0, Output.Pose.GetNumBones());
 for (const auto Bone : Output.Pose.ForEachBoneIndex())
 {
  const float Scale = Alpha * CachedMask[Bone.GetInt()];
  const auto C = Coverage[Bone.GetInt()]; auto& Base = Output.Pose[Bone]; const auto& Value = Layer.Pose[Bone]; const auto& Ref = Container.GetRefPoseTransform(Bone);
  const float T = Scale * FMath::Clamp(C.X, 0.f, 1.f), R = Scale * FMath::Clamp(C.Y, 0.f, 1.f), S = Scale * FMath::Clamp(C.Z, 0.f, 1.f);
  AttributeWeights[Bone.GetInt()] = FMath::Max3(T, R, S);
  if (bAdditive && bUnityAdditiveDelta)
  {
   if (T > 0) { Base.AddToTranslation((Value.GetTranslation() - Ref.GetTranslation()) * Scale); }
   if (R > 0) { Base.SetRotation((Base.GetRotation() * LilToonLayerComposePrivate::WeightUnityQuaternion(Ref.GetRotation().Inverse() * Value.GetRotation(), Scale)).GetNormalized()); }
   if (S > 0) { Base.SetScale3D(Base.GetScale3D() + (Value.GetScale3D() - Ref.GetScale3D()) * Scale); }
  }
  else if (bAdditive)
  {
   if (T > 0) { Base.AddToTranslation((Value.GetTranslation() - Ref.GetTranslation()) * Scale); }
   if (R > 0) { Base.SetRotation((FQuat::FastLerp(FQuat::Identity, Value.GetRotation() * Ref.GetRotation().Inverse(), Scale) * Base.GetRotation()).GetNormalized()); }
   if (S > 0) { Base.SetScale3D(Base.GetScale3D() * FMath::Lerp(FVector::OneVector, Value.GetScale3D() * Ref.GetSafeScaleReciprocal(Ref.GetScale3D()), Scale)); }
  }
  else
  {
   // Missing tracks already contributed reference pose in the upstream native
   // blend. Remove that contribution instead of multiplying presence twice.
   if (T > 0) { Base.SetTranslation(Base.GetTranslation() * (1 - T) + (Value.GetTranslation() - Ref.GetTranslation() * (1 - FMath::Clamp(C.X, 0.f, 1.f))) * Scale); }
   if (R > 0)
   {
    const FQuat Authored = LilToonLayerComposePrivate::RemoveReferenceContribution(Value.GetRotation(), Ref.GetRotation(), FMath::Clamp<double>(C.Y, 0, 1));
    Base.SetRotation(FQuat::FastLerp(Base.GetRotation(), Authored, R).GetNormalized());
   }
   if (S > 0) { Base.SetScale3D(Base.GetScale3D() * (1 - S) + (Value.GetScale3D() - Ref.GetScale3D() * (1 - FMath::Clamp(C.Z, 0.f, 1.f))) * Scale); }
  }
 }
 UE::Anim::FStackAttributeContainer Attributes;
 UE::Anim::Attributes::BlendAttributesPerBone(Output.CustomAttributes, Layer.CustomAttributes, AttributeWeights, Attributes);
 Output.CustomAttributes = MoveTemp(Attributes);
 Layer.Curve.ForEachElement([&](const UE::Anim::FCurveElement& Element)
 {
  if (Element.Name.ToString().StartsWith(TEXT("__UnityWrite_"))) { return; }
  const float Base = Output.Curve.Get(Element.Name);
  const float Presence = FMath::Clamp(CurveCoverage.FindRef(Element.Name), 0.f, 1.f);
  if (Presence > 0) { Output.Curve.Set(Element.Name, bAdditive ? Base + Element.Value * Alpha : Base * (1 - Alpha * Presence) + Element.Value * Alpha); }
 });
}
void FAnimNode_lilToonUnityLayerCompose::GatherDebugData(FNodeDebugData& DebugData)
{ DebugData.AddDebugItem(DebugData.GetNodeName(this)); BasePose.GatherDebugData(DebugData.BranchFlow(1.f)); LayerPose.GatherDebugData(DebugData.BranchFlow(Weight)); }
