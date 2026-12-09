#include "UnityExternalReferences.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/AssetUserData.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "SkeletalMeshTypes.h"
#include "StaticMeshResources.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/ReferencerFinder.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "lilToonMaterialInstance.h"
#include "lilToonRendererSettings.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonUnityPackageImportData.h"

namespace
{
// The main object of a texture, Cubemap and .mat file: classID x 100000 (Texture2D 28, Cubemap 89,
// Material 21; measured on files Unity 2022.3 writes).
constexpr int64 UnityTextureFileId = 2800000;
constexpr int64 UnityCubemapFileId = 8900000;
constexpr int64 UnityMaterialFileId = 2100000;

struct FProductInfo
{
	const TCHAR* Name;
	/** FlilToonUnityPackageGuidMapping::Role of the asset an import provides for it. */
	const TCHAR* ProviderRole;
	const TCHAR* AddressSuffix;
	int64 FileId;
};

// Indexed by EUnityExternalReferenceProduct.
const FProductInfo ProductInfos[] =
{
	{ TEXT("Texture"), TEXT("Texture"), TEXT(""), UnityTextureFileId },
	{ TEXT("NormalTexture"), TEXT("Texture"), TEXT("_Normal"), UnityTextureFileId },
	{ TEXT("BlackTexture"), TEXT("Texture"), TEXT("_Black"), UnityTextureFileId },
	{ TEXT("GrayTexture"), TEXT("Texture"), TEXT("_Gray"), UnityTextureFileId },
	{ TEXT("TextureCube"), TEXT("TextureCube"), TEXT(""), UnityCubemapFileId },
	{ TEXT("lilToonMaterial"), TEXT("lilToonMaterialInstance"), TEXT(""), UnityMaterialFileId },
	{ TEXT("lilToonAdditionalDrawMaterial"), TEXT("lilToonMaterialInstance"), TEXT("_AdditionalDraw"), UnityMaterialFileId },
	{ TEXT("UEStandardMaterial"), TEXT("UEStandardMaterialInstance"), TEXT("_UEStandard"), UnityMaterialFileId },
};

const FProductInfo& GetProductInfo(EUnityExternalReferenceProduct Product)
{
	return ProductInfos[static_cast<int32>(Product)];
}

bool TryParseProduct(const FString& Name, EUnityExternalReferenceProduct& OutProduct)
{
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ProductInfos); ++Index)
	{
		if (Name == ProductInfos[Index].Name)
		{
			OutProduct = static_cast<EUnityExternalReferenceProduct>(Index);
			return true;
		}
	}
	return false;
}

/**
 * The class a placeholder has, and that the real asset must be or derive from: a
 * redirector is followed at load only when its destination matches the class the
 * referencer saved (LinkerLoad VerifyImport).
 */
UClass* GetExpectedClass(EUnityExternalReferenceProduct Product)
{
	switch (Product)
	{
	case EUnityExternalReferenceProduct::Texture:
	case EUnityExternalReferenceProduct::NormalTexture:
	case EUnityExternalReferenceProduct::BlackTexture:
	case EUnityExternalReferenceProduct::GrayTexture:
		return UTexture2D::StaticClass();
	case EUnityExternalReferenceProduct::TextureCube:
		return UTextureCube::StaticClass();
	case EUnityExternalReferenceProduct::lilToonMaterial:
	case EUnityExternalReferenceProduct::lilToonAdditionalDrawMaterial:
		// lilToon rendering needs every slot to be a lilToon instance.
		return UlilToonMaterialInstance::StaticClass();
	case EUnityExternalReferenceProduct::UEStandardMaterial:
		return UMaterialInstanceConstant::StaticClass();
	}
	return UObject::StaticClass();
}

TArray<EUnityExternalReferenceProduct, TInlineAllocator<2>> GetProductsForProviderRole(const FString& Role)
{
	TArray<EUnityExternalReferenceProduct, TInlineAllocator<2>> Products;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ProductInfos); ++Index)
	{
		if (Role == ProductInfos[Index].ProviderRole)
		{
			Products.Add(static_cast<EUnityExternalReferenceProduct>(Index));
		}
	}
	return Products;
}

FString MakeKey(const FString& Guid, int64 FileId, const TCHAR* Discriminator)
{
	return FString::Printf(TEXT("%s|%lld|%s"), *Guid.ToLower(), FileId, Discriminator);
}

FString NormalizeRoot(FString Root)
{
	Root.TrimStartAndEndInline();
	while (Root.EndsWith(TEXT("/")))
	{
		Root.LeftChopInline(1);
	}
	return Root;
}

FString GetConfiguredReferenceRoot()
{
	return NormalizeRoot(GetDefault<UlilToonRendererSettings>()->UnityPackageReferenceRoot.Path);
}

struct FAddress
{
	FString PackageName;
	FString ObjectName;

	FSoftObjectPath GetObjectPath() const
	{
		return FSoftObjectPath(PackageName + TEXT(".") + ObjectName);
	}
};

FAddress MakeAddress(const FString& Root, const FString& Guid, int64 FileId, EUnityExternalReferenceProduct Product)
{
	FAddress Address;
	Address.ObjectName = FString::Printf(TEXT("F%lld%s"), FileId, GetProductInfo(Product).AddressSuffix);
	Address.PackageName = Root / Guid.ToLower() / Address.ObjectName;
	return Address;
}

/** The exact object at a package path, without following a redirector there. */
UObject* LoadExactObject(const FString& PackageName, const FString& ObjectName)
{
	UPackage* Package = FindPackage(nullptr, *PackageName);
	if (!Package && FPackageName::DoesPackageExist(PackageName))
	{
		Package = LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet);
	}
	return Package ? FindObject<UObject>(Package, *ObjectName) : nullptr;
}

UObject* FindAddressObject(const FAddress& Address)
{
	return LoadExactObject(Address.PackageName, Address.ObjectName);
}

UObject* FollowRedirector(UObjectRedirector* Redirector)
{
	UObject* Destination = Redirector;
	for (int32 Depth = 0; Depth < 8 && Cast<UObjectRedirector>(Destination); ++Depth)
	{
		Destination = Cast<UObjectRedirector>(Destination)->DestinationObject;
	}
	return Cast<UObjectRedirector>(Destination) ? nullptr : Destination;
}

UlilToonUnityReferenceStubData* FindStubData(const UObject* Object)
{
	IInterface_AssetUserData* UserData = Cast<IInterface_AssetUserData>(const_cast<UObject*>(Object));
	return UserData
		? Cast<UlilToonUnityReferenceStubData>(UserData->GetAssetUserDataOfClass(UlilToonUnityReferenceStubData::StaticClass()))
		: nullptr;
}

