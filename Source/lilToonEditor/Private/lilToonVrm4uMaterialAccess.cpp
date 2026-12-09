#include "lilToonVrm4uMaterialAccess.h"

#include "Engine/Texture.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialParameters.h"

namespace lilToon::Vrm4u
{
namespace
{
TSet<FName> CollectNames(const UMaterialInterface& Material, EMaterialParameterType Type)
{
	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Parameters;
	Material.GetAllParametersOfType(Type, Parameters);
	TSet<FName> Names;
	for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
	{
		if (Pair.Key.Association == GlobalParameter) { Names.Add(Pair.Key.Name); }
	}
	return Names;
}
}

FParameterTable::FParameterTable(const UMaterialInterface& Material)
{
	const TSet<FName> Scalars = CollectNames(Material, EMaterialParameterType::Scalar);
	const TSet<FName> Vectors = CollectNames(Material, EMaterialParameterType::Vector);
	const TSet<FName> Textures = CollectNames(Material, EMaterialParameterType::Texture);
	const TSet<FName> Switches = CollectNames(Material, EMaterialParameterType::StaticSwitch);
	Exposed = Scalars.Union(Vectors).Union(Textures).Union(Switches);
	for (int32 Index = 0; Index < static_cast<int32>(EParam::Count); ++Index)
	{
		const FParamSpec& Spec = GetParamSpec(static_cast<EParam>(Index));
		FEntry& Entry = Entries[Index];
		for (const FName Name : Spec.Candidates)
		{
			bool bFound = false;
			switch (Spec.Type)
			{
			case EParamType::Scalar: bFound = Scalars.Contains(Name); break;
			case EParamType::Vector: bFound = Vectors.Contains(Name); break;
			case EParamType::Texture: bFound = Textures.Contains(Name); break;
			case EParamType::Bool:
				Entry.bStaticSwitch = Switches.Contains(Name);
				bFound = Entry.bStaticSwitch || Scalars.Contains(Name);
				break;
			}
			if (bFound)
			{
				Entry.Info = FMaterialParameterInfo(Name);
				Entry.bFound = true;
				break;
			}
		}
	}
}

FMaterialReader::FMaterialReader(const UMaterialInstance& InMaterial)
	: Material(InMaterial)
	, Table(InMaterial)
{
}

void FMaterialReader::MarkRead(EParam Param)
{
	// Every candidate counts as read, so a legacy name the importer also wrote is not reported.
	for (const FName Name : GetParamSpec(Param).Candidates) { ReadNames.Add(Name); }
}

float FMaterialReader::Scalar(EParam Param, float Default)
{
	MarkRead(Param);
	float Value = Default;
	if (Table.Has(Param)) { Material.GetScalarParameterValue(FHashedMaterialParameterInfo(Table.GetInfo(Param)), Value); }
	return FMath::IsFinite(Value) ? Value : Default;
}

FLinearColor FMaterialReader::Vector(EParam Param, const FLinearColor& Default)
{
	MarkRead(Param);
	FLinearColor Value = Default;
	if (Table.Has(Param)) { Material.GetVectorParameterValue(FHashedMaterialParameterInfo(Table.GetInfo(Param)), Value); }
	for (int32 Channel = 0; Channel < 4; ++Channel) { if (!FMath::IsFinite(Value.Component(Channel))) { return Default; } }
	return Value;
}

UTexture* FMaterialReader::Texture(EParam Param)
{
	MarkRead(Param);
	UTexture* Value = nullptr;
	if (Table.Has(Param)) { Material.GetTextureParameterValue(FHashedMaterialParameterInfo(Table.GetInfo(Param)), Value); }
	if (Value && IsContent(Value))
	{
		// A lilToon output must not reference VRM4U content, even for a real texture.
		const EPlaceholder Placeholder = ClassifyPlaceholder(*Value);
		if (Placeholder == EPlaceholder::None) { SkippedVrm4uTextures.AddUnique(FString::Printf(TEXT("%s = %s"), *Table.GetInfo(Param).Name.ToString(), *Value->GetPathName())); }
		else { Placeholders.Add(Param, Placeholder); }
		return nullptr;
	}
	return Value;
}

bool FMaterialReader::Bool(EParam Param, bool Default)
{
	MarkRead(Param);
	if (!Table.Has(Param)) { return Default; }
	const FHashedMaterialParameterInfo Info(Table.GetInfo(Param));
	if (Table.IsStaticSwitch(Param))
	{
		bool Value = Default;
		FGuid Guid;
		Material.GetStaticSwitchParameterValue(Info, Value, Guid);
		return Value;
	}
	float Value = Default ? 1.0f : 0.0f;
	Material.GetScalarParameterValue(Info, Value);
	return Value > 0.5f;
}

TArray<FString> FMaterialReader::GetUnreadOverrides() const
{
	TArray<FString> Unread;
	auto Consider = [this, &Unread](const FMaterialParameterInfo& Info, const FString& Value)
	{
		if (Info.Association != GlobalParameter || !Table.Exposes(Info.Name) || ReadNames.Contains(Info.Name) || IsIgnoredOverride(Info.Name)) { return; }
		Unread.Add(FString::Printf(TEXT("%s = %s"), *Info.Name.ToString(), *Value));
	};
	for (const FScalarParameterValue& Value : Material.ScalarParameterValues) { Consider(Value.ParameterInfo, FString::SanitizeFloat(Value.ParameterValue)); }
	for (const FVectorParameterValue& Value : Material.VectorParameterValues) { Consider(Value.ParameterInfo, Value.ParameterValue.ToString()); }
	for (const FTextureParameterValue& Value : Material.TextureParameterValues)
	{
		// Placeholders and empty slots are VRM4U's way of leaving a feature off.
		if (!Value.ParameterValue || ClassifyPlaceholder(*Value.ParameterValue) != EPlaceholder::None) { continue; }
		Consider(Value.ParameterInfo, Value.ParameterValue->GetPathName());
	}
	for (const FStaticSwitchParameter& Value : Material.GetStaticParameters().StaticSwitchParameters)
	{
		if (Value.bOverride) { Consider(Value.ParameterInfo, Value.Value ? TEXT("true") : TEXT("false")); }
	}
	Unread.Sort();
	return Unread;
}

FMaterialWriter::FMaterialWriter(UMaterialInstanceConstant& InMaterial)
	: Material(InMaterial)
	, Table(InMaterial)
{
}

bool FMaterialWriter::Check(EParam Param)
{
	if (Table.Has(Param)) { return true; }
	Missing.AddUnique(GetParamSpec(Param).Candidates[0].ToString());
	return false;
}

void FMaterialWriter::Scalar(EParam Param, float Value)
{
	if (Check(Param)) { Material.SetScalarParameterValueEditorOnly(Table.GetInfo(Param), Value); }
}

void FMaterialWriter::Vector(EParam Param, const FLinearColor& Value)
{
	if (Check(Param)) { Material.SetVectorParameterValueEditorOnly(Table.GetInfo(Param), Value); }
}

void FMaterialWriter::Texture(EParam Param, UTexture* Value)
{
	if (!Check(Param)) { return; }
	if (!Value && Material.Parent)
	{
		// The parent's own default is VRM4U's "unset" for the slot.
		Material.Parent->GetTextureParameterValue(FHashedMaterialParameterInfo(Table.GetInfo(Param)), Value);
	}
	Material.SetTextureParameterValueEditorOnly(Table.GetInfo(Param), Value);
}

void FMaterialWriter::Bool(EParam Param, bool Value)
{
	if (!Check(Param)) { return; }
	if (Table.IsStaticSwitch(Param)) { Material.SetStaticSwitchParameterValueEditorOnly(Table.GetInfo(Param), Value); }
	else { Material.SetScalarParameterValueEditorOnly(Table.GetInfo(Param), Value ? 1.0f : 0.0f); }
}

TOptional<EMaterialSamplerType> FMaterialWriter::GetSamplerType(EParam Param) const
{
	if (!Table.Has(Param)) { return {}; }
	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Parameters;
	Material.GetAllParametersOfType(EMaterialParameterType::Texture, Parameters);
	const FMaterialParameterMetadata* Metadata = Parameters.Find(Table.GetInfo(Param));
	UMaterial* Base = Material.GetMaterial();
	if (!Metadata || !Base) { return {}; }
	const UMaterialExpressionTextureSampleParameter* Expression =
		Base->FindExpressionByGUID<UMaterialExpressionTextureSampleParameter>(Metadata->ExpressionGuid);
	if (!Expression) { return {}; }
	return static_cast<EMaterialSamplerType>(Expression->SamplerType);
}

void FMaterialWriter::Commit(FMaterialInstanceBasePropertyOverrides& Overrides)
{
	// Always rebuilds the permutation: base property overrides and static switches both live in it.
	Material.UpdateStaticPermutation(Material.GetStaticParameters(), Overrides, true);
}
}
