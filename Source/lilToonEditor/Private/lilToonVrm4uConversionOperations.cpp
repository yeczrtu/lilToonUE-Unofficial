#include "lilToonVrm4uConversionOperations.h"

#include "Animation/SkeletalMeshActor.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Algo/AnyOf.h"
#include "AssetToolsModule.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "IAssetTools.h"
#include "ImageCore.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "lilToonCharacterShadowComponent.h"
#include "lilToonGeneratedAssets.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonMaterialInstance.h"
#include "lilToonSkeletalMeshActor.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonVrm4uMaterialAccess.h"
#include "lilToonVrm4uMaterialConversion.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

namespace lilToon::Vrm4u
{
namespace
{
using ::lilToon::Editor::MaterialEditorLayout::Localize;
namespace Generated = ::lilToon::Editor::GeneratedAssets;

const TCHAR* const Generator = TEXT("VRM4UConversion");
const FName OutlineNodeName(TEXT("VrmOutline"));
const FName CharacterShadowNodeName(TEXT("CharacterShadow"));
const TCHAR* const UEStandardSuffix = TEXT("_UEStandard");

FString GetFolder(const UObject& Object)
{
	return FPackageName::GetLongPackagePath(Object.GetOutermost()->GetName());
}

/** Splits "<base>_UEStandard[_N]" into "<base>" and "_N"; false for other names. */
bool SplitUEStandardName(const FString& Name, FString& OutBase, FString& OutIndex)
{
	const int32 At = Name.Find(UEStandardSuffix, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	if (At == INDEX_NONE) { return false; }
	const FString Tail = Name.Mid(At + FCString::Strlen(UEStandardSuffix));
	if (!Tail.IsEmpty() && !(Tail.StartsWith(TEXT("_")) && Tail.Len() > 1 && Tail.Mid(1).IsNumeric())) { return false; }
	OutBase = Name.Left(At);
	OutIndex = Tail;
	return true;
}

/** The source's name without the MI_ prefix and the suffixes the conversions add. */
FString GetBaseName(const UObject& Source)
{
	FString Name = Source.GetName();
	FString Base, Index;
	if (SplitUEStandardName(Name, Base, Index)) { Name = Base + Index; }
	Name.RemoveFromStart(TEXT("MI_"));
	Name.RemoveFromEnd(TEXT("_VRM4U"));
	return Name;
}

FString GetlilToonPackage(const UObject& Source) { return Generated::MakePackageName(GetFolder(Source) / TEXT("lilToon/Materials"), TEXT("MI_") + GetBaseName(Source)); }
FString GetUEStandardPackage(const UObject& Source) { return GetlilToonPackage(Source) + UEStandardSuffix; }
FString GetVrm4uPackage(const UObject& Source) { return Generated::MakePackageName(GetFolder(Source) / TEXT("VRM4U"), TEXT("MI_") + GetBaseName(Source) + TEXT("_VRM4U")); }
FString GetBlueprintPackage(const USkeletalMesh& Mesh, EDirection Direction)
{
	return Direction == EDirection::Vrm4uTolilToon
		? Generated::MakePackageName(GetFolder(Mesh) / TEXT("lilToon"), TEXT("BP_") + Mesh.GetName() + TEXT("_lilToon"))
		: Generated::MakePackageName(GetFolder(Mesh) / TEXT("VRM4U"), TEXT("BP_") + Mesh.GetName() + TEXT("_VRM4U"));
}

FString Hash(const FString& Text)
{
	return FMD5::HashAnsiString(*Text);
}

FString ComputeFingerprint(const UObject& Asset)
{
	TArray<FString> Lines;
	if (const UlilToonMaterialInstance* lilToon = Cast<UlilToonMaterialInstance>(&Asset))
	{
		// The parent is the user's choice and is kept on reruns, so it is not part of the content.
		FString Text;
		FlilToonMaterialDefinition::StaticStruct()->ExportText(Text, &lilToon->GetMaterialDefinitionRef(), nullptr, nullptr, PPF_None, nullptr);
		return Hash(Text);
	}
	if (const UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(&Asset))
	{
		Lines.Add(GetPathNameSafe(Instance->Parent));
		for (const FScalarParameterValue& Value : Instance->ScalarParameterValues) { Lines.Add(Value.ParameterInfo.ToString() + TEXT("=") + FString::SanitizeFloat(Value.ParameterValue)); }
		for (const FVectorParameterValue& Value : Instance->VectorParameterValues) { Lines.Add(Value.ParameterInfo.ToString() + TEXT("=") + Value.ParameterValue.ToString()); }
		for (const FTextureParameterValue& Value : Instance->TextureParameterValues) { Lines.Add(Value.ParameterInfo.ToString() + TEXT("=") + GetPathNameSafe(Value.ParameterValue)); }
		for (const FStaticSwitchParameter& Value : Instance->GetStaticParameters().StaticSwitchParameters)
		{
			if (Value.bOverride) { Lines.Add(Value.ParameterInfo.ToString() + (Value.Value ? TEXT("=1") : TEXT("=0"))); }
		}
		FString Overrides;
		FMaterialInstanceBasePropertyOverrides::StaticStruct()->ExportText(Overrides, &Instance->BasePropertyOverrides, nullptr, nullptr, PPF_None, nullptr);
		Lines.Add(Overrides);
	}
	else if (const UBlueprint* Blueprint = Cast<UBlueprint>(&Asset))
	{
		Lines.Add(GetPathNameSafe(Blueprint->ParentClass));
		if (Blueprint->SimpleConstructionScript)
		{
			for (const USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
			{
				Lines.Add(Node->GetVariableName().ToString() + TEXT(":") + GetPathNameSafe(Node->ComponentClass));
			}
		}
		const AActor* Actor = Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject(false)) : nullptr;
		if (const USkeletalMeshComponent* Component = Actor ? Actor->FindComponentByClass<USkeletalMeshComponent>() : nullptr)
		{
			Lines.Add(GetPathNameSafe(Component->GetSkeletalMeshAsset()));
			for (const UMaterialInterface* Material : Component->OverrideMaterials) { Lines.Add(GetPathNameSafe(Material)); }
		}
	}
	Lines.Sort();
	return Hash(FString::Join(Lines, TEXT("\n")));
}

void StoreFingerprint(UObject& Asset)
{
	Generated::StoreFingerprint(Asset, ComputeFingerprint(Asset));
}

/** True for a generated output whose content changed since it was written. */
bool IsEdited(const UObject* Asset)
{
	if (!Asset || !Generated::IsGeneratedBy(*Asset, Generator)) { return false; }
	const FString Stored = Generated::FindFingerprint(*Asset);
	return !Stored.IsEmpty() && Stored != ComputeFingerprint(*Asset);
}


/** The lilToon material behind a mesh slot: the slot's own, or the one a UE Standard companion was made from. */
UlilToonMaterialInstance* ResolvelilToonSource(UMaterialInterface* Material)
{
	if (!Material) { return nullptr; }
	if (UlilToonMaterialInstance* lilToon = Cast<UlilToonMaterialInstance>(Material)) { return lilToon; }
	FString Base, Index;
	if (!SplitUEStandardName(Material->GetName(), Base, Index)) { return nullptr; }
	return Cast<UlilToonMaterialInstance>(Generated::FindExisting(GetFolder(*Material) / (Base + Index)));
}

bool HasError(const FlilToonEditorOperationResult& Result)
{
	return Result.Messages.ContainsByPredicate([](const FlilToonEditorMessage& Message) { return Message.Severity == EMessageSeverity::Error; });
}

/** Loads a writable output, or reports why it cannot be written; Skipped is set for hand-edited outputs kept by the options. */
template <typename T>
T* PrepareOutput(const FString& PackageName, const UObject& Source, const FConversionOptions& Options,
	FlilToonEditorOperationResult& Result, bool& bOutCreated, bool& bOutSkipped)
{
	bOutCreated = false;
	bOutSkipped = false;
	FString Error;
	UObject* Existing = Generated::FindWritable(PackageName, *T::StaticClass(), Generator, Error);
	if (!Error.IsEmpty())
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uOutputBlocked"), Error);
		return nullptr;
	}
	if (Existing && IsEdited(Existing) && !Options.bOverwriteEditedOutputs)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uEditedOutputKept"),
			FString::Printf(TEXT("%s was edited after it was generated and was left unchanged."), *Existing->GetPathName()));
		bOutSkipped = true;
		return Cast<T>(Existing);
	}
	T* Output = Generated::LoadOrCreate<T>(PackageName, Generator, Source.GetPathName(), bOutCreated, Error);
	if (!Output) { Result.Add(EMessageSeverity::Error, TEXT("Vrm4uOutputBlocked"), Error); }
	return Output;
}

