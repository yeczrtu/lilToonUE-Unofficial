#include "lilToonUnityStateValue.h"
#include "lilToonUnityAnimatorTypes.h"
#include "UObject/UnrealType.h"

namespace
{
FProperty* MaterialField(FlilToonMaterialDefinition& Definition, const FString& Path, void*& Address)
{
	TArray<FString> Parts; Path.ParseIntoArray(Parts, TEXT("."));
	UStruct* Type = FlilToonMaterialDefinition::StaticStruct(); Address = &Definition;
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		auto* Property = FindFProperty<FProperty>(Type, *Parts[I]); if (!Property || Property->ArrayDim != 1) { return nullptr; }
		Address = Property->ContainerPtrToValuePtr<void>(Address);
		if (I + 1 == Parts.Num()) { return Property; }
		auto* Struct = CastField<FStructProperty>(Property); if (!Struct) { return nullptr; } Type = Struct->Struct;
	}
	return nullptr;
}
int32 Axis(uint8 Mask)
{
	for (int32 I = 0; I < 4; ++I) { if (Mask == (1 << I)) { return I; } } return INDEX_NONE;
}
}

void SplitLilToonUnityStateWrite(const FlilToonUnityStateWrite& Write, TArray<FlilToonUnityStateWrite>& Out)
{
	if (Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters)
	{
		for (const auto& Field : Write.MaterialFields) { auto Copy = Write; Copy.MaterialFields = {Field}; Out.Add(MoveTemp(Copy)); }
	}
	else if (Write.Kind == ElilToonUnityStateWriteKind::LocalTransform)
	{
		for (int32 Group = 0; Group < 4; ++Group)
		{
			const uint8 Mask = Group == 0 ? Write.PositionMask : Group == 1 ? Write.RotationMask : Group == 2 ? Write.ScaleMask : Write.EulerMask;
			for (int32 I = 0; I < (Group == 1 ? 4 : 3); ++I)
			{
				if (!(Mask & (1 << I))) { continue; }
				auto Copy = Write; Copy.PositionMask = Copy.RotationMask = Copy.ScaleMask = Copy.EulerMask = 0;
				if (Group == 0) { Copy.PositionMask = 1 << I; } else if (Group == 1) { Copy.RotationMask = 1 << I; }
				else if (Group == 2) { Copy.ScaleMask = 1 << I; } else { Copy.EulerMask = 1 << I; }
				Out.Add(MoveTemp(Copy));
			}
		}
	}
	else { Out.Add(Write); }
}

FString LilToonUnityStateChannelKey(const FlilToonUnityStateWrite& Write)
{
	const FString Field = Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters ? FString::Join(Write.MaterialFields, TEXT("|")) : FString();
	return FString::Printf(TEXT("%d:%s|%d|%d|%d|%d,%d,%d,%d|%d:%s|%s:%lld"), Write.Path.Len(), *Write.Path,
		Write.ClassId, static_cast<int32>(Write.Kind), Write.MaterialIndex, Write.PositionMask, Write.RotationMask, Write.ScaleMask, Write.EulerMask,
		Field.Len(), *Field, *Write.ScriptGuid, Write.ScriptFileId);
}

bool GetLilToonUnityStateScalar(const FlilToonUnityStateWrite& Write, float& Value)
{
	if (Write.Kind == ElilToonUnityStateWriteKind::GameObjectActive || Write.Kind == ElilToonUnityStateWriteKind::RendererEnabled) { Value = Write.bEnabled ? 1 : 0; return true; }
	if (Write.Kind == ElilToonUnityStateWriteKind::LocalTransform)
	{
		if (const int32 I = Axis(Write.PositionMask); I >= 0 && I < 3) { Value = Write.LocalTransform.GetTranslation()[I]; return true; }
		if (const int32 I = Axis(Write.ScaleMask); I >= 0 && I < 3) { Value = Write.LocalTransform.GetScale3D()[I]; return true; }
		if (const int32 I = Axis(Write.EulerMask); I >= 0 && I < 3) { Value = Write.LocalEulerAngles[I]; return true; }
		if (const int32 I = Axis(Write.RotationMask); I >= 0)
		{
			const auto Q = Write.LocalTransform.GetRotation(); const double Values[] = {Q.X, Q.Y, Q.Z, Q.W}; Value = Values[I]; return true;
		}
	}
	if (Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters && Write.MaterialFields.Num() == 1)
	{
		void* Address = nullptr;
		auto* Property = MaterialField(const_cast<FlilToonMaterialDefinition&>(Write.MaterialValues), Write.MaterialFields[0], Address);
		if (auto* Bool = CastField<FBoolProperty>(Property)) { Value = Bool->GetPropertyValue(Address) ? 1 : 0; return true; }
		if (auto* Number = CastField<FNumericProperty>(Property))
		{
			Value = Number->IsFloatingPoint() ? Number->GetFloatingPointPropertyValue(Address) : Number->GetSignedIntPropertyValue(Address); return true;
		}
	}
	return false;
}