FString ComputeStubFingerprint(const UObject* Object)
{
	FString Text;
	if (const UTexture* Texture = Cast<UTexture>(Object))
	{
		// The pixels, and every setting the texture editor shows (compression, filter,
		// addressing, adjustments and the rest).
		Text = TEXT("Texture|") + Texture->Source.GetId().ToString();
		for (TFieldIterator<FProperty> It(Texture->GetClass()); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
			{
				FString Value;
				It->ExportText_InContainer(0, Value, Texture, nullptr, nullptr, PPF_None);
				Text += TEXT("|") + It->GetName() + TEXT("=") + Value;
			}
		}
	}
	else if (const UlilToonMaterialInstance* lilToonMaterial = Cast<UlilToonMaterialInstance>(Object))
	{
		// Its parameter overrides follow from the definition.
		FString Definition;
		FlilToonMaterialDefinition::StaticStruct()->ExportText(
			Definition, &lilToonMaterial->GetMaterialDefinitionRef(), nullptr, nullptr, PPF_None, nullptr);
		Text = TEXT("lilToonMaterial|") + GetPathNameSafe(lilToonMaterial->Parent) + TEXT("|") + Definition;
	}
	else if (const UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(Object))
	{
		Text = TEXT("Material|") + GetPathNameSafe(Material->Parent);
		for (const FScalarParameterValue& Value : Material->ScalarParameterValues)
		{
			Text += FString::Printf(TEXT("|%s=%g"), *Value.ParameterInfo.Name.ToString(), Value.ParameterValue);
		}
		for (const FVectorParameterValue& Value : Material->VectorParameterValues)
		{
			Text += FString::Printf(TEXT("|%s=%s"), *Value.ParameterInfo.Name.ToString(), *Value.ParameterValue.ToString());
		}
		for (const FTextureParameterValue& Value : Material->TextureParameterValues)
		{
			Text += FString::Printf(TEXT("|%s=%s"), *Value.ParameterInfo.Name.ToString(), *GetPathNameSafe(Value.ParameterValue));
		}
	}
	if (const UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(Object))
	{
		FString Overrides;
		FMaterialInstanceBasePropertyOverrides::StaticStruct()->ExportText(
			Overrides, &MaterialInstance->BasePropertyOverrides, nullptr, nullptr, PPF_None, nullptr);
		Text += TEXT("|") + Overrides;
	}
	return Text.IsEmpty() ? FString() : FString::Printf(TEXT("%08x-%d"), FCrc::StrCrc32(*Text), Text.Len());
}

/** A placeholder nobody edited since the importer created it. */
bool IsPristineStub(const UObject* Object)
{
	const UlilToonUnityReferenceStubData* Data = FindStubData(Object);
	return Data && !Data->Fingerprint.IsEmpty() && Data->Fingerprint == ComputeStubFingerprint(Object);
}

struct FProviderCandidate
{
	FSoftObjectPath Asset;
	FString SourceHash;
	FDateTime ImportedAt;
	FString SessionPath;
};

/** guid|fileID|provider role -> candidates, earliest import first. */
using FProviderIndex = TMap<FString, TArray<FProviderCandidate>>;

FDateTime GetSessionImportTime(const UlilToonUnityPackageImportSession& Session)
{
	if (Session.ImportedAtUtc.GetTicks() != 0)
	{
		return Session.ImportedAtUtc;
	}
	if (Session.LastReport && Session.LastReport->ImportedAtUtc.GetTicks() != 0)
	{
		return Session.LastReport->ImportedAtUtc;
	}
	const FString PackageName = Session.GetOutermost()->GetName();
	if (FPackageName::IsValidLongPackageName(PackageName))
	{
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(
			*FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));
		if (Stamp != FDateTime::MinValue())
		{
			return Stamp;
		}
	}
	return FDateTime::UtcNow();
}

/** Calls Visit(Guid, FileId, Role, Asset, SourceHash) for each asset the session provides to other imports. */
template <typename FVisit>
void ForEachProvidedAsset(const UlilToonUnityPackageImportSession& Session, FVisit&& Visit)
{
	for (const FlilToonUnityPackageGuidMapping& Mapping : Session.GuidMappings)
	{
		if (Mapping.UnityGuid.IsEmpty() || Mapping.UEAssetPath.IsNull())
		{
			continue;
		}
		if (GetProductsForProviderRole(Mapping.Role).IsEmpty())
		{
			continue;
		}
		Visit(Mapping.UnityGuid.ToLower(), Mapping.UnityFileId, Mapping.Role, Mapping.UEAssetPath, Mapping.SourceHash);
	}
}

void AddSessionToIndex(const UlilToonUnityPackageImportSession& Session, FProviderIndex& Index)
{
	const FDateTime ImportedAt = GetSessionImportTime(Session);
	const FString SessionPath = Session.GetPathName();
	ForEachProvidedAsset(Session, [&](const FString& Guid, int64 FileId, const FString& Role, const FSoftObjectPath& Asset, const FString& SourceHash)
	{
		Index.FindOrAdd(MakeKey(Guid, FileId, *Role)).Add({ Asset, SourceHash, ImportedAt, SessionPath });
	});
}

FProviderIndex BuildProviderIndex(const UlilToonUnityPackageImportSession* ExcludedSession)
{
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	if (Registry.IsLoadingAssets())
	{
		Registry.WaitForCompletion();
	}
	FARFilter Filter;
	Filter.ClassPaths.Add(UlilToonUnityPackageImportSession::StaticClass()->GetClassPathName());
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);

	TSet<const UlilToonUnityPackageImportSession*> Sessions;
	for (const FAssetData& AssetData : Assets)
	{
		if (const UlilToonUnityPackageImportSession* Session = Cast<UlilToonUnityPackageImportSession>(AssetData.GetAsset()))
		{
			Sessions.Add(Session);
		}
	}
	// Include imports made in this editor session that have not been saved yet.
	for (TObjectIterator<UlilToonUnityPackageImportSession> It; It; ++It)
	{
		if (IsValid(*It) && !It->HasAnyFlags(RF_ClassDefaultObject))
		{
			Sessions.Add(*It);
		}
	}

	FProviderIndex Index;
	for (const UlilToonUnityPackageImportSession* Session : Sessions)
	{
		if (Session != ExcludedSession)
		{
			AddSessionToIndex(*Session, Index);
		}
	}
	for (TPair<FString, TArray<FProviderCandidate>>& Pair : Index)
	{
		Pair.Value.Sort([](const FProviderCandidate& A, const FProviderCandidate& B)
		{
			return A.ImportedAt != B.ImportedAt ? A.ImportedAt < B.ImportedAt : A.SessionPath < B.SessionPath;
		});
	}
	return Index;
}

struct FChosenProvider
{
	UObject* Asset = nullptr;
	FString SourceHash;
	FString SessionPath;
	/** Later imports of the same Unity asset with different source content. */
	TArray<FString> ConflictingSessions;
};