struct FlilToonOutputs
{
	UlilToonMaterialInstance* lilToon = nullptr;
	UMaterialInstanceConstant* UEStandard = nullptr;
};

/** A 4x4 opaque white texture generated next to the lilToon outputs (VRM4U's placeholders must not be referenced). */
UTexture2D* GetOrCreateWhiteTexture(const FString& Folder, const UObject& Source, FlilToonEditorOperationResult& Result)
{
	const FString PackageName = Generated::MakePackageName(Folder, TEXT("T_lilToonWhite"));
	bool bCreated = false;
	FString Error;
	UTexture2D* Texture = Generated::LoadOrCreate<UTexture2D>(PackageName, Generator, Source.GetPathName(), bCreated, Error);
	if (!Texture)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uOutputBlocked"), Error);
		return nullptr;
	}
	if (bCreated)
	{
		constexpr int32 Size = 4;
		TArray<uint8> White;
		White.Init(0xFF, Size * Size * 4);
		Texture->Source.Init(Size, Size, 1, 1, TSF_BGRA8, White.GetData());
		Texture->SRGB = true;
		Texture->CompressionSettings = TC_Default;
		Texture->MipGenSettings = TMGS_NoMipmaps;
		Texture->PostEditChange();
		Texture->MarkPackageDirty();
		Result.Outputs.AddUnique(Texture);
	}
	return Texture;
}

