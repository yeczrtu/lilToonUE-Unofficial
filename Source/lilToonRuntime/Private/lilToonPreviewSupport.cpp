#include "lilToonPreviewSupport.h"

#include "Components/DirectionalLightComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectGlobals.h"
#include "lilToonMaterialInstance.h"
#include "lilToonAudioLinkMaterialBindings.h"

namespace
{
constexpr float GlilToonPreviewLightMaxIntensity = 4.0f;

struct FlilToonPreviewMainLightCacheEntry
{
	TWeakObjectPtr<UDirectionalLightComponent> BestLightComponent;
};

uint64 GlilToonPreviewMainLightCacheFrame = MAX_uint64;
TMap<const UWorld*, FlilToonPreviewMainLightCacheEntry> GlilToonPreviewMainLightCacheByWorld;

const UDirectionalLightComponent* FindCachedPreviewMainDirectionalLight(const UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}

	if (GlilToonPreviewMainLightCacheFrame != GFrameCounter)
	{
		GlilToonPreviewMainLightCacheFrame = GFrameCounter;
		GlilToonPreviewMainLightCacheByWorld.Reset();
	}

	if (const FlilToonPreviewMainLightCacheEntry* Entry = GlilToonPreviewMainLightCacheByWorld.Find(World))
	{
		return Entry->BestLightComponent.Get();
	}

	UDirectionalLightComponent* BestLightComponent = nullptr;
	float BestIntensity = -1.0f;
	for (TObjectIterator<UDirectionalLightComponent> It; It; ++It)
	{
		UDirectionalLightComponent* LightComponent = *It;
		if (!LightComponent ||
			LightComponent->GetWorld() != World ||
			!LightComponent->bAffectsWorld ||
			!LightComponent->IsRegistered() ||
			LightComponent->Intensity <= UE_SMALL_NUMBER)
		{
			continue;
		}

		const AActor* Owner = LightComponent->GetOwner();
		if (Owner && Owner->IsHidden())
		{
			continue;
		}

#if WITH_EDITOR
		if (Owner && (Owner->IsHiddenEd() || Owner->IsTemporarilyHiddenInEditor(true)))
		{
			continue;
		}
#endif

		if (LightComponent->Intensity > BestIntensity)
		{
			BestIntensity = LightComponent->Intensity;
			BestLightComponent = LightComponent;
		}
	}

	GlilToonPreviewMainLightCacheByWorld.Add(World, { BestLightComponent });
	return BestLightComponent;
}
}

bool lilToon::Preview::IsMaterialInParentChain(const UMaterialInterface* Source, const UMaterialInterface* Material)
{
	if (!Material) { return false; }
	TSet<const UMaterialInterface*> Visited;
	while (Source && !Visited.Contains(Source))
	{
		if (Source == Material) { return true; }
		Visited.Add(Source);
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Source);
		Source = Instance ? Instance->Parent.Get() : nullptr;
	}
	return false;
}

void lilToon::Preview::RefreshRuntimeMaterialBaseProperties(const UMaterialInterface* Source)
{
	TArray<const UMaterialInterface*, TInlineAllocator<8>> Parents;
	while (Source && !Parents.Contains(Source))
	{
		Parents.Add(Source);
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Source);
		Source = Instance ? Instance->Parent.Get() : nullptr;
	}
	// MIC getters cache these values. Refresh ancestors before their children;
	// saved/shared materials and their authored overrides are never modified.
	for (int32 Index = Parents.Num() - 1; Index >= 0; --Index)
	{
		const UlilToonMaterialInstance* Instance = Cast<UlilToonMaterialInstance>(Parents[Index]);
		if (Instance && Instance->GetUEStandardRuntimeParameterOverrides())
		{
			const_cast<UlilToonMaterialInstance*>(Instance)->UpdateOverridableBaseProperties();
			Instance->RecacheUniformExpressions(true);
		}
	}
}