/** The earliest import wins, so a direct reference and a redirector agree in either order. */
FChosenProvider ChooseProvider(const FProviderIndex& Index, const FString& Guid, int64 FileId, EUnityExternalReferenceProduct Product)
{
	FChosenProvider Result;
	const TArray<FProviderCandidate>* Candidates = Index.Find(MakeKey(Guid, FileId, GetProductInfo(Product).ProviderRole));
	if (!Candidates)
	{
		return Result;
	}
	UClass* ExpectedClass = GetExpectedClass(Product);
	for (const FProviderCandidate& Candidate : *Candidates)
	{
		if (!Result.Asset)
		{
			UObject* Asset = Candidate.Asset.TryLoad();
			if (IsValid(Asset) && Asset->IsA(ExpectedClass) && !FindStubData(Asset))
			{
				Result.Asset = Asset;
				Result.SourceHash = Candidate.SourceHash;
				Result.SessionPath = Candidate.SessionPath;
			}
			continue;
		}
		if (!Result.SourceHash.IsEmpty() && !Candidate.SourceHash.IsEmpty() && Candidate.SourceHash != Result.SourceHash)
		{
			Result.ConflictingSessions.AddUnique(Candidate.SessionPath);
		}
	}
	return Result;
}

struct FStubReplacement
{
	UObject* Stub = nullptr;
	UObject* Asset = nullptr;
};
}

class FUnityExternalReferenceState
{
public:
	struct FResolved
	{
		UObject* Object = nullptr;
		int32 SessionEntryIndex = INDEX_NONE;
	};

	FlilToonUnityPackageImportContext* Owner = nullptr;
	FString Root;
	bool bRootScanned = false;
	bool bIndexBuilt = false;
	FProviderIndex Index;
	/** guid|fileID|product -> what this import bound it to (nullptr when it was rejected). */
	TMap<FString, FResolved> Resolved;
	/** The reference each returned object stands for, to find the UE Standard counterpart. */
	TMap<UObject*, FUnityObjectRefLite> ReferencesByObject;
	TSet<UObject*> ExternalObjects;
	TArray<UObject*> CreatedStubs;
	/** Unedited placeholders found at addresses whose asset an earlier import now provides. */
	TArray<UObject*> EncounteredStubs;
	TArray<UPackage*> ModifiedPackages;

	void Forget(UObject* Object)
	{
		ExternalObjects.Remove(Object);
		ReferencesByObject.Remove(Object);
		CreatedStubs.Remove(Object);
		EncounteredStubs.Remove(Object);
		for (TPair<FString, FResolved>& Pair : Resolved)
		{
			if (Pair.Value.Object == Object)
			{
				Pair.Value.Object = nullptr;
			}
		}
	}
};

namespace
{
FUnityExternalReferenceState& GetState(const FlilToonUnityPackageImportContext& Context)
{
	if (!Context.ExternalReferences)
	{
		Context.ExternalReferences = MakeShared<FUnityExternalReferenceState>();
		// Resolution reports diagnostics and tracks the placeholders it creates, while the
		// material translator reaches it through a const context.
		Context.ExternalReferences->Owner = const_cast<FlilToonUnityPackageImportContext*>(&Context);
		Context.ExternalReferences->Root = NormalizeRoot(Context.Options.UnityReferenceRoot);
	}
	return *Context.ExternalReferences;
}

void EnsureRootScanned(FUnityExternalReferenceState& State)
{
	if (!State.bRootScanned)
	{
		State.bRootScanned = true;
		IAssetRegistry::GetChecked().ScanPathsSynchronous({ State.Root }, false);
	}
}

/** Unity GUIDs are 32 hex digits; anything else cannot name an address package. */
bool IsUnityGuid(const FString& LowerGuid)
{
	return LowerGuid.Len() == 32 && Algo::AllOf(LowerGuid, [](TCHAR Char) { return FChar::IsHexDigit(Char); });
}

bool IsGuidInPackage(const FlilToonUnityPackageImportContext& Context, const FString& LowerGuid)
{
	FUnityPackageFileEntry* const* Entry = Context.EntriesByGuid.Find(LowerGuid);
	return Entry && *Entry && (*Entry)->bHasAsset;
}

UTexture2D* CreateTextureStub(UPackage* Package, const FString& Name, EUnityExternalReferenceProduct Product)
{
	UTexture2D* Texture = NewObject<UTexture2D>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
	if (!Texture)
	{
		return nullptr;
	}
	// BGRA of Unity's default textures: white, a flat tangent-space normal ("bump"), black and gray.
	const bool bNormalMap = Product == EUnityExternalReferenceProduct::NormalTexture;
	uint8 Pixel[4] = { 255, 255, 255, 255 };
	if (bNormalMap)
	{
		Pixel[1] = 128;
		Pixel[2] = 128;
	}
	else if (Product == EUnityExternalReferenceProduct::BlackTexture)
	{
		Pixel[0] = Pixel[1] = Pixel[2] = Pixel[3] = 0;
	}
	else if (Product == EUnityExternalReferenceProduct::GrayTexture)
	{
		Pixel[0] = Pixel[1] = Pixel[2] = Pixel[3] = 128;
	}
	TArray<uint8> SourceData;
	for (int32 Index = 0; Index < 4 * 4; ++Index)
	{
		SourceData.Append(Pixel, UE_ARRAY_COUNT(Pixel));
	}
	Texture->Source.Init(4, 4, 1, 1, TSF_BGRA8, SourceData.GetData());
	Texture->SRGB = !bNormalMap;
	Texture->CompressionSettings = bNormalMap ? TC_Normalmap : TC_Default;
	Texture->PostEditChange();
	return Texture;
}

UTextureCube* CreateTextureCubeStub(UPackage* Package, const FString& Name)
{
	UTextureCube* TextureCube = NewObject<UTextureCube>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
	if (!TextureCube)
	{
		return nullptr;
	}
	TArray<uint8> SourceData;
	SourceData.Init(255, 4 * 4 * 4 * 6);
	TextureCube->Source.Init(4, 4, 6, 1, TSF_BGRA8, SourceData.GetData());
	TextureCube->SRGB = true;
	TextureCube->PostEditChange();
	return TextureCube;
}

/**
 * Unity draws a missing material in a submesh slot with its conspicuous error shader and
 * skips one in an additional draw; the placeholders do the same until the real material
 * replaces them.
 */
FlilToonMaterialDefinition MakeMaterialStubDefinition(bool bAdditionalDraw)
{
	FlilToonMaterialDefinition Definition;
	Definition.Outline.bUseOutline = false;
	Definition.Lighting.bUseShadow = false;
	if (bAdditionalDraw)
	{
		// The same as the generated invisible material for inactive renderers.
		Definition.Main.bInvisible = true;
		Definition.Main.BaseColor = FLinearColor::Transparent;
		Definition.RenderState.BlendMode = ElilToonBlendMode::Cutout;
		Definition.Main.AlphaCutoff = 0.5f;
	}
	else
	{
		Definition.Main.BaseColor = FLinearColor(1.0f, 0.0f, 1.0f, 1.0f);
		Definition.RenderState.BlendMode = ElilToonBlendMode::Opaque;
	}
	return Definition;
}

UObject* CreateMaterialStub(FlilToonUnityPackageImportContext& Context, UPackage* Package, const FString& Name, EUnityExternalReferenceProduct Product)
{
	const bool bUEStandard = Product == EUnityExternalReferenceProduct::UEStandardMaterial;
	FString ParentError;
	UMaterial* Parent = bUEStandard
		? ::lilToon::Editor::LoadUEStandardParentMaterial(ParentError)
		: ::lilToon::Editor::LoadDefaultLitParentMaterial(ParentError);
	if (!Parent)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error,
			bUEStandard ? TEXT("MissingUEStandardParent") : TEXT("MissingDefaultLitParent"), ParentError);
		return nullptr;
	}

	const FlilToonMaterialDefinition StubDefinition =
		MakeMaterialStubDefinition(Product == EUnityExternalReferenceProduct::lilToonAdditionalDrawMaterial);
	UMaterialInstanceConstant* Material = nullptr;
	if (bUEStandard)
	{
		Material = NewObject<UMaterialInstanceConstant>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
		Material->SetParentEditorOnly(Parent);
		UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(Material, StubDefinition);
	}
	else
	{
		UlilToonMaterialInstance* lilToonMaterial = NewObject<UlilToonMaterialInstance>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
		lilToonMaterial->SetParentEditorOnly(Parent);
		// Also applies the UE Standard parameter overrides to the new instance.
		lilToonMaterial->SetMaterialDefinition(StubDefinition);
		Material = lilToonMaterial;
	}
	::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Material);
	return Material;
}