/**
 * A texture with every color channel set to Texture's Channel, raw values kept (same sRGB setting),
 * made once in Folder. Texture itself when its R and G already agree or its source cannot be read.
 */
UTexture2D* GetOrCreateChannelMask(UTexture2D& Texture, int32 Channel, const FString& Folder, FlilToonEditorOperationResult& Result)
{
	FImage Image;
	if (!Texture.Source.IsValid() || !Texture.Source.GetMipImage(Image, 0))
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uMaskNotCopied"), TEXT("Could not read the outline width mask, so it is used as it is: ") + Texture.GetPathName());
		return &Texture;
	}
	FImage Bgra;
	Image.CopyTo(Bgra, ERawImageFormat::BGRA8, Image.GammaSpace);
	TArrayView64<FColor> Pixels = Bgra.AsBGRA8();
	if (!Algo::AnyOf(Pixels, [](const FColor& Pixel) { return Pixel.R != Pixel.G; })) { return &Texture; }
	const FString PackageName = Generated::MakePackageName(Folder, Texture.GetName() + (Channel == 1 ? TEXT("_G") : TEXT("_R")));
	bool bCreated = false;
	FString Error;
	UTexture2D* Mask = Generated::LoadOrCreate<UTexture2D>(PackageName, Generator, Texture.GetPathName(), bCreated, Error);
	if (!Mask)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uMaskNotCopied"), Error);
		return &Texture;
	}
	for (FColor& Pixel : Pixels)
	{
		const uint8 Value = Channel == 1 ? Pixel.G : Pixel.R;
		Pixel = FColor(Value, Value, Value, 255);
	}
	Mask->Source.Init(Bgra.SizeX, Bgra.SizeY, 1, 1, TSF_BGRA8, static_cast<const uint8*>(Bgra.RawData.GetData()));
	Mask->SRGB = Texture.SRGB;
	Mask->CompressionSettings = Texture.CompressionSettings;
	Mask->AddressX = Texture.AddressX;
	Mask->AddressY = Texture.AddressY;
	Mask->PostEditChange();
	Mask->MarkPackageDirty();
	Result.Outputs.AddUnique(Mask);
	if (bCreated)
	{
		Result.Add(EMessageSeverity::Info, TEXT("Vrm4uMaskChannelCopied"),
			FString::Printf(TEXT("The two sides read the outline width mask from different channels, so %s uses %s."), *Texture.GetName(), *Mask->GetPathName()));
	}
	return Mask;
}

