#pragma once

#include "lilToonMaterialInstance.h"

#if WITH_EDITOR
namespace lilToon::MaterialAliases
{
bool IslilToonTransparentLikeBlendMode(ElilToonBlendMode BlendMode);

bool IslilToonCutoutLikeBlendMode(ElilToonBlendMode BlendMode);

class FUnityAliasSynchronizer final
{
public:
	FUnityAliasSynchronizer(const UlilToonMaterialInstance& InMaterial, FlilToonMaterialDefinition& InParameters)
		: MaterialInstance(InMaterial), SyncedParameters(InParameters) {}

	bool Synchronize();

private:
	const UlilToonMaterialInstance& MaterialInstance;
	FlilToonMaterialDefinition& SyncedParameters;
	bool bChanged = false;

	void SetFloat(float& Target, float Value);
	void SetBool(bool& Target, float Value);
	void SetColor(FLinearColor& Target, const FLinearColor& Value);
	void SetInt(int32& Target, const int32 Value);
	bool ReadScalar(const TCHAR* AliasName, float& OutValue);
	bool ReadColor(const TCHAR* AliasName, FLinearColor& OutValue);
	bool ReadTexture(const TCHAR* AliasName, UTexture*& OutValue);
	void SyncScalar(const TCHAR* AliasName, float& Target);
	void SyncColorMask(const TCHAR* AliasName, int32& Target);
	void SyncInt(const TCHAR* AliasName, int32& Target, const int32 MinValue, const int32 MaxValue);
	void SyncBool(const TCHAR* AliasName, bool& Target);
	void SyncColor(const TCHAR* AliasName, FLinearColor& Target);
	void SyncDistanceFade(const TCHAR* AliasName, FLinearColor& Target);
	void SyncTexture2D(const TCHAR* AliasName, TObjectPtr<UTexture2D>& Target);
	void SyncTextureCube(const TCHAR* AliasName, TObjectPtr<UTextureCube>& Target);
	void SyncBlendOperation(const TCHAR* AliasName, ElilToonBlendOperation& Target);
	void SyncLayerAlphaMode(const TCHAR* AliasName, ElilToonLayerAlphaMode& Target);
	void SyncUVMode(const TCHAR* AliasName, ElilToonUVMode& Target, int32 MaxMode);
	void SyncOutlineVertexColorMode(const TCHAR* AliasName, ElilToonOutlineVertexColorMode& Target);
	void SyncDistanceFadeMode(const TCHAR* AliasName, ElilToonDistanceFadeMode& Target);
	void SyncAudioLinkUVMode(const TCHAR* AliasName, ElilToonAudioLinkUVMode& Target);
	void SyncAudioLinkVertexUVMode(const TCHAR* AliasName, ElilToonAudioLinkVertexUVMode& Target);
	void SyncIDMaskSource(const TCHAR* AliasName, ElilToonIDMaskSource& Target);
	void SyncUDIMDiscardMode(const TCHAR* AliasName, ElilToonUDIMDiscardMode& Target);
	void SyncTransparentPreOutType(const TCHAR* AliasName, ElilToonTransparentPreOutType& Target);
	void SyncStencilCompare(const TCHAR* AliasName, ElilToonStencilCompare& Target);
	void SyncStencilOperation(const TCHAR* AliasName, ElilToonStencilOperation& Target);
	void SyncCullMode(const TCHAR* AliasName, ElilToonCullMode& Target);
	void SyncBlendFactor(const TCHAR* AliasName, ElilToonRenderBlendFactor& Target);
	void SyncBlendOp(const TCHAR* AliasName, ElilToonRenderBlendOperation& Target);
	void SyncZTest(const TCHAR* AliasName, ElilToonZTest& Target);
	void SyncForwardAddBlend(const TCHAR* SrcAlias, const TCHAR* DstAlias, const TCHAR* OpAlias, ElilToonAdditionalLightBlendMode& Target);
	void SyncEmissionBlink(const TCHAR* AliasName, float& Strength, bool& bSequence, float& Speed, float& Offset);
	void SyncDissolveParams(const TCHAR* AliasName, ElilToonDissolveMode& Mode, ElilToonDissolveShape& Shape, float& Threshold, float& Border);
	void SyncUDIMDiscardRowBit(
		const TCHAR* AliasName,
		FLinearColor& Row,
		const int32 ColumnIndex);

	void SynchronizeSurface();
	void SynchronizeLighting();
	void SynchronizeEffects();
	void SynchronizeGeometry();
	void SynchronizeRenderState();
};
}
#endif