UObject* CreateStub(
	FUnityExternalReferenceState& State,
	const FAddress& Address,
	const FString& Guid,
	int64 FileId,
	EUnityExternalReferenceProduct Product)
{
	FlilToonUnityPackageImportContext& Context = *State.Owner;
	UPackage* Package = CreatePackage(*Address.PackageName);
	if (!Package)
	{
		return nullptr;
	}

	UObject* Stub = nullptr;
	switch (Product)
	{
	case EUnityExternalReferenceProduct::Texture:
	case EUnityExternalReferenceProduct::NormalTexture:
	case EUnityExternalReferenceProduct::BlackTexture:
	case EUnityExternalReferenceProduct::GrayTexture:
		Stub = CreateTextureStub(Package, Address.ObjectName, Product);
		break;
	case EUnityExternalReferenceProduct::TextureCube:
		Stub = CreateTextureCubeStub(Package, Address.ObjectName);
		break;
	case EUnityExternalReferenceProduct::lilToonMaterial:
	case EUnityExternalReferenceProduct::lilToonAdditionalDrawMaterial:
	case EUnityExternalReferenceProduct::UEStandardMaterial:
		Stub = CreateMaterialStub(Context, Package, Address.ObjectName, Product);
		break;
	}
	if (!Stub)
	{
		return nullptr;
	}

	UlilToonUnityReferenceStubData* Data = NewObject<UlilToonUnityReferenceStubData>(Stub);
	Data->UnityGuid = Guid;
	Data->UnityFileId = FileId;
	Data->Product = GetProductInfo(Product).Name;
	Data->ExpectedClass = GetExpectedClass(Product)->GetPathName();
	Data->CreatedBySession = FSoftObjectPath(Context.Session.Get());
	CastChecked<IInterface_AssetUserData>(Stub)->AddAssetUserData(Data);
	Data->Fingerprint = ComputeStubFingerprint(Stub);

	FAssetRegistryModule::AssetCreated(Stub);
	Package->MarkPackageDirty();
	Context.TrackCreatedAsset(Stub);
	State.CreatedStubs.Add(Stub);
	State.ModifiedPackages.AddUnique(Package);
	return Stub;
}

void AddReferencer(FUnityExternalReferenceState& State, const FUnityExternalReferenceState::FResolved& Resolved, const FString& Referencer)
{
	UlilToonUnityPackageImportSession* Session = State.Owner->Session.Get();
	if (Session && Session->ExternalReferences.IsValidIndex(Resolved.SessionEntryIndex) && !Referencer.IsEmpty())
	{
		Session->ExternalReferences[Resolved.SessionEntryIndex].Referencers.AddUnique(Referencer);
	}
}

void RecordReference(
	FUnityExternalReferenceState& State,
	FUnityExternalReferenceState::FResolved& Resolved,
	const FString& Guid,
	int64 FileId,
	EUnityExternalReferenceProduct Product,
	const FString& Referencer,
	const FAddress& Address,
	ElilToonUnityExternalReferenceResolution Resolution,
	const FString& ProviderSession)
{
	FlilToonUnityPackageImportContext& Context = *State.Owner;
	const FProductInfo& Info = GetProductInfo(Product);
	if (UlilToonUnityPackageImportSession* Session = Context.Session.Get())
	{
		FlilToonUnityPackageExternalReference& Entry = Session->ExternalReferences.AddDefaulted_GetRef();
		Entry.UnityGuid = Guid;
		Entry.UnityFileId = FileId;
		Entry.Product = Info.Name;
		Entry.AddressPath = Address.GetObjectPath();
		Entry.ResolvedAsset = FSoftObjectPath(Resolved.Object);
		Entry.Resolution = Resolution;
		Resolved.SessionEntryIndex = Session->ExternalReferences.Num() - 1;
		AddReferencer(State, Resolved, Referencer);
		Session->MarkPackageDirty();
	}

	const FString AssetPath = Resolved.Object->GetPathName();
	switch (Resolution)
	{
	case ElilToonUnityExternalReferenceResolution::Stub:
		if (Context.Report)
		{
			Context.Report->MissingDependencies.AddUnique(
				FString::Printf(TEXT("%s -> %s (placeholder %s)"), *Referencer, *Guid, *AssetPath));
		}
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceStub"),
			FString::Printf(
				TEXT("%s: %s %s:%lld is not in this package and no earlier import provides it. The placeholder %s is used until the package that contains it is imported."),
				*Referencer, Info.Name, *Guid, FileId, *AssetPath),
			Guid, FString(), Resolved.Object);
		break;
	case ElilToonUnityExternalReferenceResolution::Direct:
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("ExternalReferenceResolved"),
			FString::Printf(TEXT("%s: %s %s:%lld is not in this package; using %s from the earlier import %s."),
				*Referencer, Info.Name, *Guid, FileId, *AssetPath, *ProviderSession),
			Guid, FString(), Resolved.Object);
		break;
	case ElilToonUnityExternalReferenceResolution::Redirector:
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("ExternalReferenceResolved"),
			FString::Printf(TEXT("%s: %s %s:%lld is not in this package; using %s through the redirector %s."),
				*Referencer, Info.Name, *Guid, FileId, *AssetPath, *Address.GetObjectPath().ToString()),
			Guid, FString(), Resolved.Object);
		break;
	case ElilToonUnityExternalReferenceResolution::UserAsset:
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("ExternalReferenceUserAsset"),
			FString::Printf(TEXT("%s: %s %s:%lld is not in this package; using the asset placed at %s."),
				*Referencer, Info.Name, *Guid, FileId, *AssetPath),
			Guid, FString(), Resolved.Object);
		break;
	}
}

