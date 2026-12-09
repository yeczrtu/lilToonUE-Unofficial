#pragma once

#include "CoreMinimal.h"
#include "Components/SkeletalMeshComponent.h"
#include "lilToonAdditionalMaterialDrawBinding.h"
#include "lilToonUnityReferenceInputs.h"
#include "lilToonTypes.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonSkeletalMeshComponent.generated.h"

class UMaterialInstanceDynamic;
class UlilToonDynamicMaterial;
class FlilToonCompiledMaterialSnapshot;
class FlilToonSkeletalMeshSceneProxy;
class APointLight;
class FlilToonUnityPackageImporterPrefabComponentAccessor;
struct FPSOPrecacheParams;

UCLASS(ClassGroup = (Rendering), meta = (BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonSkeletalMeshComponent : public USkeletalMeshComponent
{
	GENERATED_BODY()

public:
	UlilToonSkeletalMeshComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

private:
	/** Character-first default: use the dedicated reference-color renderer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetRenderPath, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	ElilToonRenderPath RenderPath = ElilToonRenderPath::DedicatedReference;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetCastlilToonSceneShadow, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	bool bCastlilToonSceneShadow = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetReceivelilToonSceneShadow, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	bool bReceivelilToonSceneShadow = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetSyncPreviewLightingFromScene, Category = "lilToon|UE Standard Material Path", meta = (AllowPrivateAccess = "true", EditCondition = "RenderPath == ElilToonRenderPath::UEStandardFallback", DisplayName = "Sync UE Standard Lighting From Scene"))
	bool bSyncPreviewLightingFromScene = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetPreviewMainLightIntensityScale, Category = "lilToon|UE Standard Material Path", meta = (AllowPrivateAccess = "true", ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "RenderPath == ElilToonRenderPath::UEStandardFallback", DisplayName = "UE Standard Main Light Intensity Scale"))
	float PreviewMainLightIntensityScale = 0.1f;

private:
	/** Empty selects up to four influencing point lights automatically. */
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, BlueprintSetter = SetGemVertexLights, Category = "lilToon|Gem", meta = (AllowPrivateAccess = "true"))
	TArray<TObjectPtr<APointLight>> GemVertexLights;

public:
	UFUNCTION(BlueprintCallable, Category = "lilToon|Gem")
	void SetGemVertexLights(const TArray<APointLight*>& Lights);

	const TArray<TObjectPtr<APointLight>>& GetGemVertexLights() const { return GemVertexLights; }

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|UE Standard Material Path", AdvancedDisplay, meta = (DisplayName = "Last UE Standard Main Light Name"))
	FName LastPreviewMainLightName = NAME_None;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|UE Standard Material Path", AdvancedDisplay, meta = (DisplayName = "Last UE Standard Main Light Direction"))
	FLinearColor LastPreviewMainLightDirection = FLinearColor::Black;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "lilToon|UE Standard Material Path", AdvancedDisplay, meta = (DisplayName = "Last UE Standard Main Light Color"))
	FLinearColor LastPreviewMainLightColor = FLinearColor::Black;

	UFUNCTION(BlueprintCallable, Category = "lilToon")
	void SetRenderPath(ElilToonRenderPath InRenderPath);

	UFUNCTION(BlueprintPure, Category = "lilToon")
	ElilToonRenderPath GetRenderPath() const
	{
		return RenderPath;
	}

	/** Platform and preview policy; stored RenderPath is never changed by a fallback. */
	bool UsesDedicatedlilToonRenderer() const;

	/** Actual path selection, including platform, material and Nanite restrictions. */
	UFUNCTION(BlueprintPure, Category = "lilToon")
	ElilToonRenderPath GetEffectiveRenderPath() const;

	UFUNCTION(BlueprintPure, Category = "lilToon")
	FString GetRenderPathFallbackReason() const;

	bool CastslilToonSceneShadow() const
	{
		return bCastlilToonSceneShadow;
	}

	bool ReceiveslilToonSceneShadow() const
	{
		return bReceivelilToonSceneShadow;
	}

	UFUNCTION(BlueprintCallable, Category = "lilToon")
	void SetCastlilToonSceneShadow(bool bInCastSceneShadow);

	UFUNCTION(BlueprintCallable, Category = "lilToon")
	void SetReceivelilToonSceneShadow(bool bInReceiveSceneShadow);

	UFUNCTION(BlueprintCallable, Category = "lilToon|UE Standard Material Path")
	void SetSyncPreviewLightingFromScene(bool bInSyncFromScene);

	UFUNCTION(BlueprintCallable, Category = "lilToon|UE Standard Material Path")
	void SetPreviewMainLightIntensityScale(float InIntensityScale);

	/** Creates an override consumed by the dedicated renderer and its Lumen/RT surface material. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|Dynamic Material", meta = (ToolTip = "Creates a transient slot override for the Dedicated Reference render path. Shared material assets are not modified."))
	UlilToonDynamicMaterial* CreateDynamicMaterialOverride(int32 MaterialIndex);

	UFUNCTION(BlueprintPure, Category = "lilToon|Dynamic Material")
	UlilToonDynamicMaterial* GetDynamicMaterialOverride(int32 MaterialIndex) const;

	/** Component-owned instance of the selected source material, also used by Lumen. */
	UMaterialInterface* GetRayTracingMaterialOverride(int32 MaterialIndex) const;

	UFUNCTION(BlueprintCallable, Category = "lilToon|Dynamic Material")
	bool ClearDynamicMaterialOverride(int32 MaterialIndex);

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
	bool bLoggedMobileFallback = false;
	UPROPERTY(VisibleAnywhere, Category = "lilToon|Unity Reference")
	FlilToonUnityReflectionInput UnityReflectionInput;

public:
	UFUNCTION(BlueprintPure, Category = "lilToon|Additional Materials")
	TArray<FlilToonAdditionalMaterialDrawBindingInfo> GetAdditionalMaterialDrawBindings() const;

	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool SetAdditionalMaterialsForSlot(
		FName MaterialSlotName,
		const TArray<UMaterialInterface*>& InMaterials);

	/** Creates an explicit empty UE override; it does not mutate UE Overlay Material. */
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

	/** Shows or hides a slot's additional materials at once, also over the visibility a Unity State gave its Renderer.
	 * Saved with the component; Reset to Imported returns to the imported Unity Renderer's visibility. A later
	 * Unity State change of that Renderer applies again until the state is reset. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|Additional Materials")
	bool SetAdditionalMaterialsVisibleForSlot(FName MaterialSlotName, bool bNewVisibility);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void SetMaterial(int32 ElementIndex, UMaterialInterface* Material) override;
	virtual void SetMaterialByName(FName MaterialSlotName, UMaterialInterface* Material) override;
	virtual void SetSkeletalMesh(USkeletalMesh* NewMesh, bool bReinitPose = true) override;
	virtual void SetSkinnedAssetAndUpdate(USkinnedAsset* NewMesh, bool bReinitPose = true) override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void GetUsedMaterials(
		TArray<UMaterialInterface*>& OutMaterials,
		bool bGetDebugMaterials = false) const override;
	virtual FMaterialRelevance GetMaterialRelevance(EShaderPlatform InShaderPlatform) const override;
	virtual void GetUsedTextures(TArray<UTexture*>& OutTextures, EMaterialQualityLevel::Type QualityLevel) override;
	virtual void GetStreamingRenderAssetInfo(
		FStreamingTextureLevelContext& LevelContext,
		TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
	virtual void SetupPrecachePSOParams(FPSOPrecacheParams& Params) override;
	virtual void CollectPSOPrecacheData(
		const FPSOPrecacheParams& BasePrecachePSOParams,
		FMaterialInterfacePSOPrecacheParamsList& OutParams) override;

protected:
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual bool RequiresGameThreadEndOfFrameRecreate() const override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void OnRegister() override;
	virtual void OnUnregister() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif

private:
	friend class FlilToonSkeletalMeshSceneProxy;
	friend class UlilToonUnityStateComponent;
	UMaterialInterface* GetSourceMaterialForState(int32 MaterialIndex) const;
	bool RestoreDynamicMaterialOverride(int32 MaterialIndex, UlilToonDynamicMaterial* DynamicMaterial);

#if WITH_EDITOR
	friend class FlilToonUnityPackageImporterPrefabComponentAccessor;
	void SetImportedAdditionalMaterialDrawBindings(
		TArray<FlilToonAdditionalMaterialDrawBinding>&& InBindings);
#endif

	int32 FindAdditionalMaterialBinding(FName MaterialSlotName) const;
	bool HasRenderableAdditionalMaterialDraws() const;
	bool RequiresClassicRasterProxy() const;
	ElilToonAdditionalMaterialBindingStatus GetAdditionalMaterialBindingStatus(int32 BindingIndex) const;
	/** Unity State visibility, else the saved UE override, else the imported Renderer's visibility. */
	bool IsAdditionalMaterialBindingVisible(int32 BindingIndex) const;
	bool HasAdditionalMaterialBindingForSlot(int32 MaterialSlotIndex) const;
	/** Renderer visibility written by UlilToonUnityStateComponent. Never saved and never dirties the package. */
	TOptional<bool> GetAdditionalMaterialStateVisibility(int32 MaterialSlotIndex) const;
	void SetAdditionalMaterialStateVisibility(int32 MaterialSlotIndex, TOptional<bool> Visibility);
	UMaterialInterface* GetAdditionalMaterialForRendering(int32 BindingIndex, int32 MaterialIndex) const;
	void HandleAdditionalMaterialBindingsChanged();
	/** Rebuilds the proxy, the render path and the PSO requests after only the visibility changed. */
	void HandleAdditionalMaterialVisibilityChanged();
	void RefreshClassicRasterProxyOverride();
	void ApplylilToonMainPassPolicy();
	void RefreshlilToonPreviewMaterials();
	void RestorelilToonPreviewSourceMaterials();
	void UpdatePreviewLightingFromScene(bool bForceUpdate = false);
	void HandlelilToonMaterialDefinitionChanged(const class UlilToonMaterialInstance* Material, uint64 Revision);
	void HandleDynamicMaterialChanged(UlilToonDynamicMaterial* DynamicMaterial);
	void BindDynamicMaterialOverride(UlilToonDynamicMaterial* DynamicMaterial);
	void UnbindDynamicMaterialOverride(UlilToonDynamicMaterial* DynamicMaterial);
	UlilToonDynamicMaterial* GetValidatedDynamicMaterialOverride(
		int32 MaterialIndex,
		const class UlilToonMaterialInstance* ResolvedParent) const;
	FName GetMaterialSlotNameNoAllocation(int32 MaterialIndex) const;
	float GetMaterialBoundsExpansionCm(float BaseDiameterCm, float MaxComponentScale) const;
	void InvalidateMaterialBoundsExpansion();
	bool SynchronizeSceneProxyMaterialOverride(int32 MaterialIndex);
	void SynchronizeSceneProxyMaterials();
	TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>
		GetCompiledMaterialSnapshotForSlot(int32 MaterialIndex) const;
	void RefreshMaterialStructuralSignatures();
	void EnqueueMaterialSnapshotUpdate(
		int32 MaterialIndex,
		TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>&& Snapshot);
	void SetMaterialInternal(int32 ElementIndex, UMaterialInterface* Material);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> lilToonPreviewSourceMaterials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> lilToonPreviewMaterialInstances;

	UPROPERTY(Transient, DuplicateTransient)
	TArray<TObjectPtr<UlilToonDynamicMaterial>> DynamicMaterialOverrides;

	/** Owns per-component MIDs of the selected source and backs the scene descriptor's override view.
	 * Authored OverrideMaterials and dedicated compiled snapshots remain independent.
	 */
	UPROPERTY(Transient, DuplicateTransient)
	TArray<TObjectPtr<UMaterialInterface>> SceneProxyMaterials;

	/** Includes the selected parent chain and dedicated texture streaming inputs. */
	TArray<uint32> SceneMaterialStateSignatures;
	UPROPERTY(Transient, DuplicateTransient)
	TArray<FlilToonMaterialDefinition> SceneMaterialDefinitions;

	/** Component-local repeated section draws; raw proof fields are private. */
	UPROPERTY()
	TArray<FlilToonAdditionalMaterialDrawBinding> AdditionalMaterialDrawBindings;

	/** Material slot to the visibility its Unity Renderer has in the applied Unity State. Not a UPROPERTY:
	 * it is neither saved nor duplicated, and the binding array may be rebuilt independently. */
	TMap<int32, bool> AdditionalMaterialStateVisibility;

	/** Tracks the component override owned by a classic-only lilToon pass. */
	UPROPERTY()
	bool bClassicRasterForcedNaniteDisabled = false;

	UPROPERTY()
	bool bForceDisableNaniteBeforeClassicRaster = false;
	TArray<uint64> MaterialStructuralSignatures;

	bool bApplyinglilToonPreviewMaterialOverride = false;
	float PreviewLightingUpdateAccumulator = 0.0f;
	mutable float CachedMaterialBoundsExpansionCm = 0.0f;
	mutable float CachedMaterialBoundsBaseDiameterCm = 0.0f;
	mutable float CachedMaterialBoundsMaxComponentScale = 0.0f;
	mutable bool bMaterialBoundsExpansionDirty = true;
	FDelegateHandle lilToonMaterialChangedHandle;
};
