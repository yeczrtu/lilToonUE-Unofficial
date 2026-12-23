#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialExpressionCustomOutput.h"
#include "MaterialExpressionlilToonOutput.generated.h"

/**
 * Marks a material as a lilToon host and hands its values to lilToon's own mesh pass. The engine's passes never
 * call these outputs, so what is connected here costs them nothing.
 */
UCLASS(collapsecategories, hidecategories = Object)
class LILTOONMATERIAL_API UMaterialExpressionlilToonOutput : public UMaterialExpressionCustomOutput
{
	GENERATED_BODY()

public:
	enum EOutput : int32
	{
		/** The shading of a pixel (lilToonSurfaceNode.ush). */
		Surface,
		/** The outline's vertex offset (lilToonOutlineVertexNode.ush). Vertex shader. */
		OutlineVertex,
		/** The outline's color (lilToonOutlineColorNode.ush). */
		OutlineColor,
		/** The alpha the engine's passes clip with. */
		Alpha,
		/** Render state the mesh pass reads by parameter name. No shader calls it; it keeps the parameters listed in instances. */
		State,
		Count
	};

	UMaterialExpressionlilToonOutput(const FObjectInitializer& ObjectInitializer);

	UPROPERTY(meta = (RequiredInput = "true"))
	FExpressionInput SurfaceInput;

	UPROPERTY(meta = (RequiredInput = "false"))
	FExpressionInput OutlineVertexInput;

	UPROPERTY(meta = (RequiredInput = "false"))
	FExpressionInput OutlineColorInput;

	UPROPERTY(meta = (RequiredInput = "true"))
	FExpressionInput AlphaInput;

	UPROPERTY(meta = (RequiredInput = "false"))
	FExpressionInput StateInput;

	/** Draws the mesh shifted away from the light and multiplies what is behind it (lilToonFakeShadow). */
	UPROPERTY(EditAnywhere, Category = "lilToon")
	bool bFakeShadow = false;

	virtual int32 GetNumOutputs() const override { return Count; }
	virtual int32 GetMaxOutputs() const override { return Count; }
	virtual FString GetFunctionName() const override { return TEXT("GetlilToonOutput"); }
	virtual FString GetDisplayName() const override { return TEXT("lilToon Output"); }

#if WITH_EDITOR
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual void GetShaderTags(TArray<FName>& ShaderTagsOut) override;
	virtual void GetIncludeFilePaths(TSet<FString>& OutIncludeFilePaths) const override;
	virtual EShaderFrequency GetShaderFrequency(uint32 OutputIndex) override
	{
		return OutputIndex == OutlineVertex ? SF_Vertex : SF_Pixel;
	}
#endif
};