/**
 * Repoints loaded referencers in memory and leaves a redirector to the real asset in each
 * placeholder's package. Referencer packages keep their dirty state: their saved
 * references still name the address and follow the redirector when loaded.
 */
int32 ReplaceStubsWithRedirectors(
	const TArray<FStubReplacement>& Replacements,
	TArray<UPackage*>& InOutModifiedPackages,
	FUnityExternalReferenceState* State)
{
	if (Replacements.IsEmpty())
	{
		return 0;
	}

	TMap<UObject*, UObject*> ReplacementMap;
	TArray<UObject*> Stubs;
	TSet<UObject*> IgnoredObjects;
	for (const FStubReplacement& Replacement : Replacements)
	{
		ReplacementMap.Add(Replacement.Stub, Replacement.Asset);
		Stubs.Add(Replacement.Stub);
		IgnoredObjects.Add(Replacement.Stub);
		TArray<UObject*> InnerObjects;
		GetObjectsWithOuter(Replacement.Stub, InnerObjects);
		IgnoredObjects.Append(InnerObjects);
	}

	const TArray<UObject*> Referencers = FReferencerFinder::GetAllReferencers(Stubs, &IgnoredObjects);
	TMap<UPackage*, bool> WasDirty;
	for (UObject* Referencer : Referencers)
	{
		if (IsValid(Referencer))
		{
			UPackage* Package = Referencer->GetPackage();
			if (!WasDirty.Contains(Package))
			{
				WasDirty.Add(Package, Package->IsDirty());
			}
		}
	}
	for (UObject* Referencer : Referencers)
	{
		if (IsValid(Referencer))
		{
			FArchiveReplaceObjectRef<UObject> ReplaceAr(
				Referencer, ReplacementMap, EArchiveReplaceObjectFlags::IgnoreOuterRef | EArchiveReplaceObjectFlags::IgnoreArchetypeRef);
		}
	}

	{
		// Refresh only what renders the swapped objects. Meshes are not edited here:
		// PostEditChange on them could rebuild their render data.
		FMaterialUpdateContext MaterialUpdate;
		TSet<USkinnedAsset*> SkinnedAssets;
		TArray<UStaticMesh*> StaticMeshes;
		for (UObject* Referencer : Referencers)
		{
			if (!IsValid(Referencer))
			{
				continue;
			}
			if (UMaterialInterface* Material = Cast<UMaterialInterface>(Referencer))
			{
				MaterialUpdate.AddMaterialInterface(Material);
				Material->PostEditChange();
			}
			else if (UPrimitiveComponent* Component = Cast<UPrimitiveComponent>(Referencer))
			{
				Component->MarkRenderStateDirty();
			}
			else if (USkinnedAsset* SkinnedAsset = Cast<USkinnedAsset>(Referencer))
			{
				SkinnedAssets.Add(SkinnedAsset);
			}
			else if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Referencer))
			{
				StaticMeshes.AddUnique(StaticMesh);
			}
		}
		for (USkinnedAsset* SkinnedAsset : SkinnedAssets)
		{
			FSkinnedMeshComponentRecreateRenderStateContext RecreateRenderState(SkinnedAsset);
		}
		if (StaticMeshes.Num() > 0)
		{
			FStaticMeshComponentRecreateRenderStateContext RecreateRenderState(StaticMeshes, false);
		}
	}

	for (const TPair<UPackage*, bool>& Pair : WasDirty)
	{
		if (!Pair.Value && Pair.Key->IsDirty())
		{
			Pair.Key->SetDirtyFlag(false);
		}
	}

	for (const FStubReplacement& Replacement : Replacements)
	{
		UObject* Stub = Replacement.Stub;
		UPackage* Package = Stub->GetPackage();
		const FName Name = Stub->GetFName();
		FAssetRegistryModule::AssetDeleted(Stub);
		Stub->ClearFlags(RF_Public | RF_Standalone);
		Stub->Rename(
			*MakeUniqueObjectName(GetTransientPackage(), Stub->GetClass(), FName(*(Name.ToString() + TEXT("_Resolved")))).ToString(),
			GetTransientPackage(),
			REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		if (State)
		{
			State->Forget(Stub);
		}
		Stub->MarkAsGarbage();

		UObjectRedirector* Redirector = NewObject<UObjectRedirector>(Package, Name, RF_Standalone | RF_Public);
		Redirector->DestinationObject = Replacement.Asset;
		FAssetRegistryModule::AssetCreated(Redirector);
		Package->MarkPackageDirty();
		InOutModifiedPackages.AddUnique(Package);
	}
	return Replacements.Num();
}

void SaveReferencePackages(const TArray<UPackage*>& Packages, FUnityReferenceCommandResult& Result)
{
	if (Packages.IsEmpty())
	{
		return;
	}
	if (!UEditorLoadingAndSavingUtils::SavePackages(Packages, true))
	{
		Result.Warnings.Add(TEXT("Some Unity reference packages could not be saved; save them from the Content Browser."));
	}
}

UObject* FindSessionAsset(const UlilToonUnityPackageImportSession& Session, const FString& Guid, int64 FileId, const FString& Role, FString* OutSourceHash = nullptr)
{
	for (const FlilToonUnityPackageGuidMapping& Mapping : Session.GuidMappings)
	{
		if (Mapping.UnityFileId == FileId && Mapping.Role == Role && Mapping.UnityGuid.Equals(Guid, ESearchCase::IgnoreCase))
		{
			if (OutSourceHash)
			{
				*OutSourceHash = Mapping.SourceHash;
			}
			return Mapping.UEAssetPath.TryLoad();
		}
	}
	return nullptr;
}
}