bool ConvertMaterialTolilToon(UMaterialInstance& Source, const FConversionOptions& Options, FlilToonEditorOperationResult& Result, FlilToonOutputs& Out)
{
	FlilToonMaterialDefinition Definition;
	const FString TextureFolder = GetFolder(Source) / TEXT("lilToon/Textures");
	auto GetWhiteTexture = [&TextureFolder, &Source, &Result]() { return GetOrCreateWhiteTexture(TextureFolder, Source, Result); };
	auto GetChannelMask = [&TextureFolder, &Result](UTexture2D& Texture, int32 Channel) { return GetOrCreateChannelMask(Texture, Channel, TextureFolder, Result); };
	if (!BuildlilToonDefinition(Source, GetWhiteTexture, GetChannelMask, Definition, Result)) { return false; }
	FString Error;
	UMaterial* DefaultLitParent = ::lilToon::Editor::LoadDefaultLitParentMaterial(Error);
	UMaterial* UEStandardParent = DefaultLitParent ? ::lilToon::Editor::LoadUEStandardParentMaterial(Error) : nullptr;
	if (!UEStandardParent)
	{
		Result.Add(EMessageSeverity::Error, TEXT("lilToonParentMissing"), Error);
		return false;
	}

	bool bCreated = false, bSkipped = false;
	Out.lilToon = PrepareOutput<UlilToonMaterialInstance>(GetlilToonPackage(Source), Source, Options, Result, bCreated, bSkipped);
	if (!Out.lilToon) { return false; }
	if (!bSkipped)
	{
		if (bCreated) { Out.lilToon->SetParentEditorOnly(DefaultLitParent); }
		Out.lilToon->SetMaterialDefinition(Definition);
		::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Out.lilToon);
		StoreFingerprint(*Out.lilToon);
		Out.lilToon->MarkPackageDirty();
		Result.Outputs.AddUnique(Out.lilToon);
	}

	// The mesh slot's UE Standard material always follows the lilToon one and keeps its own parent.
	bool bCreatedUEStandard = false;
	Out.UEStandard = Generated::LoadOrCreate<UMaterialInstanceConstant>(GetUEStandardPackage(Source), Generator, Source.GetPathName(), bCreatedUEStandard, Error);
	if (!Out.UEStandard)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uOutputBlocked"), Error);
		return false;
	}
	if (bCreatedUEStandard) { Out.UEStandard->SetParentEditorOnly(UEStandardParent); }
	UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(Out.UEStandard, Out.lilToon->GetMaterialDefinitionRef());
	::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Out.UEStandard);
	Out.UEStandard->MarkPackageDirty();
	Result.Outputs.AddUnique(Out.UEStandard);
	return true;
}

UTexture2D* MakeNormalMapCopy(UTexture2D& Texture, const FString& Folder, FlilToonEditorOperationResult& Result)
{
	const FString PackageName = Generated::MakePackageName(Folder, Texture.GetName() + TEXT("_Normal"));
	FString Error;
	UObject* Existing = Generated::FindWritable(PackageName, *UTexture2D::StaticClass(), Generator, Error);
	if (!Error.IsEmpty())
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uNormalMapNotCopied"), Error);
		return nullptr;
	}
	if (UTexture2D* Copy = Cast<UTexture2D>(Existing)) { return Copy; }
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	UTexture2D* Copy = Cast<UTexture2D>(AssetTools.DuplicateAsset(Generated::GetObjectName(PackageName), Folder, &Texture));
	if (!Copy)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uNormalMapNotCopied"), TEXT("Could not copy the normal map ") + Texture.GetPathName());
		return nullptr;
	}
	Copy->Modify();
	Copy->CompressionSettings = TC_Normalmap;
	Copy->SRGB = false;
	Generated::MarkGenerated(*Copy, Generator, Texture.GetPathName());
	Copy->PostEditChange();
	Copy->MarkPackageDirty();
	Result.Outputs.AddUnique(Copy);
	Result.Add(EMessageSeverity::Info, TEXT("Vrm4uNormalMapCopied"),
		FString::Printf(TEXT("VRM4U samples normal maps with a Normal sampler, so %s uses a copy with normal-map compression: %s"), *Texture.GetName(), *Copy->GetPathName()));
	return Copy;
}

bool ConvertMaterialToVrm4u(const UlilToonMaterialInstance& Source, const FConversionOptions& Options, FlilToonEditorOperationResult& Result, UMaterialInstanceConstant*& Out)
{
	bool bCreated = false, bSkipped = false;
	Out = PrepareOutput<UMaterialInstanceConstant>(GetVrm4uPackage(Source), Source, Options, Result, bCreated, bSkipped);
	if (!Out) { return false; }
	if (bSkipped) { return true; }
	const FString TextureFolder = GetFolder(Source) / TEXT("VRM4U/Textures");
	auto ResolveNormalMap = [&TextureFolder, &Result](UTexture2D& Texture) { return MakeNormalMapCopy(Texture, TextureFolder, Result); };
	auto GetChannelMask = [&TextureFolder, &Result](UTexture2D& Texture, int32 Channel) { return GetOrCreateChannelMask(Texture, Channel, TextureFolder, Result); };
	if (!WriteVrm4uMaterial(Source.GetMaterialDefinitionRef(), Options.Target, *Out, ResolveNormalMap, GetChannelMask, Result)) { return false; }
	Out->PostEditChange();
	StoreFingerprint(*Out);
	Out->MarkPackageDirty();
	Result.Outputs.AddUnique(Out);
	return true;
}

