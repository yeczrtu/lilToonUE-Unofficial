#include "MaterialExpressionlilToonOutput.h"

#include "MaterialCompiler.h"
#include "Modules/ModuleManager.h"

UMaterialExpressionlilToonOutput::UMaterialExpressionlilToonOutput(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
	Outputs.Reset();
#endif
}

#if WITH_EDITOR
int32 UMaterialExpressionlilToonOutput::Compile(FMaterialCompiler* Compiler, int32 OutputIndex)
{
	FExpressionInput* const Inputs[Count] = {&SurfaceInput, &OutlineVertexInput, &OutlineColorInput, &AlphaInput, &StateInput};
	int32 Code = INDEX_NONE;
	if (OutputIndex >= 0 && OutputIndex < Count)
	{
		Code = Inputs[OutputIndex]->IsConnected() ? Inputs[OutputIndex]->Compile(Compiler) : Compiler->Constant(OutputIndex == Alpha ? 1.0f : 0.0f);
	}
	return Compiler->CustomOutput(this, OutputIndex, Code);
}

void UMaterialExpressionlilToonOutput::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(bFakeShadow ? TEXT("lilToon Output (Fake Shadow)") : TEXT("lilToon Output"));
}

void UMaterialExpressionlilToonOutput::GetShaderTags(TArray<FName>& ShaderTagsOut)
{
	// lilToonCoreShaders.cpp compiles its shaders for materials with these tags only.
	ShaderTagsOut.Add(bFakeShadow ? TEXT("lilToonFakeShadow") : TEXT("lilToonSurface"));
}

void UMaterialExpressionlilToonOutput::GetIncludeFilePaths(TSet<FString>& OutIncludeFilePaths) const
{
	// The nodes include these inside their bodies, which the engine does not track by itself.
	for (const TCHAR* Name : {TEXT("lilToonCoreCommon"), TEXT("lilToonAlphaNode"), TEXT("lilToonSurfaceNode"),
		TEXT("lilToonOutlineVertexNode"), TEXT("lilToonOutlineColorNode"),
		TEXT("lilToonFakeShadowVertexNode"), TEXT("lilToonFakeShadowColorNode")})
	{
		OutIncludeFilePaths.Add(FString::Printf(TEXT("/Plugin/lilToonUE/Private/Core/%s.ush"), Name));
	}
}
#endif

IMPLEMENT_MODULE(FDefaultModuleImpl, lilToonMaterial)