UObject* ResolveExternalUnityReference(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	EUnityExternalReferenceProduct Product,
	const FString& Referencer)
{
	if (!Context.Options.bResolveReferencesAcrossImports || !Reference.IsValid() || !Context.Session)
	{
		return nullptr;
	}
	const FString Guid = Reference.Guid.ToLower();
	// Built-in resources (Library/unity default resources and the like) have zero-prefixed GUIDs.
	if (!IsUnityGuid(Guid) || Guid.StartsWith(TEXT("0000000000000000")) || IsGuidInPackage(Context, Guid))
	{
		return nullptr;
	}

	FUnityExternalReferenceState& State = GetState(Context);
	FlilToonUnityPackageImportContext& Owner = *State.Owner;
	const FProductInfo& Info = GetProductInfo(Product);
	const FString Key = MakeKey(Guid, Reference.FileId, Info.Name);
	if (const FUnityExternalReferenceState::FResolved* Existing = State.Resolved.Find(Key))
	{
		AddReferencer(State, *Existing, Referencer);
		return Existing->Object;
	}
	State.Resolved.Add(Key);

	if (Reference.FileId != Info.FileId)
	{
		AddDiagnostic(Owner, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceTypeMismatch"),
			FString::Printf(
				TEXT("%s refers to Unity object %s:%lld, which is not in this package and cannot be used as a %s (fileID %lld). It stays unresolved."),
				*Referencer, *Guid, Reference.FileId, Info.Name, Info.FileId),
			Guid);
		return nullptr;
	}

	EnsureRootScanned(State);
	const FAddress Address = MakeAddress(State.Root, Guid, Reference.FileId, Product);
	UClass* ExpectedClass = GetExpectedClass(Product);
	UObject* Object = nullptr;
	ElilToonUnityExternalReferenceResolution Resolution = ElilToonUnityExternalReferenceResolution::Stub;
	FString ProviderSession;

	UObject* AddressObject = FindAddressObject(Address);
	UObject* PristineStub = nullptr;
	if (UObjectRedirector* Redirector = Cast<UObjectRedirector>(AddressObject))
	{
		UObject* Destination = FollowRedirector(Redirector);
		if (IsValid(Destination) && Destination->IsA(ExpectedClass))
		{
			Object = Destination;
			Resolution = ElilToonUnityExternalReferenceResolution::Redirector;
		}
		else
		{
			AddDiagnostic(Owner, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceRedirectorBroken"),
				FString::Printf(TEXT("%s: the redirector %s does not lead to a %s. Run Resolve Unity References Now on an Import Report, or remove it."),
					*Referencer, *Address.GetObjectPath().ToString(), *ExpectedClass->GetName()),
				Guid);
		}
	}
	else if (AddressObject)
	{
		if (IsPristineStub(AddressObject))
		{
			PristineStub = AddressObject;
		}
		else if (AddressObject->IsA(ExpectedClass))
		{
			Object = AddressObject;
			Resolution = ElilToonUnityExternalReferenceResolution::UserAsset;
		}
		else
		{
			AddDiagnostic(Owner, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceTypeMismatch"),
				FString::Printf(TEXT("%s: %s is a %s, not a %s. It stays unresolved."),
					*Referencer, *AddressObject->GetPathName(), *AddressObject->GetClass()->GetName(), *ExpectedClass->GetName()),
				Guid);
			return nullptr;
		}
	}

	if (!Object)
	{
		if (!State.bIndexBuilt)
		{
			State.bIndexBuilt = true;
			State.Index = BuildProviderIndex(Owner.Session.Get());
		}
		const FChosenProvider Provider = ChooseProvider(State.Index, Guid, Reference.FileId, Product);
		if (Provider.ConflictingSessions.Num() > 0)
		{
			AddDiagnostic(Owner, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceProviderConflict"),
				FString::Printf(TEXT("%s: %s:%lld was imported more than once with different content. Using the earliest import %s; later imports: %s."),
					*Referencer, *Guid, Reference.FileId, *Provider.SessionPath, *FString::Join(Provider.ConflictingSessions, TEXT(", "))),
				Guid);
		}
		if (Provider.Asset)
		{
			Object = Provider.Asset;
			Resolution = ElilToonUnityExternalReferenceResolution::Direct;
			ProviderSession = Provider.SessionPath;
			if (PristineStub)
			{
				State.EncounteredStubs.AddUnique(PristineStub);
			}
		}
	}
	if (!Object && PristineStub)
	{
		Object = PristineStub;
	}
	if (!Object && !AddressObject)
	{
		Object = CreateStub(State, Address, Guid, Reference.FileId, Product);
	}
	if (!Object)
	{
		return nullptr;
	}

	FUnityExternalReferenceState::FResolved& Resolved = State.Resolved.FindChecked(Key);
	Resolved.Object = Object;
	State.ExternalObjects.Add(Object);
	FUnityObjectRefLite NormalizedReference = Reference;
	NormalizedReference.Guid = Guid;
	State.ReferencesByObject.Add(Object, NormalizedReference);
	RecordReference(State, Resolved, Guid, Reference.FileId, Product, Referencer, Address, Resolution, ProviderSession);
	return Object;
}

UTexture2D* ResolveExternalUnityTexture(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	EUnityExternalTextureDefault Default,
	const FString& Referencer)
{
	EUnityExternalReferenceProduct Product = EUnityExternalReferenceProduct::Texture;
	switch (Default)
	{
	case EUnityExternalTextureDefault::Bump: Product = EUnityExternalReferenceProduct::NormalTexture; break;
	case EUnityExternalTextureDefault::Black: Product = EUnityExternalReferenceProduct::BlackTexture; break;
	case EUnityExternalTextureDefault::Gray: Product = EUnityExternalReferenceProduct::GrayTexture; break;
	case EUnityExternalTextureDefault::White: break;
	}
	return Cast<UTexture2D>(ResolveExternalUnityReference(Context, Reference, Product, Referencer));
}

UTextureCube* ResolveExternalUnityTextureCube(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	const FString& Referencer)
{
	return Cast<UTextureCube>(ResolveExternalUnityReference(Context, Reference, EUnityExternalReferenceProduct::TextureCube, Referencer));
}

UlilToonMaterialInstance* ResolveExternalUnityMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	const FString& Referencer,
	bool bAdditionalDraw)
{
	return Cast<UlilToonMaterialInstance>(ResolveExternalUnityReference(
		Context, Reference,
		bAdditionalDraw ? EUnityExternalReferenceProduct::lilToonAdditionalDrawMaterial : EUnityExternalReferenceProduct::lilToonMaterial,
		Referencer));
}

bool IsExternalUnityReferenceObject(const FlilToonUnityPackageImportContext& Context, const UObject* Object)
{
	return Object && Context.ExternalReferences && Context.ExternalReferences->ExternalObjects.Contains(const_cast<UObject*>(Object));
}

UMaterialInterface* FindExternalUEStandardMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const UMaterialInterface* lilToonMaterial)
{
	if (!Context.ExternalReferences)
	{
		return nullptr;
	}
	const FUnityObjectRefLite* Found =
		Context.ExternalReferences->ReferencesByObject.Find(const_cast<UMaterialInterface*>(lilToonMaterial));
	if (!Found)
	{
		return nullptr;
	}
	// A copy: resolving adds to ReferencesByObject, which can move its values.
	const FUnityObjectRefLite Reference = *Found;
	return Cast<UMaterialInterface>(ResolveExternalUnityReference(
		Context, Reference, EUnityExternalReferenceProduct::UEStandardMaterial,
		FString::Printf(TEXT("UE Standard copy of %s"), *GetNameSafe(lilToonMaterial))));
}