/** Loads or creates the generated Blueprint, compiled, with its default actor ready to edit. */
UBlueprint* PrepareBlueprint(const FString& PackageName, UClass& ParentClass, const UObject& Source, const FConversionOptions& Options,
	FlilToonEditorOperationResult& Result, bool& bOutCreated)
{
	bOutCreated = false;
	FString Error;
	UBlueprint* Blueprint = Cast<UBlueprint>(Generated::FindWritable(PackageName, *UBlueprint::StaticClass(), Generator, Error));
	if (!Error.IsEmpty())
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uOutputBlocked"), Error);
		return nullptr;
	}
	if (Blueprint && IsEdited(Blueprint) && !Options.bOverwriteEditedOutputs)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uEditedOutputKept"),
			FString::Printf(TEXT("%s was edited after it was generated and was left unchanged."), *Blueprint->GetPathName()));
		return nullptr;
	}
	if (Blueprint && Blueprint->ParentClass != &ParentClass)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uOutputBlocked"), FString::Printf(TEXT("%s has another parent class; delete it to regenerate it."), *Blueprint->GetPathName()));
		return nullptr;
	}
	if (!Blueprint)
	{
		UPackage* Package = CreatePackage(*PackageName);
		Blueprint = FKismetEditorUtilities::CreateBlueprint(&ParentClass, Package, FName(*Generated::GetObjectName(PackageName)),
			BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (!Blueprint)
		{
			Result.Add(EMessageSeverity::Error, TEXT("Vrm4uBlueprintFailed"), TEXT("Could not create ") + PackageName);
			return nullptr;
		}
		bOutCreated = true;
	}
	else
	{
		Blueprint->Modify();
	}
	Generated::MarkGenerated(*Blueprint, Generator, Source.GetPathName());
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
	return Blueprint;
}

void FinishBlueprint(UBlueprint& Blueprint, bool bCreated, FlilToonEditorOperationResult& Result)
{
	FKismetEditorUtilities::CompileBlueprint(&Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
	if (Blueprint.Status == BS_Error)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uBlueprintCompile"), Blueprint.GetPathName() + TEXT(" did not compile."));
	}
	if (bCreated) { FAssetRegistryModule::AssetCreated(&Blueprint); }
	StoreFingerprint(Blueprint);
	Blueprint.MarkPackageDirty();
	Result.Outputs.AddUnique(&Blueprint);
}

USCS_Node* FindNode(UBlueprint& Blueprint, FName Name)
{
	return Blueprint.SimpleConstructionScript ? Blueprint.SimpleConstructionScript->FindSCSNode(Name) : nullptr;
}

void WritelilToonBlueprint(USkeletalMesh& Mesh, const TArray<UMaterialInterface*>& SlotMaterials, const FConversionOptions& Options, FlilToonEditorOperationResult& Result)
{
	bool bCreated = false;
	UBlueprint* Blueprint = PrepareBlueprint(GetBlueprintPackage(Mesh, EDirection::Vrm4uTolilToon), *AlilToonSkeletalMeshActor::StaticClass(), Mesh, Options, Result, bCreated);
	AlilToonSkeletalMeshActor* Actor = Blueprint && Blueprint->GeneratedClass ? Cast<AlilToonSkeletalMeshActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
	UlilToonSkeletalMeshComponent* Component = Actor ? Actor->GetlilToonSkeletalMeshComponent() : nullptr;
	if (!Component) { return; }
	Component->SetSkeletalMesh(&Mesh, false);
	Component->EmptyOverrideMaterials();
	Component->SetRenderPath(ElilToonRenderPath::DedicatedReference);
	for (int32 Slot = 0; Slot < SlotMaterials.Num(); ++Slot)
	{
		if (SlotMaterials[Slot]) { Component->SetMaterial(Slot, SlotMaterials[Slot]); }
	}
	// A character gets its own Shadow Map tile, like imported avatars.
	if (!FindNode(*Blueprint, CharacterShadowNodeName) && Blueprint->SimpleConstructionScript)
	{
		Blueprint->SimpleConstructionScript->AddNode(Blueprint->SimpleConstructionScript->CreateNode(UlilToonCharacterShadowComponent::StaticClass(), CharacterShadowNodeName));
	}
	FinishBlueprint(*Blueprint, bCreated, Result);
}