void lilToon::Preview::RefreshMaterialOverrides(
	UObject* Owner,
	const int32 NumMaterials,
	const TCHAR* InstanceNamePrefix,
	FGetMaterial GetMaterial,
	FSetMaterial SetMaterial,
	TArray<TObjectPtr<UMaterialInterface>>& SourceMaterials,
	TArray<TObjectPtr<UMaterialInstanceDynamic>>& PreviewInstances)
{
	check(Owner);
	for (int32 Index = NumMaterials; Index < PreviewInstances.Num(); ++Index)
	{
		UlilToonAudioLinkMaterialBindings::Unregister(Owner, PreviewInstances[Index]);
	}
	SourceMaterials.SetNum(NumMaterials);
	PreviewInstances.SetNum(NumMaterials);

	for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
	{
		UMaterialInterface* CurrentMaterial = GetMaterial(MaterialIndex);
		UMaterialInstanceDynamic* PreviewMID = PreviewInstances[MaterialIndex];
		UMaterialInterface* SourceMaterial = SourceMaterials[MaterialIndex];

		if (CurrentMaterial != PreviewMID)
		{
			UlilToonAudioLinkMaterialBindings::Unregister(Owner, PreviewMID);
			// CurrentMaterial can itself be a user-owned MID. Preserve it exactly
			// and create a separate child MID for preview parameters.
			SourceMaterial = CurrentMaterial;
			SourceMaterials[MaterialIndex] = SourceMaterial;
			PreviewInstances[MaterialIndex] = nullptr;
			PreviewMID = nullptr;
		}

		if (!SourceMaterial && PreviewMID)
		{
			// Defensive recovery for transient state reconstructed after load.
			SourceMaterial = PreviewMID->Parent;
			SourceMaterials[MaterialIndex] = SourceMaterial;
		}

		RefreshRuntimeMaterialBaseProperties(SourceMaterial);
		const UlilToonMaterialInstance* lilToonMaterial =
			UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial);
		if (!lilToonMaterial)
		{
			UlilToonAudioLinkMaterialBindings::Unregister(Owner, PreviewMID);
			if (PreviewMID && CurrentMaterial == PreviewMID)
			{
				SetMaterial(MaterialIndex, SourceMaterial);
			}
			PreviewInstances[MaterialIndex] = nullptr;
			continue;
		}

		UMaterialInstanceDynamic* RuntimeOverrides = lilToonMaterial->GetUEStandardRuntimeParameterOverrides();
		if (PreviewMID && CurrentMaterial == PreviewMID)
		{
			if (RuntimeOverrides && RuntimeOverrides != PreviewMID)
			{
				PreviewMID->CopyParameterOverrides(RuntimeOverrides);
			}
			UlilToonAudioLinkMaterialBindings::Register(Owner, PreviewMID);
			continue;
		}

		const FName InstanceName = MakeUniqueObjectName(Owner, UMaterialInstanceDynamic::StaticClass(),
			FName(*FString::Printf(TEXT("%s%d"), InstanceNamePrefix, MaterialIndex)));
		UMaterialInterface* PreviewParent = SourceMaterial;
		UMaterialInstanceDynamic* SourceMID = Cast<UMaterialInstanceDynamic>(SourceMaterial);
		if (SourceMID)
		{
			// UE does not permit a MID to parent another MID. Build the preview MID
			// from the user's parent and copy only the user's runtime overrides.
			PreviewParent = SourceMID->Parent;
		}
		UMaterialInstanceDynamic* NewPreviewMID = PreviewParent
			? UMaterialInstanceDynamic::Create(PreviewParent, Owner, InstanceName)
			: nullptr;
		if (!NewPreviewMID)
		{
			continue;
		}
		if (SourceMID)
		{
			NewPreviewMID->CopyParameterOverrides(SourceMID);
		}
		if (RuntimeOverrides && RuntimeOverrides != SourceMID)
		{
			NewPreviewMID->CopyParameterOverrides(RuntimeOverrides);
		}

		PreviewInstances[MaterialIndex] = NewPreviewMID;
		SetMaterial(MaterialIndex, NewPreviewMID);
		UlilToonAudioLinkMaterialBindings::Register(Owner, NewPreviewMID);
	}
}