bool IsUnityReferenceStub(const UObject* Object)
{
	return FindStubData(Object) != nullptr;
}

TArray<FSoftObjectPath> GetCreatedUnityReferenceStubPaths(const FlilToonUnityPackageImportContext& Context)
{
	TArray<FSoftObjectPath> Paths;
	if (Context.ExternalReferences)
	{
		for (const UObject* Stub : Context.ExternalReferences->CreatedStubs)
		{
			Paths.Add(FSoftObjectPath(Stub));
		}
	}
	return Paths;
}

void AddExternalUnityReferenceObjects(const FUnityExternalReferenceState& State, FReferenceCollector& Collector)
{
	const auto Add = [&Collector](UObject* Object)
	{
		if (Object)
		{
			TObjectPtr<UObject> Reference = Object;
			Collector.AddReferencedObject(Reference);
		}
	};
	for (const TPair<FString, FUnityExternalReferenceState::FResolved>& Pair : State.Resolved)
	{
		Add(Pair.Value.Object);
	}
	for (UObject* Object : State.ExternalObjects)
	{
		Add(Object);
	}
	for (UObject* Object : State.CreatedStubs)
	{
		Add(Object);
	}
	for (UObject* Object : State.EncounteredStubs)
	{
		Add(Object);
	}
	for (UPackage* Package : State.ModifiedPackages)
	{
		Add(Package);
	}
}

bool ValidateUnityReferenceRoot(const FString& InRoot, const FString& DestinationRoot, FString& OutError)
{
	const FString Root = NormalizeRoot(InRoot);
	if (!FPackageName::IsValidLongPackageName(Root))
	{
		OutError = FString::Printf(TEXT("Unity Reference Root '%s' is not a content folder such as /Game/lilToonUnityRefs."), *Root);
		return false;
	}
	const FString Destination = NormalizeRoot(DestinationRoot);
	const auto IsWithin = [](const FString& Path, const FString& Folder)
	{
		return Path.Equals(Folder, ESearchCase::IgnoreCase) || Path.StartsWith(Folder + TEXT("/"), ESearchCase::IgnoreCase);
	};
	if (IsWithin(Destination, Root) || IsWithin(Root, Destination))
	{
		OutError = FString::Printf(
			TEXT("Unity Reference Root '%s' and the import destination '%s' must be separate folders."), *Root, *Destination);
		return false;
	}
	return true;
}

void FinalizeExternalUnityReferences(FlilToonUnityPackageImportContext& Context, TArray<UPackage*>& OutModifiedPackages)
{
	OutModifiedPackages.Reset();
	if (!Context.Options.bResolveReferencesAcrossImports || !Context.Session)
	{
		return;
	}
	FUnityExternalReferenceState& State = GetState(Context);
	EnsureRootScanned(State);

	struct FAddressKey
	{
		FString Guid;
		int64 FileId = 0;
		EUnityExternalReferenceProduct Product = EUnityExternalReferenceProduct::Texture;
	};
	TArray<FAddressKey> Keys;
	TSet<FString> SeenKeys;
	const auto AddKey = [&](const FString& Guid, int64 FileId, EUnityExternalReferenceProduct Product)
	{
		if (!SeenKeys.Contains(MakeKey(Guid, FileId, GetProductInfo(Product).Name)))
		{
			SeenKeys.Add(MakeKey(Guid, FileId, GetProductInfo(Product).Name));
			Keys.Add({ Guid.ToLower(), FileId, Product });
		}
	};
	for (const FlilToonUnityPackageGuidMapping& Mapping : Context.Session->GuidMappings)
	{
		if (Mapping.UnityFileId != 0)
		{
			for (EUnityExternalReferenceProduct Product : GetProductsForProviderRole(Mapping.Role))
			{
				AddKey(Mapping.UnityGuid, Mapping.UnityFileId, Product);
			}
		}
	}
	for (const UObject* Stub : State.EncounteredStubs)
	{
		const UlilToonUnityReferenceStubData* Data = FindStubData(Stub);
		EUnityExternalReferenceProduct Product;
		if (Data && TryParseProduct(Data->Product, Product))
		{
			AddKey(Data->UnityGuid, Data->UnityFileId, Product);
		}
	}

	const FProviderIndex Index = BuildProviderIndex(nullptr);
	TArray<FStubReplacement> Replacements;
	TArray<FString> ReplacedAddresses;
	for (const FAddressKey& Key : Keys)
	{
		const FAddress Address = MakeAddress(State.Root, Key.Guid, Key.FileId, Key.Product);
		UObject* AddressObject = FindAddressObject(Address);
		if (!AddressObject)
		{
			continue;
		}
		const FProductInfo& Info = GetProductInfo(Key.Product);
		if (UObjectRedirector* Redirector = Cast<UObjectRedirector>(AddressObject))
		{
			// The address already belongs to an earlier import; tell when this one differs.
			FString OwnSourceHash;
			UObject* OwnAsset = FindSessionAsset(*Context.Session, Key.Guid, Key.FileId, Info.ProviderRole, &OwnSourceHash);
			UObject* Destination = FollowRedirector(Redirector);
			if (OwnAsset && Destination && OwnAsset != Destination)
			{
				const FChosenProvider Earliest = ChooseProvider(Index, Key.Guid, Key.FileId, Key.Product);
				if (!OwnSourceHash.IsEmpty() && !Earliest.SourceHash.IsEmpty() && OwnSourceHash != Earliest.SourceHash)
				{
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceProviderConflict"),
						FString::Printf(TEXT("%s keeps pointing at %s, which an earlier import made from different content. Use 'Use This Import for Shared Unity References' on this Import Report to switch."),
							*Address.GetObjectPath().ToString(), *Destination->GetPathName()),
						Key.Guid, FString(), OwnAsset);
				}
			}
			continue;
		}
		if (!IsUnityReferenceStub(AddressObject))
		{
			continue;
		}
		if (!IsPristineStub(AddressObject))
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExternalReferenceStubEdited"),
				FString::Printf(TEXT("The placeholder %s was edited, so it was kept. Use 'Use This Import for Shared Unity References' on this Import Report to replace it."),
					*AddressObject->GetPathName()),
				Key.Guid, FString(), AddressObject);
			continue;
		}
		const FChosenProvider Provider = ChooseProvider(Index, Key.Guid, Key.FileId, Key.Product);
		if (Provider.Asset && Provider.Asset->IsA(AddressObject->GetClass()))
		{
			Replacements.Add({ AddressObject, Provider.Asset });
			ReplacedAddresses.Add(Address.GetObjectPath().ToString() + TEXT(" -> ") + Provider.Asset->GetPathName());
		}
	}

	if (ReplaceStubsWithRedirectors(Replacements, State.ModifiedPackages, &State) > 0)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("ExternalReferencesReconciled"),
			FString::Printf(TEXT("Replaced %d placeholders that earlier imports left with redirectors: %s"),
				Replacements.Num(), *FString::Join(ReplacedAddresses, TEXT("; "))));
	}
	for (UPackage* Package : State.ModifiedPackages)
	{
		if (IsValid(Package))
		{
			OutModifiedPackages.AddUnique(Package);
		}
	}
}