void WriteVrm4uBlueprint(USkeletalMesh& Mesh, const TArray<UMaterialInterface*>& SlotMaterials, bool bOutline, const FConversionOptions& Options, FlilToonEditorOperationResult& Result)
{
	bool bCreated = false;
	UBlueprint* Blueprint = PrepareBlueprint(GetBlueprintPackage(Mesh, EDirection::lilToonToVrm4u), *ASkeletalMeshActor::StaticClass(), Mesh, Options, Result, bCreated);
	ASkeletalMeshActor* Actor = Blueprint && Blueprint->GeneratedClass ? Cast<ASkeletalMeshActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
	USkeletalMeshComponent* Component = Actor ? Actor->GetSkeletalMeshComponent() : nullptr;
	if (!Component) { return; }
	Component->SetSkeletalMesh(&Mesh, false);
	Component->EmptyOverrideMaterials();
	for (int32 Slot = 0; Slot < SlotMaterials.Num(); ++Slot)
	{
		if (SlotMaterials[Slot]) { Component->SetMaterial(Slot, SlotMaterials[Slot]); }
	}
	USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;
	if (USCS_Node* Existing = FindNode(*Blueprint, OutlineNodeName))
	{
		SCS->RemoveNode(Existing);
	}
	if (bOutline && SCS)
	{
		FString Error;
		if (UClass* OutlineClass = LoadOutlineComponentClass(Error))
		{
			USCS_Node* Node = SCS->CreateNode(OutlineClass, OutlineNodeName);
			if (!ConfigureOutlineComponent(*Node->ComponentTemplate, Error))
			{
				Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uOutlineComponent"), Error);
			}
			// The outline component follows the mesh it is attached to.
			if (Node->ComponentTemplate->IsA<USceneComponent>()) { Node->SetParent(Component); }
			SCS->AddNode(Node);
		}
		else
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uOutlineComponent"), Error + TEXT(" The preview has no outlines."));
		}
	}
	FinishBlueprint(*Blueprint, bCreated, Result);
}

void ReplaceMeshSlots(USkeletalMesh& Mesh, const TArray<UMaterialInterface*>& SlotMaterials, FlilToonEditorOperationResult& Result)
{
	TArray<FSkeletalMaterial> Materials = Mesh.GetMaterials();
	bool bChanged = false;
	for (int32 Slot = 0; Slot < Materials.Num() && Slot < SlotMaterials.Num(); ++Slot)
	{
		if (SlotMaterials[Slot] && Materials[Slot].MaterialInterface != SlotMaterials[Slot])
		{
			Materials[Slot].MaterialInterface = SlotMaterials[Slot];
			bChanged = true;
		}
	}
	if (!bChanged) { return; }
	const FScopedTransaction Transaction(Localize(TEXT("Replace Mesh Materials"), TEXT("メッシュのマテリアルを置き換え")));
	// Meshes created by other importers may not be transactional, and Modify then records nothing.
	Mesh.SetFlags(RF_Transactional);
	Mesh.Modify();
	Mesh.SetMaterials(Materials);
	Mesh.PostEditChange();
	Mesh.MarkPackageDirty();
	Result.Outputs.AddUnique(&Mesh);
	Result.Add(EMessageSeverity::Info, TEXT("Vrm4uMeshSlotsReplaced"), TEXT("The mesh's material slots now use the converted materials (undoable)."));
}

FString SlotLabel(const USkeletalMesh& Mesh, int32 Slot)
{
	const TArray<FSkeletalMaterial>& Materials = Mesh.GetMaterials();
	return FString::Printf(TEXT("slot %d (%s)"), Slot, *Materials[Slot].MaterialSlotName.ToString());
}

