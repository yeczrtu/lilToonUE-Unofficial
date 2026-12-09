#pragma once

#include "CoreMinimal.h"
#include "lilToonVrm4uSchema.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/MaterialParameters.h"

class UMaterialInstance;
class UMaterialInstanceConstant;
class UTexture;
struct FMaterialInstanceBasePropertyOverrides;

namespace lilToon::Vrm4u
{
/** The parameters a material's parent exposes, resolved once to the first matching candidate name. */
class FParameterTable
{
public:
	explicit FParameterTable(const UMaterialInterface& Material);

	bool Has(EParam Param) const { return Entries[static_cast<int32>(Param)].bFound; }
	const FMaterialParameterInfo& GetInfo(EParam Param) const { return Entries[static_cast<int32>(Param)].Info; }
	/** For Bool parameters: whether the parent has a static switch (otherwise a scalar). */
	bool IsStaticSwitch(EParam Param) const { return Entries[static_cast<int32>(Param)].bStaticSwitch; }
	bool Exposes(FName Name) const { return Exposed.Contains(Name); }

private:
	struct FEntry
	{
		FMaterialParameterInfo Info;
		bool bFound = false;
		bool bStaticSwitch = false;
	};
	FEntry Entries[static_cast<int32>(EParam::Count)];
	TSet<FName> Exposed;
};

/** Reads a VRM4U MToon instance by meaning, from the names its parent renders. */
class FMaterialReader
{
public:
	explicit FMaterialReader(const UMaterialInstance& InMaterial);

	bool Has(EParam Param) const { return Table.Has(Param); }
	float Scalar(EParam Param, float Default);
	/** The stored value, not decoded; see DecodeColor. */
	FLinearColor Vector(EParam Param, const FLinearColor& Default);
	/** The texture, or null when unset. VRM4U's own textures (its placeholders) count as unset. */
	UTexture* Texture(EParam Param);
	/** The placeholder a slot that Texture read holds; None when it holds anything else. */
	EPlaceholder GetPlaceholder(EParam Param) const { return Placeholders.FindRef(Param); }
	bool Bool(EParam Param, bool Default);

	/** "Name = value" for each override the parent renders that nothing has read. */
	TArray<FString> GetUnreadOverrides() const;
	/** VRM4U textures that were treated as unset, other than its placeholders. */
	const TArray<FString>& GetSkippedVrm4uTextures() const { return SkippedVrm4uTextures; }

private:
	void MarkRead(EParam Param);

	const UMaterialInstance& Material;
	FParameterTable Table;
	TSet<FName> ReadNames;
	TArray<FString> SkippedVrm4uTextures;
	TMap<EParam, EPlaceholder> Placeholders;
};

/** Writes a VRM4U instance by meaning, to the names its parent renders. Call after setting the parent. */
class FMaterialWriter
{
public:
	explicit FMaterialWriter(UMaterialInstanceConstant& InMaterial);

	bool Has(EParam Param) const { return Table.Has(Param); }
	void Scalar(EParam Param, float Value);
	void Vector(EParam Param, const FLinearColor& Value);
	void Texture(EParam Param, UTexture* Value);
	void Bool(EParam Param, bool Value);
	/** The sampler type the parent declares for a texture parameter; unset when it cannot be found. */
	TOptional<EMaterialSamplerType> GetSamplerType(EParam Param) const;

	/** Applies the base property overrides and, when a static switch changed, the new permutation. */
	void Commit(FMaterialInstanceBasePropertyOverrides& Overrides);
	/** Names of parameters that were written but that the parent does not expose. */
	const TArray<FString>& GetMissing() const { return Missing; }

private:
	bool Check(EParam Param);

	UMaterialInstanceConstant& Material;
	FParameterTable Table;
	TArray<FString> Missing;
};
}
