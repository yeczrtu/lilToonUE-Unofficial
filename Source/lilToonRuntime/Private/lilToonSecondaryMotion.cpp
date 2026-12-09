#include "lilToonSecondaryMotion.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/DataValidation.h"
#include "Misc/SecureHash.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonSecondaryMotion, Log, All);

#define LOCTEXT_NAMESPACE "lilToonSecondaryMotion"

float FlilToonSecondaryMotionScalar::Evaluate(FName Bone, float NormalizedDepth, float NormalizedLength) const
{
	if (const float* Override = PerBone.Find(Bone)) { return *Override; }
	if (!bUseCurve) { return Value; }
	const float Position = Domain == ElilToonSecondaryMotionCurveDomain::NormalizedDepth ? NormalizedDepth : NormalizedLength;
	return Value * Curve.GetRichCurveConst()->Eval(Position, 1.f);
}

bool FlilToonSecondaryMotionScalar::IsFinite() const
{
	if (!FMath::IsFinite(Value)) { return false; }
	for (const TPair<FName, float>& Pair : PerBone)
	{
		if (!FMath::IsFinite(Pair.Value)) { return false; }
	}
	for (const FRichCurveKey& Key : Curve.GetRichCurveConst()->GetConstRefOfKeys())
	{
		if (!FMath::IsFinite(Key.Time) || !FMath::IsFinite(Key.Value)) { return false; }
	}
	return true;
}

FlilToonSecondaryMotionParameters::FlilToonSecondaryMotionParameters()
	: RestoreFrequencyHz(2.f)
	, RestoreDampingRatio(0.5f)
	, AirDampingHz(0.f)
	, GravityScale(0.f)
	, InertiaAmount(1.f)
	, DirectionalFollow(1.f)
	, CollisionRadiusCm(0.f)
	, AngleLimitDeg(0.f)
	, AngleLimitDeg2(0.f)
	, AngleLimitStiffnessHz(30.f)
	, Friction(0.f)
	, MaxStretchRatio(0.f)
{
}

bool FlilToonSecondaryMotionParameters::IsFinite() const
{
	for (const FlilToonSecondaryMotionScalar* Scalar : {&RestoreFrequencyHz, &RestoreDampingRatio, &AirDampingHz, &GravityScale,
		&InertiaAmount, &DirectionalFollow, &CollisionRadiusCm, &AngleLimitDeg, &AngleLimitDeg2, &AngleLimitStiffnessHz,
		&Friction, &MaxStretchRatio})
	{
		if (!Scalar->IsFinite()) { return false; }
	}
	return !GravityDirection.ContainsNaN() && !AngleLimitFrame.ContainsNaN();
}

const FlilToonSecondaryMotionChainBone* FlilToonSecondaryMotionChain::FindBone(FName Bone) const
{
	return Bones.FindByPredicate([Bone](const FlilToonSecondaryMotionChainBone& Element) { return Element.Bone == Bone; });
}

const FSoftObjectPath& UlilToonSecondaryMotionAsset::GetGeneratedPostProcess(ElilToonSecondaryMotionConverter Converter) const
{
	return Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics ? GeneratedKawaiiPhysicsAnimBlueprint : GeneratedPostProcessAnimBlueprint;
}

FSoftObjectPath& UlilToonSecondaryMotionAsset::GetGeneratedPostProcess(ElilToonSecondaryMotionConverter Converter)
{
	return Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics ? GeneratedKawaiiPhysicsAnimBlueprint : GeneratedPostProcessAnimBlueprint;
}

const FlilToonSecondaryMotionChain* UlilToonSecondaryMotionAsset::FindChain(FName Name) const
{
	return Chains.FindByPredicate([Name](const FlilToonSecondaryMotionChain& Chain) { return Chain.Name == Name; });
}

const FlilToonSecondaryMotionCollider* UlilToonSecondaryMotionAsset::FindCollider(FName Id) const
{
	return Colliders.FindByPredicate([Id](const FlilToonSecondaryMotionCollider& Collider) { return Collider.Id == Id; });
}

const FlilToonSecondaryMotionSource* UlilToonSecondaryMotionAsset::FindSource(int32 Index) const
{
	return Sources.IsValidIndex(Index) ? &Sources[Index] : nullptr;
}

FString UlilToonSecondaryMotionAsset::ComputeContentHash() const
{
	// Exported property text is stable for identical values, so it hashes the authored
	// content without a hand-written serializer that would drift from the structs.
	FString Text = Skeleton.ToString();
	for (const TSoftObjectPtr<USkeletalMesh>& Mesh : TargetMeshes) { Text += TEXT("|") + Mesh.ToString(); }
	auto Append = [&Text](UScriptStruct* Struct, const void* Data)
	{
		Text += TEXT("|");
		Struct->ExportText(Text, Data, nullptr, nullptr, PPF_None, nullptr);
	};
	for (const FlilToonSecondaryMotionChain& Chain : Chains) { Append(FlilToonSecondaryMotionChain::StaticStruct(), &Chain); }
	for (const FlilToonSecondaryMotionCollider& Collider : Colliders) { Append(FlilToonSecondaryMotionCollider::StaticStruct(), &Collider); }
	for (const FlilToonSecondaryMotionLink& Link : Links) { Append(FlilToonSecondaryMotionLink::StaticStruct(), &Link); }
	return FMD5::HashAnsiString(*Text);
}