FlilToonEditorOperationResult ConvertMeshTolilToon(USkeletalMesh& Mesh, const FConversionOptions& Options)
{
	FlilToonEditorOperationResult Result;
	const TArray<FSkeletalMaterial>& Slots = Mesh.GetMaterials();
	TArray<UMaterialInterface*> lilToonSlots, UEStandardSlots;
	lilToonSlots.SetNumZeroed(Slots.Num());
	UEStandardSlots.SetNumZeroed(Slots.Num());
	TMap<UMaterialInterface*, FlilToonOutputs> Converted;
	bool bVrm4uSlotsKept = false;
	int32 ConvertedSlots = 0;
	int32 lilToonSlotsAlready = 0;
	for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
	{
		UMaterialInterface* Material = Slots[Slot].MaterialInterface;
		if (!Material) { continue; }
		if (UlilToonMaterialInstance* lilToon = ResolvelilToonSource(Material))
		{
			lilToonSlots[Slot] = lilToon;
			++lilToonSlotsAlready;
			continue;
		}
		UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
		if (!Instance || Classify(*Instance) != EMaterialKind::MToon)
		{
			Result.Add(EMessageSeverity::Info, TEXT("Vrm4uSlotKept"), FString::Printf(TEXT("%s keeps %s, which is not a VRM4U MToon material."), *SlotLabel(Mesh, Slot), *Material->GetName()));
			continue;
		}
		const FlilToonOutputs* Outputs = Converted.Find(Material);
		if (!Outputs)
		{
			FlilToonEditorOperationResult MaterialResult;
			FlilToonOutputs New;
			const bool bOk = ConvertMaterialTolilToon(*Instance, Options, MaterialResult, New);
			for (FlilToonEditorMessage& Message : MaterialResult.Messages) { Message.Text = Material->GetName() + TEXT(": ") + Message.Text; }
			Result.Append(MaterialResult);
			if (!bOk) { continue; }
			Outputs = &Converted.Add(Material, New);
		}
		lilToonSlots[Slot] = Outputs->lilToon;
		UEStandardSlots[Slot] = Outputs->UEStandard;
		++ConvertedSlots;
		bVrm4uSlotsKept = true;
	}
	if (ConvertedSlots == 0 && lilToonSlotsAlready == 0)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uNothingConverted"), TEXT("No slot of this mesh has a VRM4U MToon material that could be converted."));
		return Result;
	}
	if (ConvertedSlots == 0)
	{
		Result.Add(EMessageSeverity::Info, TEXT("Vrm4uAlreadyConverted"), TEXT("Every convertible slot already holds a lilToon material; only the preview Blueprint is updated."));
	}
	if (Options.bCreatePreviewBlueprint)
	{
		WritelilToonBlueprint(Mesh, lilToonSlots, Options, Result);
		// One slot without a lilToon material makes the whole component draw with UE Standard materials.
		TArray<FString> Missing;
		for (int32 Slot = 0; Slot < lilToonSlots.Num(); ++Slot) { if (!lilToonSlots[Slot]) { Missing.Add(SlotLabel(Mesh, Slot)); } }
		if (!Missing.IsEmpty())
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uPreviewFallback"),
				TEXT("The preview Blueprint draws the whole mesh with UE Standard materials, because these slots have no lilToon material: ") + FString::Join(Missing, TEXT(", ")) +
				TEXT(". Assign lilToon materials to them on the component to use the lilToon renderer."));
		}
		if (bVrm4uSlotsKept && !Options.bReplaceMeshSlots)
		{
			Result.Add(EMessageSeverity::Info, TEXT("Vrm4uIndirectReference"),
				TEXT("The preview Blueprint uses the mesh, whose own slots still hold VRM4U materials; replace the mesh slots to drop that reference."));
		}
	}
	// Last, so that Undo right after the conversion restores the slots.
	if (Options.bReplaceMeshSlots) { ReplaceMeshSlots(Mesh, UEStandardSlots, Result); }
	Result.bSucceeded = !HasError(Result);
	return Result;
}

FlilToonEditorOperationResult ConvertMeshToVrm4u(USkeletalMesh& Mesh, const FConversionOptions& Options)
{
	FlilToonEditorOperationResult Result;
	const TArray<FSkeletalMaterial>& Slots = Mesh.GetMaterials();
	TArray<UMaterialInterface*> Vrm4uSlots;
	Vrm4uSlots.SetNumZeroed(Slots.Num());
	TMap<UlilToonMaterialInstance*, UMaterialInstanceConstant*> Converted;
	bool bOutline = false;
	int32 ConvertedSlots = 0;
	int32 Vrm4uSlotsAlready = 0;
	for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
	{
		UMaterialInterface* Material = Slots[Slot].MaterialInterface;
		if (!Material) { continue; }
		if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material); Instance && Classify(*Material) == EMaterialKind::MToon)
		{
			Vrm4uSlots[Slot] = Material;
			++Vrm4uSlotsAlready;
			FMaterialReader Reader(*Instance);
			bOutline |= FMath::RoundToInt(Reader.Scalar(EParam::OutlineWidthMode, 0.0f)) != 0;
			continue;
		}
		UlilToonMaterialInstance* Source = ResolvelilToonSource(Material);
		if (!Source)
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uSlotKept"), FString::Printf(TEXT("%s keeps %s: no lilToon material was found for it."), *SlotLabel(Mesh, Slot), *Material->GetName()));
			continue;
		}
		UMaterialInstanceConstant** Output = Converted.Find(Source);
		if (!Output)
		{
			FlilToonEditorOperationResult MaterialResult;
			UMaterialInstanceConstant* New = nullptr;
			const bool bOk = ConvertMaterialToVrm4u(*Source, Options, MaterialResult, New);
			for (FlilToonEditorMessage& Message : MaterialResult.Messages) { Message.Text = Source->GetName() + TEXT(": ") + Message.Text; }
			Result.Append(MaterialResult);
			if (!bOk) { continue; }
			Output = &Converted.Add(Source, New);
		}
		Vrm4uSlots[Slot] = *Output;
		bOutline |= Source->GetMaterialDefinitionRef().Outline.bUseOutline;
		++ConvertedSlots;
	}
	if (ConvertedSlots == 0 && Vrm4uSlotsAlready == 0)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uNothingConverted"), TEXT("No slot of this mesh has a lilToon material that could be converted."));
		return Result;
	}
	if (ConvertedSlots == 0)
	{
		Result.Add(EMessageSeverity::Info, TEXT("Vrm4uAlreadyConverted"), TEXT("Every convertible slot already holds a VRM4U material; only the preview Blueprint is updated."));
	}
	if (Options.bCreatePreviewBlueprint) { WriteVrm4uBlueprint(Mesh, Vrm4uSlots, bOutline, Options, Result); }
	// Last, so that Undo right after the conversion restores the slots.
	if (Options.bReplaceMeshSlots) { ReplaceMeshSlots(Mesh, Vrm4uSlots, Result); }
	Result.bSucceeded = !HasError(Result);
	return Result;
}

