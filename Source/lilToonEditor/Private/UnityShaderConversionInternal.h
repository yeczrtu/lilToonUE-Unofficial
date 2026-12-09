#pragma once
#include "UnityShaderConversion.h"

namespace UE::lilToon::ShaderConversion
{
class FWriter
{
public:
	const FUnityMaterialData& Source;
	FUnityMaterialConversionPlan& Plan;
	FWriter(const FUnityMaterialData& InSource, FUnityMaterialConversionPlan& InPlan) : Source(InSource), Plan(InPlan) {}
	/** False for a saved value the resolved shader does not declare; Unity ignores such values. */
	bool Declares(const FString& Key) const;
	/** Like Declares, also when a catalogued shader only lists its render-state properties. */
	bool DeclaresRenderState(const FString& Key) const;
	bool Has(const FString& Key) const;
	bool HasRenderState(const FString& Key) const;
	float Read(const FString& Key, float Default = 0);
	float ReadRenderState(const FString& Key, float Default = 0);
	FLinearColor ReadColor(const FString& Key, FLinearColor Default = FLinearColor::White);
	bool Toggle(const FString& Key, bool Default = false);
	bool HasTexture(const FString& Key) const;
	void Value(const FString& Field, float Value);
	void ColorValue(const FString& Field, FLinearColor Value);
	void Scalar(const FString& Key, const FString& Field, float Default = 0, float Scale = 1, float Bias = 0);
	void Color(const FString& Key, const FString& Field, FLinearColor Default = FLinearColor::White);
	void Texture(const FString& Key, const FString& Field, EUnityShaderTextureRole Role = EUnityShaderTextureRole::Color,
		const FString& STField = FString());
	void Extract(const FString& Key, const FString& Field, int32 Channel = 0, float Scale = 1, float Bias = 0, const TArray<FString>& Parameters = {});
	void Warn(const FString& Message);
	void NoAnimation(const FString& Field);
	void Normal(const FString& Key, const FString& Strength = TEXT("_BumpScale"), bool Enabled = true);
	void Outline(const FString& Enabled, const FString& Width, const FString& Color, const FString& Mask, float Scale = 1, bool Default = false);
	void Emission(const FString& Enabled, const FString& Color, const FString& Texture, const FString& Strength = FString(), bool Second = false, bool Default = false);
	void Rim(const FString& Enabled, const FString& Color, const FString& Texture, const FString& Power, bool Default = false);
	void MatCap(const FString& Enabled, const FString& Texture, const FString& Color, const FString& Mask, bool Second = false, bool Default = false);
	void Border(float Min, float Max, const FString& Border, const FString& Blur);
};
void ConvertUTS(FWriter& W);
void ConvertMToon(FWriter& W, bool V10);
void ConvertPoiyomi(FWriter& W);
void ConvertSunao(FWriter& W);
void ConvertArktoon(FWriter& W);
void ConvertUnlitWF(FWriter& W);
}
