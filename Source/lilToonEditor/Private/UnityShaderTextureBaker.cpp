#include "UnityShaderConversion.h"
#include "UnityExternalReferences.h"
#include "UnityPackageImportContext.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "Misc/SecureHash.h"
#include "UObject/Package.h"

namespace
{
bool ReadImage(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material, const FString& Key, FImage& Out)
{
	const auto* Env = Material.Textures.Find(Key);
	UTexture2D* Texture = Env ? Context.TexturesByGuid.FindRef(Env->Texture.Guid) : nullptr;
	FImage Source;
	if (!Texture || int64(Texture->Source.GetSizeX())*Texture->Source.GetSizeY() > 64*1024*1024 ||
		!Texture->Source.GetMipImage(Source, 0) || Source.NumSlices != 1) { return false; }
	bool SRGB = Texture->SRGB;
	ResolveUnityTextureSRGB(Context, Material, Key, SRGB);
	// Sample as Unity did, before compression. Alpha is never gamma-decoded.
	Source.GammaSpace = SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear;
	Source.CopyTo(Out, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	return Out.SizeX > 0 && Out.SizeY > 0;
}
FLinearColor Sample(const FImage& Image, float U, float V, TextureAddress AddressX=TA_Clamp, TextureAddress AddressY=TA_Clamp, TextureFilter Filter=TF_Bilinear)
{
	const float X = U * Image.SizeX - 0.5f, Y = V * Image.SizeY - 0.5f;
	auto Address=[](int32 I,int32 N,TextureAddress Mode)
	{
		if(Mode==TA_Wrap) { return (I%N+N)%N; }
		if(Mode==TA_Mirror) { I=(I%(2*N)+2*N)%(2*N); return I<N?I:2*N-1-I; }
		return FMath::Clamp(I,0,N-1);
	};
	const auto* Pixels = reinterpret_cast<const FLinearColor*>(Image.RawData.GetData());
	if(Filter==TF_Nearest) { return Pixels[Address(FMath::FloorToInt(Y+0.5f),Image.SizeY,AddressY)*Image.SizeX+Address(FMath::FloorToInt(X+0.5f),Image.SizeX,AddressX)]; }
	const int32 IX=FMath::FloorToInt(X), IY=FMath::FloorToInt(Y);
	const int32 X0=Address(IX,Image.SizeX,AddressX), X1=Address(IX+1,Image.SizeX,AddressX);
	const int32 Y0=Address(IY,Image.SizeY,AddressY), Y1=Address(IY+1,Image.SizeY,AddressY);
	return FMath::Lerp(FMath::Lerp(Pixels[Y0*Image.SizeX+X0], Pixels[Y0*Image.SizeX+X1], X-IX),
		FMath::Lerp(Pixels[Y1*Image.SizeX+X0], Pixels[Y1*Image.SizeX+X1], X-IX), Y-IY);
}
}

UTexture2D* ResolveUnityShaderTexture(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material,
	const FUnityShaderTextureBinding& Binding, TArray<FString>& Warnings)
{
	const auto* Env = Material.Textures.Find(Binding.Source);
	UTexture2D* Source = Env ? Context.TexturesByGuid.FindRef(Env->Texture.Guid) : nullptr;
	if (!Source)
	{
		// Another import owns an external texture; a role copy would need its pixels.
		UTexture2D* External = Env && Env->Texture.IsValid()
			? ResolveExternalUnityTexture(Context, Env->Texture,
				Binding.Role == EUnityShaderTextureRole::Normal ? EUnityExternalTextureDefault::Bump : EUnityExternalTextureDefault::White,
				Material.Name + TEXT(".") + Binding.Source)
			: nullptr;
		if (External)
		{
			Warnings.AddUnique(TEXT("External texture used without role conversion: ") + Binding.Source);
		}
		return External;
	}
	// The imported texture already samples in the color space Unity's importer gives it, which is
	// what the source shader read in Unity, so a role never needs another color space. Only the
	// normal decoding can differ: lilToon reads a Normal destination as a tangent-space normal in
	// Unreal's green convention, and any other destination as the stored values.
	const bool bRoleNormal = Binding.Role == EUnityShaderTextureRole::Normal;
	bool bTextureNormal = false;
	bool bUnityFlipGreen = false;
	if (!GetUnityTextureNormalDecoding(Context, Env->Texture.Guid, bTextureNormal, bUnityFlipGreen))
	{
		bTextureNormal = Source->bFlipGreenChannel;
	}
	if (bRoleNormal == bTextureNormal) { return Source; }
	const FString Role = bRoleNormal ? TEXT("Normal") : TEXT("Stored");
	const FString Key = TEXT("ShaderTextureRole:") + Env->Texture.Guid + TEXT(":") + Role;
	if (auto* Cached = Cast<UTexture2D>(Context.ImportedAssetsByGuid.FindRef(Key))) { return Cached; }
	const FString PackageName = MakeUniqueGeneratedPackagePath(Context.DestinationRoot,TEXT("Textures/Converted"),TEXT("T_"),Source->GetName() + TEXT("_") + Role);
	UPackage* Package = CreatePackage(*PackageName);
	auto* Texture = DuplicateObject<UTexture2D>(Source,Package,*GetPackageObjectName(PackageName));
	Context.TrackCreatedAsset(Texture);
	Texture->SetFlags(RF_Public|RF_Standalone|RF_Transactional);
	// SRGB and compression stay as imported. A normal role flips green into Unreal's convention
	// (Unity's Flip Green Channel only applies to its normal-map type); a stored-value role keeps
	// the green Unity stored, which Unity's Flip Green Channel flipped.
	Texture->bFlipGreenChannel = bRoleNormal ? true : bUnityFlipGreen;
	Texture->PostEditChange(); Package->MarkPackageDirty(); FAssetRegistryModule::AssetCreated(Texture);
	Context.ImportedAssetsByGuid.Add(Key,Texture);
	AddGeneratedAsset(Context,TEXT("ConvertedShaderTextureRole"),Env->Texture.Guid,Material.Source ? Material.Source->UnityPath : Material.Name,Texture);
	Warnings.AddUnique(bRoleNormal
		? TEXT("Generated a green-flipped copy for a normal slot whose texture Unity does not import as a normal map (Unity decodes it from its own color space): ") + Binding.Source
		: TEXT("Generated a copy without Unreal's normal-map green flip for a non-normal slot that samples a Unity normal map: ") + Binding.Source);
	return Texture;
}

UTexture2D* BakeUnityShaderTexture(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material,
	const FUnityTextureBakeRequest& Request, TArray<FString>& Warnings)
{
	auto Fail = [&](const FString& Reason) -> UTexture2D* { Warnings.AddUnique(TEXT("Texture bake skipped (") + Request.Destination + TEXT("): ") + Reason); return nullptr; };
	for (const auto& Key : Request.Parameters)
	{
		if (Material.ConversionPlan && Material.ConversionPlan->AnimatedProperties.Contains(Key)) { return Fail(TEXT("animated bake parameter: ") + Key); }
	}
	TMap<FString, FImage> Images;
	const auto* UV = Material.Textures.Find(Request.UVSource);
	UTexture2D* UVTexture = UV ? Context.TexturesByGuid.FindRef(UV->Texture.Guid) : nullptr;
	int32 Width = 1, Height = 1;
	FString Identity = TEXT("ShaderBake/v1/") + Request.Destination + FString::Printf(TEXT("/%d/%d"), Request.bSRGB, Request.bHDR);
	for (const auto& Channel : Request.Channels)
	{
		if (Channel.Channel < 0 || Channel.Channel > 3 || Channel.MultiplyChannel < 0 || Channel.MultiplyChannel > 3 ||
			!FMath::IsFinite(Channel.Scale) || !FMath::IsFinite(Channel.Bias)) { return Fail(TEXT("invalid channel operation")); }
		Identity += FString::Printf(TEXT("|%s/%d/%.9g/%.9g/%s/%d"), *Channel.Source, Channel.Channel, Channel.Scale, Channel.Bias, *Channel.MultiplySource, Channel.MultiplyChannel);
		for (const auto& Key : {Channel.Source, Channel.MultiplySource})
		{
			if (Key.IsEmpty() || Images.Contains(Key)) { continue; }
			if (Material.ConversionPlan && (Material.ConversionPlan->AnimatedProperties.Contains(Key) || Material.ConversionPlan->AnimatedProperties.Contains(Key + TEXT("_ST")))) { return Fail(TEXT("animated texture or UV: ") + Key); }
			const auto* Env = Material.Textures.Find(Key);
			UTexture2D* Texture = Env ? Context.TexturesByGuid.FindRef(Env->Texture.Guid) : nullptr;
			if (!Env || !Texture) { return Fail(TEXT("missing texture: ") + Key); }
			if (UV && (!Env->Scale.Equals(UV->Scale) || !Env->Offset.Equals(UV->Offset))) { return Fail(TEXT("inputs use different UV transforms")); }
			if (UVTexture && (Texture->AddressX != UVTexture->AddressX || Texture->AddressY != UVTexture->AddressY || Texture->Filter != UVTexture->Filter)) { return Fail(TEXT("inputs use different wrap/filter settings")); }
			FImage Image;
			if (!ReadImage(Context, Material, Key, Image)) { return Fail(TEXT("unreadable or non-2D source: ") + Key); }
			Width = FMath::Max(Width, Image.SizeX); Height = FMath::Max(Height, Image.SizeY);
			// The source content ID changes on reimport. Include import sampling settings too.
			Identity += TEXT("|") + Texture->Source.GetId().ToString() + FString::Printf(TEXT("/%d/%d/%d/%d"), Texture->SRGB, int32(Texture->AddressX), int32(Texture->AddressY), int32(Texture->Filter));
			Images.Add(Key, MoveTemp(Image));
		}
	}
	const FString Hash = FMD5::HashAnsiString(*Identity);
	const FString CacheKey = TEXT("ShaderBake:") + Hash;
	if (auto* Existing = Cast<UTexture2D>(Context.ImportedAssetsByGuid.FindRef(CacheKey))) { return Existing; }
	if (Width > 4096 || Height > 4096) { Warnings.AddUnique(TEXT("Texture bake capped at 4096 pixels: ") + Request.Destination); }
	Width = FMath::Min(Width,4096); Height = FMath::Min(Height,4096);
	FImage Linear(Width, Height, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	auto* Pixels = reinterpret_cast<FLinearColor*>(Linear.RawData.GetData());
	bool HDR = Request.bHDR;
	auto SampleInput=[&](const FString& Key,float U,float V)
	{
		const auto& Env=Material.Textures.FindChecked(Key);
		const auto* Texture=Context.TexturesByGuid.FindChecked(Env.Texture.Guid);
		return Sample(Images.FindChecked(Key),U,V,Texture->AddressX,Texture->AddressY,Texture->Filter);
	};
	for (int32 Y=0; Y<Height; ++Y) { for (int32 X=0; X<Width; ++X)
	{
		const float U = (X+0.5f)/Width, V = (Y+0.5f)/Height;
		for (int32 C=0; C<4; ++C)
		{
			const auto& Op = Request.Channels[C];
			float Value = Op.Source.IsEmpty() ? Op.Bias : SampleInput(Op.Source,U,V).Component(Op.Channel)*Op.Scale+Op.Bias;
			if (!Op.MultiplySource.IsEmpty()) { Value *= SampleInput(Op.MultiplySource,U,V).Component(Op.MultiplyChannel); }
			if (!FMath::IsFinite(Value)) { return Fail(TEXT("non-finite output")); }
			HDR |= Value < 0 || Value > 1;
			Pixels[Y*Width+X].Component(C) = Value;
		}
	} }
	FImage Encoded;
	Linear.CopyTo(Encoded, HDR ? ERawImageFormat::RGBA32F : ERawImageFormat::BGRA8, !HDR && Request.bSRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
	const FString PackageName = MakeUniqueGeneratedPackagePath(Context.DestinationRoot, TEXT("Textures/Converted"), TEXT("T_"), TEXT("Shader_") + Hash.Left(20));
	UPackage* Package = CreatePackage(*PackageName);
	auto* Texture = NewObject<UTexture2D>(Package, *GetPackageObjectName(PackageName), RF_Public|RF_Standalone|RF_Transactional);
	Context.TrackCreatedAsset(Texture);
	Texture->Source.Init(Width, Height, 1, 1, HDR ? TSF_RGBA32F : TSF_BGRA8, Encoded.RawData.GetData());
	Texture->SRGB = !HDR && Request.bSRGB;
	Texture->CompressionSettings = HDR ? TC_HDR : Request.bSRGB ? TC_Default : TC_Masks;
	Texture->AddressX = UVTexture ? UVTexture->AddressX.GetValue() : TA_Wrap; Texture->AddressY = UVTexture ? UVTexture->AddressY.GetValue() : TA_Wrap;
	Texture->Filter = UVTexture ? UVTexture->Filter.GetValue() : TF_Bilinear;
	Texture->PostEditChange(); Package->MarkPackageDirty(); FAssetRegistryModule::AssetCreated(Texture);
	Context.ImportedAssetsByGuid.Add(CacheKey, Texture);
	AddGeneratedAsset(Context, TEXT("ConvertedShaderTexture"), Material.Source ? Material.Source->UnityGuid : FString(), Material.Source ? Material.Source->UnityPath : Material.Name, Texture);
	return Texture;
}

void FitUnityShaderRamp(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material,
	FUnityMaterialConversionPlan& Plan, FlilToonMaterialDefinition& Definition)
{
	if (Plan.RampProperty.IsEmpty()) { return; }
	FImage Image;
	if (Plan.AnimatedProperties.Contains(Plan.RampProperty) || !ReadImage(Context,Material,Plan.RampProperty,Image))
	{
		Plan.Warnings.AddUnique(TEXT("Ramp unavailable or animated; shadow fitting skipped.")); Definition.Lighting.bUseShadow = false; return;
	}
	// Deterministic least-squares segmentation of a fixed center row. Four bands:
	// three shadow colors and a lit band (white). No lighting-dependent albedo bake.
	constexpr int32 N=64, Bands=4;
	FVector3d Sum[N+1]; double Squares[N+1] = {};
	Sum[0]=FVector3d::ZeroVector;
	for(int32 I=0;I<N;++I)
	{
		FLinearColor C=Sample(Image,(I+0.5f)/N,0.5f); C.A=0;
		if (!FMath::IsFinite(C.R) || !FMath::IsFinite(C.G) || !FMath::IsFinite(C.B)) { Plan.Warnings.AddUnique(TEXT("Ramp contains non-finite values; fitting skipped.")); Definition.Lighting.bUseShadow=false; return; }
		const FVector3d V(C.R,C.G,C.B);
		Sum[I+1]=Sum[I]+V; Squares[I+1]=Squares[I]+V.SquaredLength();
	}
	auto Cost=[&](int32 A,int32 B) { const FVector3d S=Sum[B]-Sum[A]; return FMath::Max(0.0, Squares[B]-Squares[A]-S.SquaredLength()/(B-A)); };
	double DP[Bands+1][N+1]; int32 Cut[Bands+1][N+1] = {};
	for(auto& Row:DP) { for(double& V:Row) { V=TNumericLimits<double>::Max(); } } DP[0][0]=0;
	for(int32 K=1;K<=Bands;++K) { for(int32 B=K;B<=N;++B) { for(int32 A=K-1;A<B;++A)
	{
		const double V=DP[K-1][A]+Cost(A,B); if(V<DP[K][B]) { DP[K][B]=V; Cut[K][B]=A; }
	} } }
	int32 Edges[Bands+1]; Edges[Bands]=N;
	for(int32 K=Bands;K>0;--K) { Edges[K-1]=Cut[K][Edges[K]]; }
	for(int32 Band=0;Band<3;++Band)
	{
		const FVector3d Mean=(Sum[Edges[Band+1]]-Sum[Edges[Band]])/double(Edges[Band+1]-Edges[Band]);
		FLinearColor C(Mean.X,Mean.Y,Mean.Z,1);
		const int32 Layer=3-Band;
		UE::lilToon::ShaderConversion::SetColor(Definition,FString::Printf(TEXT("Lighting.ShadowColor%d"),Layer),C);
		const FString Prefix=Layer==1?TEXT("Lighting.Shadow"):Layer==2?TEXT("Lighting.Shadow2nd"):TEXT("Lighting.Shadow3rd");
		UE::lilToon::ShaderConversion::SetScalar(Definition,Prefix+TEXT("Border"),float(Edges[Band+1])/N);
		UE::lilToon::ShaderConversion::SetScalar(Definition,Prefix+TEXT("Blur"),1.0f/N);
	}
	Plan.Warnings.AddUnique(FString::Printf(TEXT("Ramp fit uses center row and white lit band; RGB RMS fit error %.4f (before lit-band approximation)."),FMath::Sqrt(DP[Bands][N]/(3*N))));
}