bool UlilToonSecondaryMotionAsset::HasUserEdits() const
{
	return !ImportedContentHash.IsEmpty() && ComputeContentHash() != ImportedContentHash;
}

bool UlilToonSecondaryMotionAsset::Validate(TArray<FText>& OutErrors) const
{
	const int32 InitialErrors = OutErrors.Num();
	auto Error = [&OutErrors](FText Text) { OutErrors.Add(MoveTemp(Text)); };
	auto ValidSource = [this](int32 Index) { return Index == INDEX_NONE || Sources.IsValidIndex(Index); };

	if (SchemaVersion > CurrentSchemaVersion)
	{
		Error(FText::Format(LOCTEXT("NewerSchema", "Schema version {0} is newer than this plugin supports ({1})."), SchemaVersion, CurrentSchemaVersion));
	}

	TSet<FName> ColliderIds;
	for (const FlilToonSecondaryMotionCollider& Collider : Colliders)
	{
		const FText Id = FText::FromName(Collider.Id);
		if (Collider.Id.IsNone()) { Error(LOCTEXT("ColliderNoId", "A collider has no Id.")); }
		else if (ColliderIds.Contains(Collider.Id)) { Error(FText::Format(LOCTEXT("ColliderDuplicate", "Collider Id {0} is used more than once."), Id)); }
		ColliderIds.Add(Collider.Id);
		if (Collider.Bone.IsNone()) { Error(FText::Format(LOCTEXT("ColliderNoBone", "Collider {0} has no bone."), Id)); }
		if (Collider.bInside && Collider.Shape == ElilToonSecondaryMotionColliderShape::Plane)
		{
			Error(FText::Format(LOCTEXT("ColliderInsidePlane", "Collider {0} is a plane and cannot keep chains inside."), Id));
		}
		if (Collider.LocalTransform.ContainsNaN() || !FMath::IsFinite(Collider.RadiusCm) || !FMath::IsFinite(Collider.Radius2Cm)
			|| !FMath::IsFinite(Collider.LengthCm) || Collider.BoxExtentCm.ContainsNaN()
			|| Collider.RadiusCm < 0.f || Collider.Radius2Cm < 0.f || Collider.LengthCm < 0.f)
		{
			Error(FText::Format(LOCTEXT("ColliderValues", "Collider {0} has a negative or non-finite size or transform."), Id));
		}
		if (!ValidSource(Collider.SourceIndex)) { Error(FText::Format(LOCTEXT("ColliderSource", "Collider {0} refers to a missing source."), Id)); }
	}

	// One simulated element per bone: a bone that two chains would both move is ambiguous.
	TMap<FName, FName> SimulatedBy;
	TSet<FName> ChainNames;
	for (const FlilToonSecondaryMotionChain& Chain : Chains)
	{
		const FText Name = FText::FromName(Chain.Name);
		if (Chain.Name.IsNone()) { Error(LOCTEXT("ChainNoName", "A chain has no name.")); }
		else if (ChainNames.Contains(Chain.Name)) { Error(FText::Format(LOCTEXT("ChainDuplicate", "Chain name {0} is used more than once."), Name)); }
		ChainNames.Add(Chain.Name);
		if (Chain.RootBone.IsNone()) { Error(FText::Format(LOCTEXT("ChainNoRoot", "Chain {0} has no root bone."), Name)); }
		if (Chain.Bones.IsEmpty() || Chain.Bones[0].Bone != Chain.RootBone || !Chain.Bones[0].Parent.IsNone())
		{
			Error(FText::Format(LOCTEXT("ChainRootFirst", "Chain {0} must list its root bone first, without a parent."), Name));
		}
		TSet<FName> Seen;
		for (int32 Index = 0; Index < Chain.Bones.Num(); ++Index)
		{
			const FlilToonSecondaryMotionChainBone& Element = Chain.Bones[Index];
			const FText Bone = FText::FromName(Element.Bone);
			if (Element.Bone.IsNone() || Seen.Contains(Element.Bone))
			{
				Error(FText::Format(LOCTEXT("ChainBoneName", "Chain {0} has an empty or repeated element {1}."), Name, Bone));
			}
			if (Index > 0 && !Seen.Contains(Element.Parent))
			{
				Error(FText::Format(LOCTEXT("ChainBoneOrder", "Element {1} of chain {0} must come after its parent."), Name, Bone));
			}
			if (Element.bVirtualTip && (Index == 0 || Element.TipOffsetCm.ContainsNaN()))
			{
				Error(FText::Format(LOCTEXT("ChainTip", "Virtual tip {1} of chain {0} needs a parent and a finite offset."), Name, Bone));
			}
			if (!FMath::IsFinite(Element.NormalizedDepth) || !FMath::IsFinite(Element.NormalizedLength))
			{
				Error(FText::Format(LOCTEXT("ChainPosition", "Element {1} of chain {0} has a non-finite chain position."), Name, Bone));
			}
			if (Index > 0 && !Element.bVirtualTip)
			{
				if (const FName* Other = SimulatedBy.Find(Element.Bone))
				{
					Error(FText::Format(LOCTEXT("ChainOverlap", "Bone {0} is simulated by both chain {1} and chain {2}."), Bone, FText::FromName(*Other), Name));
				}
				SimulatedBy.Add(Element.Bone, Chain.Name);
			}
			Seen.Add(Element.Bone);
		}
		if (!Chain.Parameters.IsFinite() || Chain.Parameters.GravityDirection.IsNearlyZero())
		{
			Error(FText::Format(LOCTEXT("ChainParameters", "Chain {0} has non-finite parameters or no gravity direction."), Name));
		}
		for (const FName Id : Chain.Colliders)
		{
			const FlilToonSecondaryMotionCollider* Collider = FindCollider(Id);
			if (!Collider || Collider->bInside)
			{
				Error(FText::Format(LOCTEXT("ChainCollider", "Chain {0} lists {1}, which is not an outside collider."), Name, FText::FromName(Id)));
			}
		}
		for (const FName Id : Chain.InsideColliders)
		{
			const FlilToonSecondaryMotionCollider* Collider = FindCollider(Id);
			if (!Collider || !Collider->bInside)
			{
				Error(FText::Format(LOCTEXT("ChainInsideCollider", "Chain {0} lists {1}, which is not an inside collider."), Name, FText::FromName(Id)));
			}
		}
		if (!ValidSource(Chain.SourceIndex)) { Error(FText::Format(LOCTEXT("ChainSource", "Chain {0} refers to a missing source."), Name)); }
	}

	// A root that another chain moves would need two particles on one bone.
	for (const FlilToonSecondaryMotionChain& Chain : Chains)
	{
		if (const FName* Other = SimulatedBy.Find(Chain.RootBone); Other && *Other != Chain.Name)
		{
			Error(FText::Format(LOCTEXT("ChainNestedRoot", "Root bone {0} of chain {1} is simulated by chain {2}."),
				FText::FromName(Chain.RootBone), FText::FromName(Chain.Name), FText::FromName(*Other)));
		}
	}

	auto IsChainElement = [this](FName Bone)
	{
		return Chains.ContainsByPredicate([Bone](const FlilToonSecondaryMotionChain& Chain) { return Chain.FindBone(Bone) != nullptr; });
	};
	for (const FlilToonSecondaryMotionLink& Link : Links)
	{
		if (!IsChainElement(Link.BoneA) || !IsChainElement(Link.BoneB) || Link.BoneA == Link.BoneB)
		{
			Error(FText::Format(LOCTEXT("LinkBones", "Link {0} - {1} must join two different chain elements."), FText::FromName(Link.BoneA), FText::FromName(Link.BoneB)));
		}
		if (!FMath::IsFinite(Link.StiffnessHz) || !FMath::IsFinite(Link.DampingRatio) || !FMath::IsFinite(Link.LengthMultiplier)
			|| !ValidSource(Link.SourceIndex))
		{
			Error(FText::Format(LOCTEXT("LinkValues", "Link {0} - {1} has non-finite values or a missing source."), FText::FromName(Link.BoneA), FText::FromName(Link.BoneB)));
		}
	}
	for (const FlilToonSecondaryMotionUnsupported& Item : Unsupported)
	{
		if (!ValidSource(Item.SourceIndex)) { Error(LOCTEXT("UnsupportedSource", "An unsupported-feature entry refers to a missing source.")); }
	}
	return OutErrors.Num() == InitialErrors;
}

void UlilToonSecondaryMotionAsset::PostLoad()
{
	Super::PostLoad();
	// Version 1 is the first schema; future migrations go here, oldest first.
	if (SchemaVersion > CurrentSchemaVersion)
	{
		UE_LOG(LoglilToonSecondaryMotion, Warning, TEXT("%s was saved with secondary motion schema %d; this plugin supports %d."),
			*GetPathName(), SchemaVersion, CurrentSchemaVersion);
	}
	else if (SchemaVersion < CurrentSchemaVersion)
	{
		SchemaVersion = CurrentSchemaVersion;
	}
}

#if WITH_EDITOR
EDataValidationResult UlilToonSecondaryMotionAsset::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	TArray<FText> Errors;
	if (!Validate(Errors))
	{
		for (const FText& Text : Errors) { Context.AddError(Text); }
		Result = EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

#undef LOCTEXT_NAMESPACE