/** The generated assets converting Source writes, as package names. */
TArray<FString> GetOutputPackages(UObject& Source, EDirection Direction, const FConversionOptions& Options)
{
	TArray<FString> Packages;
	auto AddMaterial = [&Packages, Direction](UMaterialInterface* Material)
	{
		if (!Material) { return; }
		if (Direction == EDirection::Vrm4uTolilToon)
		{
			if (Classify(*Material) == EMaterialKind::MToon) { Packages.AddUnique(GetlilToonPackage(*Material)); }
		}
		else if (const UlilToonMaterialInstance* lilToon = ResolvelilToonSource(Material))
		{
			Packages.AddUnique(GetVrm4uPackage(*lilToon));
		}
	};
	if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(&Source))
	{
		for (const FSkeletalMaterial& Slot : Mesh->GetMaterials()) { AddMaterial(Slot.MaterialInterface); }
		if (Options.bCreatePreviewBlueprint) { Packages.Add(GetBlueprintPackage(*Mesh, Direction)); }
	}
	else
	{
		AddMaterial(Cast<UMaterialInterface>(&Source));
	}
	return Packages;
}
}

bool CanConvertAsset(const FAssetData& Asset, EDirection Direction)
{
	if (Asset.IsInstanceOf<USkeletalMesh>()) { return true; }
	const bool blilToon = Asset.IsInstanceOf<UlilToonMaterialInstance>();
	if (!Asset.IsInstanceOf<UMaterialInstanceConstant>()) { return false; }
	const FString ParentTag = Asset.GetTagValueRef<FString>(TEXT("Parent"));
	const FString Parent = FPackageName::ExportTextPathToObjectPath(ParentTag);
	if (Direction == EDirection::Vrm4uTolilToon) { return !blilToon && ClassifyParentPath(Parent) == EMaterialKind::MToon; }
	return blilToon || Parent == ::lilToon::Editor::GetUEStandardParentMaterialObjectPath();
}

FlilToonEditorOperationResult Convert(UObject& Source, EDirection Direction, const FConversionOptions& Options)
{
	FlilToonEditorOperationResult Result;
	FString Reason;
	if (!IsAvailable(&Reason))
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uUnavailable"), Reason);
		return Result;
	}
	if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(&Source))
	{
		return Direction == EDirection::Vrm4uTolilToon ? ConvertMeshTolilToon(*Mesh, Options) : ConvertMeshToVrm4u(*Mesh, Options);
	}
	if (Direction == EDirection::Vrm4uTolilToon)
	{
		UMaterialInstance* Instance = Cast<UMaterialInstance>(&Source);
		FlilToonOutputs Outputs;
		Result.bSucceeded = Instance && ConvertMaterialTolilToon(*Instance, Options, Result, Outputs) && !HasError(Result);
		if (!Instance) { Result.Add(EMessageSeverity::Error, TEXT("Vrm4uNotMToon"), TEXT("Only VRM4U material instances and skeletal meshes can be converted.")); }
		return Result;
	}
	UlilToonMaterialInstance* lilToon = ResolvelilToonSource(Cast<UMaterialInterface>(&Source));
	if (!lilToon)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uNotlilToon"), TEXT("No lilToon material was found for this asset (a lilToon material, or its _UEStandard copy next to it)."));
		return Result;
	}
	UMaterialInstanceConstant* Output = nullptr;
	Result.bSucceeded = ConvertMaterialToVrm4u(*lilToon, Options, Result, Output) && !HasError(Result);
	return Result;
}

TArray<FString> FindEditedOutputs(TConstArrayView<UObject*> Sources, EDirection Direction, const FConversionOptions& Options)
{
	TArray<FString> Edited;
	for (UObject* Source : Sources)
	{
		if (!Source) { continue; }
		for (const FString& Package : GetOutputPackages(*Source, Direction, Options))
		{
			if (const UObject* Output = Generated::FindExisting(Package); IsEdited(Output)) { Edited.AddUnique(Output->GetPathName()); }
		}
	}
	return Edited;
}
}