void lilToon::Preview::RestoreMaterialOverrides(
	FGetMaterial GetMaterial,
	FSetMaterial SetMaterial,
	TArray<TObjectPtr<UMaterialInterface>>& SourceMaterials,
	TArray<TObjectPtr<UMaterialInstanceDynamic>>& PreviewInstances)
{
	for (int32 MaterialIndex = 0; MaterialIndex < PreviewInstances.Num(); ++MaterialIndex)
	{
		UMaterialInstanceDynamic* PreviewMID = PreviewInstances[MaterialIndex];
		if (!PreviewMID || GetMaterial(MaterialIndex) != PreviewMID)
		{
			continue;
		}

		UMaterialInterface* SourceMaterial = SourceMaterials.IsValidIndex(MaterialIndex)
			? SourceMaterials[MaterialIndex].Get()
			: nullptr;
		SetMaterial(MaterialIndex, SourceMaterial);
	}

	SourceMaterials.Reset();
	PreviewInstances.Reset();
}

lilToon::Preview::FMainLightSample lilToon::Preview::FindMainDirectionalLight(
	const UWorld* World,
	const float IntensityScale)
{
	FMainLightSample Result;
	const UDirectionalLightComponent* BestLightComponent = FindCachedPreviewMainDirectionalLight(World);
	if (!BestLightComponent)
	{
		return Result;
	}

	FVector SurfaceToLightDirection = -BestLightComponent->GetDirection().GetSafeNormal();
	if (SurfaceToLightDirection.IsNearlyZero())
	{
		SurfaceToLightDirection = FVector::UpVector;
	}

	const float ColorScale = FMath::Clamp(
		BestLightComponent->Intensity * IntensityScale,
		0.0f,
		GlilToonPreviewLightMaxIntensity);
	FLinearColor LightColor = BestLightComponent->GetLightColor() * ColorScale;
	LightColor.A = 1.0f;

	Result.Name = BestLightComponent->GetFName();
	Result.Direction = FLinearColor(
		static_cast<float>(SurfaceToLightDirection.X),
		static_cast<float>(SurfaceToLightDirection.Y),
		static_cast<float>(SurfaceToLightDirection.Z),
		0.0f);
	Result.Color = LightColor;
	Result.bIsValid = true;
	return Result;
}

void lilToon::Preview::ApplyMainLight(
	const FMainLightSample& Sample,
	const TArray<TObjectPtr<UMaterialInterface>>& SourceMaterials,
	const TArray<TObjectPtr<UMaterialInstanceDynamic>>& PreviewInstances)
{
	for (int32 MaterialIndex = 0; MaterialIndex < PreviewInstances.Num(); ++MaterialIndex)
	{
		UMaterialInstanceDynamic* PreviewMID = PreviewInstances[MaterialIndex];
		const UMaterialInterface* SourceMaterial = SourceMaterials.IsValidIndex(MaterialIndex)
			? SourceMaterials[MaterialIndex].Get()
			: nullptr;
		const UlilToonMaterialInstance* lilToonMaterial =
			UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial);
		if (!PreviewMID || !lilToonMaterial)
		{
			continue;
		}
		// Preserve the legacy Unlit preview's light parameters. A selected Lit
		// parent receives engine lighting and must not get an additional manual light.
		FLinearColor ParameterDefault;
		const UMaterial* BaseMaterial = PreviewMID->GetMaterial();
		if (!PreviewMID->GetShadingModels().HasOnlyShadingModel(MSM_Unlit) || !BaseMaterial ||
			!BaseMaterial->GetVectorParameterDefaultValue(FMaterialParameterInfo(TEXT("MainLightDirection")), ParameterDefault) ||
			!BaseMaterial->GetVectorParameterDefaultValue(FMaterialParameterInfo(TEXT("MainLightColor")), ParameterDefault))
		{
			continue;
		}

		const FlilToonMaterialDefinition& Definition = lilToonMaterial->GetMaterialDefinitionRef();
		PreviewMID->SetVectorParameterValue(
			TEXT("MainLightDirection"),
			Sample.bIsValid ? Sample.Direction : Definition.Lighting.MainLightDirection);
		PreviewMID->SetVectorParameterValue(
			TEXT("MainLightColor"),
			Sample.bIsValid ? Sample.Color : Definition.Lighting.MainLightColor);
	}
}
