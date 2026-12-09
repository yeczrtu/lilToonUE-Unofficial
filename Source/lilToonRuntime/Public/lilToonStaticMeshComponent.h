#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "lilToonAdditionalMaterialDrawBinding.h"
#include "lilToonUnityReferenceInputs.h"
#include "lilToonStaticMeshComponent.generated.h"

class UMaterialInstanceDynamic;
class FlilToonStaticMeshSceneProxy;
class FlilToonUnityPackageImporterPrefabComponentAccessor;

UCLASS(ClassGroup = (Rendering), meta = (BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonStaticMeshComponent : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	UlilToonStaticMeshComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

private:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetSyncPreviewLightingFromScene, Category = "lilToon|UE Standard Material Path", meta = (AllowPrivateAccess = "true", DisplayName = "Sync UE Standard Lighting From Scene"))
	bool bSyncPreviewLightingFromScene = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetPreviewMainLightIntensityScale, Category = "lilToon|UE Standard Material Path", meta = (AllowPrivateAccess = "true", ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0", DisplayName = "UE Standard Main Light Intensity Scale"))
	float PreviewMainLightIntensityScale = 0.1f;

public:
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|UE Standard Material Path", AdvancedDisplay, meta = (DisplayName = "Last UE Standard Main Light Name"))
	FName LastPreviewMainLightName = NAME_None;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|UE Standard Material Path", AdvancedDisplay, meta = (DisplayName = "Last UE Standard Main Light Direction"))
	FLinearColor LastPreviewMainLightDirection = FLinearColor::Black;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|UE Standard Material Path", AdvancedDisplay, meta = (DisplayName = "Last UE Standard Main Light Color"))
	FLinearColor LastPreviewMainLightColor = FLinearColor::Black;

	UFUNCTION(BlueprintCallable, Category = "lilToon|UE Standard Material Path")
	void SetSyncPreviewLightingFromScene(bool bInSyncFromScene);

	UFUNCTION(BlueprintPure, Category = "lilToon")
	bool UsesDedicatedlilToonRenderer() const;

	UFUNCTION(BlueprintCallable, Category = "lilToon|UE Standard Material Path")
	void SetPreviewMainLightIntensityScale(float InIntensityScale);

	/** Rejects invalid inputs without replacing the current lighting. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|Unity Reference")
	bool SetUnityLightingInput(const FlilToonUnityLightingInput& Input, FString& OutError);

	UFUNCTION(BlueprintCallable, Category = "lilToon|Unity Reference")
	bool SetUnityReflectionInput(const FlilToonUnityReflectionInput& Input, FString& OutError);
	const FlilToonUnityReflectionInput& GetUnityReflectionInput() const { return UnityReflectionInput; }

	const FlilToonUnityLightingInput& GetUnityLightingInput() const { return UnityLightingInput; }

private:
	UPROPERTY(VisibleAnywhere, Category = "lilToon|Unity Reference")
	FlilToonUnityLightingInput UnityLightingInput;
	UPROPERTY(VisibleAnywhere, Category = "lilToon|Unity Reference")
	FlilToonUnityReflectionInput UnityReflectionInput;

public:
	UFUNCTION(BlueprintPure, Category = "lilToon|Additional Materials")
	TArray<FlilToonAdditionalMaterialDrawBindingInfo> GetAdditionalMaterialDrawBindings() const;

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool SetAdditionalMaterialsForSlot(
		FName MaterialSlotName,
		const TArray<UMaterialInterface*>& InMaterials);

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool ClearAdditionalMaterialsForSlot(FName MaterialSlotName);

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool MoveAdditionalMaterialBinding(FName MaterialSlotName, int32 FromIndex, int32 ToIndex);

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool ResetAdditionalMaterialsForSlotToImported(FName MaterialSlotName);

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	void ResetAllAdditionalMaterialsToImported();

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool SetKeepUEOverrideOnReimport(FName MaterialSlotName, bool bKeep);

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool RebindAdditionalMaterialSlot(FName MaterialSlotName);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void SetMaterial(int32 ElementIndex, UMaterialInterface* Material) override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void SetMaterialByName(FName MaterialSlotName, UMaterialInterface* Material) override;
	virtual bool SetStaticMesh(UStaticMesh* NewMesh) override;
	virtual FMaterialRelevance GetMaterialRelevance(EShaderPlatform InShaderPlatform) const override;
	virtual void SetupPrecachePSOParams(FPSOPrecacheParams& Params) override;
	virtual void GetUsedTextures(
		TArray<UTexture*>& OutTextures,
		EMaterialQualityLevel::Type QualityLevel) override;
	virtual void GetStreamingRenderAssetInfo(
		FStreamingTextureLevelContext& LevelContext,
		TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual bool RequiresGameThreadEndOfFrameRecreate() const override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void CollectPSOPrecacheData(
		const FPSOPrecacheParams& BasePrecachePSOParams,
		FMaterialInterfacePSOPrecacheParamsList& OutParams) override;
	virtual FPrimitiveSceneProxy* CreateStaticMeshSceneProxy(
		Nanite::FMaterialAudit& NaniteMaterials,
		bool bCreateNanite) override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif

private:
	friend class FlilToonStaticMeshSceneProxy;
#if WITH_EDITOR
	friend class FlilToonUnityPackageImporterPrefabComponentAccessor;
	void SetImportedAdditionalMaterialDrawBindings(
		TArray<FlilToonAdditionalMaterialDrawBinding>&& InBindings);
#endif

	int32 FindAdditionalMaterialBinding(FName MaterialSlotName) const;
	bool HasRenderableAdditionalMaterialDraws() const;
	bool RequiresClassicRasterProxy() const;
	ElilToonAdditionalMaterialBindingStatus GetAdditionalMaterialBindingStatus(int32 BindingIndex) const;
	UMaterialInterface* GetAdditionalMaterialForRendering(int32 BindingIndex, int32 MaterialIndex) const;
	void HandleAdditionalMaterialBindingsChanged();
	void RefreshlilToonPreviewMaterials();
	void RestorelilToonPreviewSourceMaterials();
	void UpdatePreviewLightingFromScene(bool bForceUpdate = false);
	void UpdatePreviewTickEnabled();
	void HandlelilToonMaterialDefinitionChanged(const class UlilToonMaterialInstance* Material, uint64 Revision);
	void SetMaterialInternal(int32 ElementIndex, UMaterialInterface* Material);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> lilToonPreviewSourceMaterials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> lilToonPreviewMaterialInstances;

	UPROPERTY()
	TArray<FlilToonAdditionalMaterialDrawBinding> AdditionalMaterialDrawBindings;

	bool bApplyinglilToonPreviewMaterialOverride = false;
	FDelegateHandle lilToonMaterialChangedHandle;
};