FUnityReferenceCommandResult ResolveAllUnityReferencesNow()
{
	FUnityReferenceCommandResult Result;
	const FString Root = GetConfiguredReferenceRoot();
	if (!FPackageName::IsValidLongPackageName(Root))
	{
		Result.Warnings.Add(FString::Printf(TEXT("Unity Reference Root '%s' is not a content folder."), *Root));
		return Result;
	}

	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	Registry.ScanPathsSynchronous({ Root }, true);
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPath(FName(*Root), Assets, true);
	const FProviderIndex Index = BuildProviderIndex(nullptr);

	TArray<FStubReplacement> Replacements;
	for (const FAssetData& AssetData : Assets)
	{
		UObject* Object = LoadExactObject(AssetData.PackageName.ToString(), AssetData.AssetName.ToString());
		if (UObjectRedirector* Redirector = Cast<UObjectRedirector>(Object))
		{
			if (!IsValid(FollowRedirector(Redirector)))
			{
				Result.Warnings.Add(FString::Printf(TEXT("%s does not lead to an asset any more."), *Redirector->GetPathName()));
			}
			continue;
		}
		const UlilToonUnityReferenceStubData* Data = FindStubData(Object);
		EUnityExternalReferenceProduct Product;
		if (!Data || !TryParseProduct(Data->Product, Product))
		{
			continue;
		}
		if (!IsPristineStub(Object))
		{
			Result.Warnings.Add(FString::Printf(TEXT("%s was edited, so it was kept."), *Object->GetPathName()));
			continue;
		}
		const FChosenProvider Provider = ChooseProvider(Index, Data->UnityGuid, Data->UnityFileId, Product);
		if (Provider.Asset && Provider.Asset->IsA(Object->GetClass()))
		{
			Replacements.Add({ Object, Provider.Asset });
		}
	}

	TArray<UPackage*> ModifiedPackages;
	Result.ResolvedCount = ReplaceStubsWithRedirectors(Replacements, ModifiedPackages, nullptr);
	SaveReferencePackages(ModifiedPackages, Result);
	return Result;
}

FUnityReferenceCommandResult UseImportForSharedUnityReferences(UlilToonUnityPackageImportSession* Session)
{
	FUnityReferenceCommandResult Result;
	const FString Root = GetConfiguredReferenceRoot();
	if (!Session || !FPackageName::IsValidLongPackageName(Root))
	{
		Result.Warnings.Add(FString::Printf(TEXT("Unity Reference Root '%s' is not a content folder."), *Root));
		return Result;
	}
	IAssetRegistry::GetChecked().ScanPathsSynchronous({ Root }, true);

	TArray<FStubReplacement> Replacements;
	TArray<UPackage*> ModifiedPackages;
	TMap<FString, FSoftObjectPath> OwnAssetsByKey;
	ForEachProvidedAsset(*Session, [&](const FString& Guid, int64 FileId, const FString& Role, const FSoftObjectPath& AssetPath, const FString&)
	{
		UObject* Asset = AssetPath.TryLoad();
		if (!IsValid(Asset))
		{
			return;
		}
		for (EUnityExternalReferenceProduct Product : GetProductsForProviderRole(Role))
		{
			if (!Asset->IsA(GetExpectedClass(Product)))
			{
				continue;
			}
			OwnAssetsByKey.Add(MakeKey(Guid, FileId, GetProductInfo(Product).Name), AssetPath);
			const FAddress Address = MakeAddress(Root, Guid, FileId, Product);
			UObject* AddressObject = FindAddressObject(Address);
			if (UObjectRedirector* Redirector = Cast<UObjectRedirector>(AddressObject))
			{
				if (Redirector->DestinationObject != Asset)
				{
					Redirector->Modify();
					Redirector->DestinationObject = Asset;
					Redirector->MarkPackageDirty();
					ModifiedPackages.AddUnique(Redirector->GetPackage());
					++Result.RetargetedCount;
				}
			}
			else if (AddressObject && IsUnityReferenceStub(AddressObject) && AddressObject->IsA(GetExpectedClass(Product)))
			{
				// An explicit choice: replace the placeholder even if it was edited.
				Replacements.Add({ AddressObject, Asset });
			}
			else if (AddressObject)
			{
				Result.Warnings.Add(FString::Printf(TEXT("%s holds an asset someone placed there, so it was kept."), *AddressObject->GetPathName()));
			}
		}
	});

	// Imports that bound these assets directly keep their own references.
	TSet<const UlilToonUnityPackageImportSession*> OtherSessions;
	for (TObjectIterator<UlilToonUnityPackageImportSession> It; It; ++It)
	{
		if (IsValid(*It) && *It != Session && !It->HasAnyFlags(RF_ClassDefaultObject))
		{
			OtherSessions.Add(*It);
		}
	}
	FARFilter Filter;
	Filter.ClassPaths.Add(UlilToonUnityPackageImportSession::StaticClass()->GetClassPathName());
	TArray<FAssetData> SessionAssets;
	IAssetRegistry::GetChecked().GetAssets(Filter, SessionAssets);
	for (const FAssetData& AssetData : SessionAssets)
	{
		if (const UlilToonUnityPackageImportSession* Other = Cast<UlilToonUnityPackageImportSession>(AssetData.GetAsset()))
		{
			if (Other != Session)
			{
				OtherSessions.Add(Other);
			}
		}
	}
	for (const UlilToonUnityPackageImportSession* Other : OtherSessions)
	{
		for (const FlilToonUnityPackageExternalReference& Reference : Other->ExternalReferences)
		{
			const FSoftObjectPath* OwnAsset = OwnAssetsByKey.Find(MakeKey(Reference.UnityGuid, Reference.UnityFileId, *Reference.Product));
			if (OwnAsset && Reference.Resolution == ElilToonUnityExternalReferenceResolution::Direct && Reference.ResolvedAsset != *OwnAsset)
			{
				++Result.DirectReferenceCount;
			}
		}
	}

	Result.ResolvedCount = ReplaceStubsWithRedirectors(Replacements, ModifiedPackages, nullptr);
	SaveReferencePackages(ModifiedPackages, Result);
	return Result;
}