bool SetLilToonUnityStateScalar(FlilToonUnityStateWrite& Write, float Value)
{
	if (!FMath::IsFinite(Value)) { return false; }
	if (Write.Kind == ElilToonUnityStateWriteKind::GameObjectActive || Write.Kind == ElilToonUnityStateWriteKind::RendererEnabled) { Write.bEnabled = Value != 0; return true; }
	if (Write.Kind == ElilToonUnityStateWriteKind::LocalTransform)
	{
		if (const int32 I = Axis(Write.PositionMask); I >= 0 && I < 3) { auto V = Write.LocalTransform.GetTranslation(); V[I] = Value; Write.LocalTransform.SetTranslation(V); return true; }
		if (const int32 I = Axis(Write.ScaleMask); I >= 0 && I < 3) { auto V = Write.LocalTransform.GetScale3D(); V[I] = Value; Write.LocalTransform.SetScale3D(V); return true; }
		if (const int32 I = Axis(Write.EulerMask); I >= 0 && I < 3) { Write.LocalEulerAngles[I] = Value; return true; }
		if (const int32 I = Axis(Write.RotationMask); I >= 0)
		{
			auto Q = Write.LocalTransform.GetRotation(); double* Values[] = {&Q.X, &Q.Y, &Q.Z, &Q.W}; *Values[I] = Value; Write.LocalTransform.SetRotation(Q); return true;
		}
	}
	if (Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters && Write.MaterialFields.Num() == 1)
	{
		void* Address = nullptr; auto* Property = MaterialField(Write.MaterialValues, Write.MaterialFields[0], Address);
		if (auto* Bool = CastField<FBoolProperty>(Property)) { Bool->SetPropertyValue(Address, Value != 0); return true; }
		if (auto* Number = CastField<FNumericProperty>(Property))
		{
			if (Number->IsFloatingPoint()) { Number->SetFloatingPointPropertyValue(Address, Value); }
			else { Number->SetIntPropertyValue(Address, static_cast<int64>(Value)); } return true;
		}
	}
	return false;
}

TArray<FlilToonUnityStateWrite> CombineLilToonUnityStateWrites(const TArray<FlilToonUnityStateWrite>& Writes)
{
	TArray<FlilToonUnityStateWrite> Out; TLilToonAnimatorNameMap<int32> Groups;
	for (const auto& Write : Writes)
	{
		auto Identity = Write; Identity.PositionMask = Identity.RotationMask = Identity.ScaleMask = Identity.EulerMask = 0; Identity.MaterialFields.Reset();
		const FString Key = LilToonUnityStateChannelKey(Identity); const auto* Index = Groups.Find(Key);
		if (!Index)
		{
			Groups.Add(Key, Out.Num()); Out.Add(Write);
			if (Write.Kind == ElilToonUnityStateWriteKind::LocalTransform) { Out.Last().Property = TEXT("LocalTransform"); }
			else if (Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters) { Out.Last().Property = TEXT("material"); }
			continue;
		}
		auto& Target = Out[*Index];
		if (Write.Kind == ElilToonUnityStateWriteKind::LocalTransform)
		{
			FVector P = Target.LocalTransform.GetTranslation(), S = Target.LocalTransform.GetScale3D(); FQuat Q = Target.LocalTransform.GetRotation();
			const auto SQ = Write.LocalTransform.GetRotation(); const double SourceQ[] = {SQ.X, SQ.Y, SQ.Z, SQ.W}; double* TargetQ[] = {&Q.X, &Q.Y, &Q.Z, &Q.W};
			for (int32 I = 0; I < 4; ++I)
			{
				if (Write.RotationMask & (1 << I)) { *TargetQ[I] = SourceQ[I]; }
				if (I >= 3) { continue; }
				if (Write.PositionMask & (1 << I)) { P[I] = Write.LocalTransform.GetTranslation()[I]; }
				if (Write.ScaleMask & (1 << I)) { S[I] = Write.LocalTransform.GetScale3D()[I]; }
				if (Write.EulerMask & (1 << I)) { Target.LocalEulerAngles[I] = Write.LocalEulerAngles[I]; }
			}
			Target.LocalTransform = FTransform(Q, P, S); Target.PositionMask |= Write.PositionMask; Target.RotationMask |= Write.RotationMask;
			Target.ScaleMask |= Write.ScaleMask; Target.EulerMask |= Write.EulerMask;
		}
		else if (Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters)
		{
			for (const auto& Field : Write.MaterialFields)
			{
				void* Destination = nullptr; void* Source = nullptr;
				auto* D = MaterialField(Target.MaterialValues, Field, Destination);
				auto* S = MaterialField(const_cast<FlilToonMaterialDefinition&>(Write.MaterialValues), Field, Source);
				if (D && D == S) { D->CopyCompleteValue(Destination, Source); Target.MaterialFields.AddUnique(Field); }
			}
		}
		else { Target = Write; }
	}
	Out.StableSort([](const auto& A, const auto& B)
	{
		auto Order = [](ElilToonUnityStateWriteKind Kind) { return Kind == ElilToonUnityStateWriteKind::MaterialReference ? 1 : Kind == ElilToonUnityStateWriteKind::MaterialParameters ? 2 : 0; };
		return Order(A.Kind) < Order(B.Kind);
	});
	return Out;
}
