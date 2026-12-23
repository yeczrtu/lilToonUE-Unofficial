#include "lilToonHostMaterialBuilder.h"

#include "MaterialDomain.h"
#include "Engine/Texture2D.h"
#include "MaterialExpressionlilToonOutput.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionRayTracingQualitySwitch.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionShadowReplace.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "lilToonHostMaterial.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonHostMaterial, Log, All);

namespace
{
enum class EKind : uint8 { Scalar, Vector, Texture };
enum class ETex : uint8 { White, Black, Normal };

struct FParam
{
	const TCHAR* Name;
	EKind Kind;
	const TCHAR* Group;
	/** Static switch that removes the parameter when it is off; null for one that is always there. */
	const TCHAR* Switch;
	FLinearColor Default;
	ETex Texture = ETex::White;
};

struct FSwitch
{
	const TCHAR* Name;
	const TCHAR* Group;
	bool bDefault;
};

FParam S(const TCHAR* Name, const TCHAR* Group, const TCHAR* Switch, float Default)
{
	return {Name, EKind::Scalar, Group, Switch, FLinearColor(Default, 0, 0, 0)};
}
FParam V(const TCHAR* Name, const TCHAR* Group, const TCHAR* Switch, float R, float G, float B, float A)
{
	return {Name, EKind::Vector, Group, Switch, FLinearColor(R, G, B, A)};
}
FParam T(const TCHAR* Name, const TCHAR* Group, const TCHAR* Switch, ETex Texture = ETex::White)
{
	return {Name, EKind::Texture, Group, Switch, FLinearColor::White, Texture};
}

/** Parameter groups of the material instance editor. */
struct FGroup
{
	static constexpr const TCHAR* Main = TEXT("01 - Main");
	static constexpr const TCHAR* Alpha = TEXT("02 - Alpha");
	static constexpr const TCHAR* Light = TEXT("03 - Lighting");
	static constexpr const TCHAR* Shadow = TEXT("04 - Shadow");
	static constexpr const TCHAR* Normal = TEXT("05 - Normal Map");
	static constexpr const TCHAR* MatCap = TEXT("06 - MatCap");
	static constexpr const TCHAR* Rim = TEXT("07 - Rim Light");
	static constexpr const TCHAR* Emission = TEXT("08 - Emission");
	static constexpr const TCHAR* Outline = TEXT("09 - Outline");
	static constexpr const TCHAR* State = TEXT("10 - Render State");
};

const TCHAR* const UseShadow = TEXT("UseShadow");
const TCHAR* const UseShadowMasks = TEXT("UseShadowMasks");
const TCHAR* const UseShadowColorTex = TEXT("UseShadowColorTex");
const TCHAR* const UseReceiveShadow = TEXT("UseReceiveShadow");
const TCHAR* const UseNormalMap = TEXT("UseNormalMap");
const TCHAR* const UseMatCap = TEXT("UseMatCap");
const TCHAR* const UseRim = TEXT("UseRim");
const TCHAR* const UseEmission = TEXT("UseEmission");
const TCHAR* const UseAlphaMask = TEXT("UseAlphaMask");
const TCHAR* const UseMainColorAdjust = TEXT("UseMainColorAdjust");
const TCHAR* const UseMainGradation = TEXT("UseMainGradation");
const TCHAR* const UseOutlineTexHSVG = TEXT("UseOutlineTexHSVG");
const TCHAR* const UseOutlineVector = TEXT("UseOutlineVector");

TConstArrayView<FSwitch> GetSwitches()
{
	static const FSwitch Switches[] = {
		{UseMainColorAdjust, FGroup::Main, false},
		{lilToon::Host::OwnStateSwitch, FGroup::State, false},
		{UseMainGradation, FGroup::Main, false},
		{UseAlphaMask, FGroup::Alpha, false},
		{UseShadow, FGroup::Shadow, false},
		{UseShadowMasks, FGroup::Shadow, false},
		{UseShadowColorTex, FGroup::Shadow, false},
		{UseReceiveShadow, FGroup::Shadow, false},
		{UseNormalMap, FGroup::Normal, false},
		{UseMatCap, FGroup::MatCap, false},
		{UseRim, FGroup::Rim, false},
		{UseEmission, FGroup::Emission, false},
		{UseOutlineTexHSVG, FGroup::Outline, false},
		{UseOutlineVector, FGroup::Outline, false},
	};
	return Switches;
}

/** Defaults are lilToon's own. */
TConstArrayView<FParam> GetSurfaceParams()
{
	static const FParam Params[] = {
		T(TEXT("MainTex"), FGroup::Main, nullptr),
		V(TEXT("MainTexST"), FGroup::Main, nullptr, 1, 1, 0, 0),
		V(TEXT("MainTexScrollRotate"), FGroup::Main, nullptr, 0, 0, 0, 0),
		V(TEXT("BaseColor"), FGroup::Main, nullptr, 1, 1, 1, 1),
		S(TEXT("FlipBackfaceNormal"), FGroup::Main, nullptr, 0),
		S(TEXT("ShiftBackfaceUV"), FGroup::Main, nullptr, 0),
		V(TEXT("BackfaceColor"), FGroup::Main, nullptr, 0, 0, 0, 0),
		V(TEXT("MainTexHSVG"), FGroup::Main, UseMainColorAdjust, 0, 1, 1, 1),
		T(TEXT("MainColorAdjustMask"), FGroup::Main, UseMainColorAdjust),
		T(TEXT("MainGradationTex"), FGroup::Main, UseMainGradation),
		S(TEXT("MainGradationStrength"), FGroup::Main, UseMainGradation, 0),

		S(TEXT("AlphaCutoff"), FGroup::Alpha, nullptr, 0.5f),
		S(TEXT("LightMinLimit"), FGroup::Light, nullptr, 0.05f),
		S(TEXT("LightMaxLimit"), FGroup::Light, nullptr, 1),
		S(TEXT("MonochromeLighting"), FGroup::Light, nullptr, 0),
		S(TEXT("AsUnlit"), FGroup::Light, nullptr, 0),
		S(TEXT("AAStrength"), FGroup::Light, nullptr, 1),
		V(TEXT("LightDirectionOverride"), FGroup::Light, nullptr, 0.001f, 0.001f, 0.002f, 0),

		S(TEXT("ShadowStrength"), FGroup::Shadow, UseShadow, 1),
		V(TEXT("ShadowColor1"), FGroup::Shadow, UseShadow, 0.6735f, 0.4910f, 0.5843f, 1),
		S(TEXT("ShadowBorder"), FGroup::Shadow, UseShadow, 0.5f),
		S(TEXT("ShadowBlur"), FGroup::Shadow, UseShadow, 0.1f),
		S(TEXT("ShadowNormalStrength"), FGroup::Shadow, UseShadow, 1),
		S(TEXT("ShadowReceive"), FGroup::Shadow, UseReceiveShadow, 1),
		V(TEXT("ShadowColor2"), FGroup::Shadow, UseShadow, 0.4232f, 0.2918f, 0.4179f, 1),
		S(TEXT("Shadow2ndBorder"), FGroup::Shadow, UseShadow, 0.15f),
		S(TEXT("Shadow2ndBlur"), FGroup::Shadow, UseShadow, 0.1f),
		S(TEXT("Shadow2ndNormalStrength"), FGroup::Shadow, UseShadow, 1),
		S(TEXT("Shadow2ndReceive"), FGroup::Shadow, UseReceiveShadow, 0),
		V(TEXT("ShadowColor3"), FGroup::Shadow, UseShadow, 0, 0, 0, 0),
		S(TEXT("Shadow3rdBorder"), FGroup::Shadow, UseShadow, 0.25f),
		S(TEXT("Shadow3rdBlur"), FGroup::Shadow, UseShadow, 0.1f),
		S(TEXT("Shadow3rdNormalStrength"), FGroup::Shadow, UseShadow, 1),
		S(TEXT("Shadow3rdReceive"), FGroup::Shadow, UseReceiveShadow, 0),
		V(TEXT("ShadowBorderColor"), FGroup::Shadow, UseShadow, 1, 0.0100f, 0, 1),
		S(TEXT("ShadowBorderRange"), FGroup::Shadow, UseShadow, 0.08f),
		S(TEXT("ShadowMainStrength"), FGroup::Shadow, UseShadow, 0),
		S(TEXT("ShadowEnvStrength"), FGroup::Shadow, UseShadow, 0),
		S(TEXT("BackfaceForceShadow"), FGroup::Shadow, UseShadow, 0),
		S(TEXT("ShadowMaskType"), FGroup::Shadow, UseShadowMasks, 0),
		S(TEXT("ShadowFlatBorder"), FGroup::Shadow, UseShadowMasks, 1),
		S(TEXT("ShadowFlatBlur"), FGroup::Shadow, UseShadowMasks, 1),
		T(TEXT("ShadowStrengthMask"), FGroup::Shadow, UseShadowMasks),
		T(TEXT("ShadowBlurMask"), FGroup::Shadow, UseShadowMasks),
		T(TEXT("ShadowBorderMask"), FGroup::Shadow, UseShadowMasks),
		V(TEXT("ShadowMaskLOD"), FGroup::Shadow, UseShadowMasks, 0, 0, 0, 0),
		V(TEXT("ShadowAOShift"), FGroup::Shadow, UseShadowMasks, 1, 0, 1, 0),
		V(TEXT("ShadowAOShift2"), FGroup::Shadow, UseShadowMasks, 1, 0, 1, 0),
		S(TEXT("ShadowPostAO"), FGroup::Shadow, UseShadowMasks, 0),
		T(TEXT("ShadowColorTex"), FGroup::Shadow, UseShadowColorTex, ETex::Black),
		T(TEXT("Shadow2ndColorTex"), FGroup::Shadow, UseShadowColorTex, ETex::Black),
		T(TEXT("Shadow3rdColorTex"), FGroup::Shadow, UseShadowColorTex, ETex::Black),

		T(TEXT("NormalMap"), FGroup::Normal, UseNormalMap, ETex::Normal),
		V(TEXT("NormalMapST"), FGroup::Normal, UseNormalMap, 1, 1, 0, 0),
		S(TEXT("NormalMapScale"), FGroup::Normal, UseNormalMap, 1),

		T(TEXT("MatCapTex"), FGroup::MatCap, UseMatCap),
		V(TEXT("MatCapTexST"), FGroup::MatCap, UseMatCap, 1, 1, 0, 0),
		V(TEXT("MatCapColor"), FGroup::MatCap, UseMatCap, 1, 1, 1, 1),
		S(TEXT("MatCapBlend"), FGroup::MatCap, UseMatCap, 1),
		T(TEXT("MatCapBlendMask"), FGroup::MatCap, UseMatCap),
		V(TEXT("MatCapBlendMaskST"), FGroup::MatCap, UseMatCap, 1, 1, 0, 0),
		S(TEXT("MatCapBlendMode"), FGroup::MatCap, UseMatCap, 1),
		S(TEXT("MatCapEnableLighting"), FGroup::MatCap, UseMatCap, 1),
		S(TEXT("MatCapShadowMask"), FGroup::MatCap, UseMatCap, 0),
		S(TEXT("MatCapMainStrength"), FGroup::MatCap, UseMatCap, 0),
		S(TEXT("MatCapNormalStrength"), FGroup::MatCap, UseMatCap, 1),
		S(TEXT("MatCapApplyTransparency"), FGroup::MatCap, UseMatCap, 1),
		S(TEXT("MatCapBackfaceMask"), FGroup::MatCap, UseMatCap, 0),
		S(TEXT("MatCapLod"), FGroup::MatCap, UseMatCap, 0),
		S(TEXT("MatCapZRotCancel"), FGroup::MatCap, UseMatCap, 1),
		S(TEXT("MatCapPerspective"), FGroup::MatCap, UseMatCap, 1),

		V(TEXT("RimColor"), FGroup::Rim, UseRim, 0.3916f, 0.3095f, 0.2918f, 1),
		T(TEXT("RimColorTex"), FGroup::Rim, UseRim),
		V(TEXT("RimColorTexST"), FGroup::Rim, UseRim, 1, 1, 0, 0),
		V(TEXT("RimIndirColor"), FGroup::Rim, UseRim, 1, 1, 1, 1),
		S(TEXT("RimMainStrength"), FGroup::Rim, UseRim, 0),
		S(TEXT("RimNormalStrength"), FGroup::Rim, UseRim, 1),
		S(TEXT("RimBorder"), FGroup::Rim, UseRim, 0.5f),
		S(TEXT("RimBlur"), FGroup::Rim, UseRim, 0.65f),
		S(TEXT("RimPower"), FGroup::Rim, UseRim, 3.5f),
		S(TEXT("RimEnableLighting"), FGroup::Rim, UseRim, 1),
		S(TEXT("RimShadowMask"), FGroup::Rim, UseRim, 0.5f),
		S(TEXT("RimBackfaceMask"), FGroup::Rim, UseRim, 1),
		S(TEXT("RimApplyTransparency"), FGroup::Rim, UseRim, 1),
		S(TEXT("RimDirStrength"), FGroup::Rim, UseRim, 0),
		S(TEXT("RimDirRange"), FGroup::Rim, UseRim, 0),
		S(TEXT("RimIndirRange"), FGroup::Rim, UseRim, 0),
		S(TEXT("RimIndirBorder"), FGroup::Rim, UseRim, 0.5f),
		S(TEXT("RimIndirBlur"), FGroup::Rim, UseRim, 0.1f),
		S(TEXT("RimBlendMode"), FGroup::Rim, UseRim, 1),

		T(TEXT("EmissionTex"), FGroup::Emission, UseEmission),
		V(TEXT("EmissionTexST"), FGroup::Emission, UseEmission, 1, 1, 0, 0),
		V(TEXT("EmissionTexScrollRotate"), FGroup::Emission, UseEmission, 0, 0, 0, 0),
		S(TEXT("EmissionTexUVMode"), FGroup::Emission, UseEmission, 0),
		V(TEXT("EmissionColor"), FGroup::Emission, UseEmission, 1, 1, 1, 1),
		S(TEXT("EmissionStrength"), FGroup::Emission, UseEmission, 1),
		T(TEXT("EmissionBlendMask"), FGroup::Emission, UseEmission),
		V(TEXT("EmissionBlendMaskST"), FGroup::Emission, UseEmission, 1, 1, 0, 0),
		V(TEXT("EmissionBlendMaskScrollRotate"), FGroup::Emission, UseEmission, 0, 0, 0, 0),
		S(TEXT("EmissionBlendMode"), FGroup::Emission, UseEmission, 1),
		S(TEXT("EmissionMainStrength"), FGroup::Emission, UseEmission, 0),
		S(TEXT("EmissionFluorescence"), FGroup::Emission, UseEmission, 0),
		V(TEXT("EmissionBlink"), FGroup::Emission, UseEmission, 0, 0, UE_PI, 0),
	};
	return Params;
}

TConstArrayView<FParam> GetAlphaParams()
{
	static const FParam Params[] = {
		T(TEXT("MainTex"), FGroup::Main, nullptr),
		V(TEXT("MainTexST"), FGroup::Main, nullptr, 1, 1, 0, 0),
		V(TEXT("MainTexScrollRotate"), FGroup::Main, nullptr, 0, 0, 0, 0),
		V(TEXT("BaseColor"), FGroup::Main, nullptr, 1, 1, 1, 1),
		T(TEXT("AlphaMask"), FGroup::Alpha, UseAlphaMask),
		V(TEXT("AlphaMaskST"), FGroup::Alpha, UseAlphaMask, 1, 1, 0, 0),
		S(TEXT("AlphaMaskMode"), FGroup::Alpha, UseAlphaMask, 0),
		S(TEXT("AlphaMaskScale"), FGroup::Alpha, UseAlphaMask, 1),
		S(TEXT("AlphaMaskValue"), FGroup::Alpha, UseAlphaMask, 0),
	};
	return Params;
}

TConstArrayView<FParam> GetRayHitParams()
{
	static const FParam Params[] = {
		T(TEXT("MainTex"), FGroup::Main, nullptr),
		V(TEXT("MainTexST"), FGroup::Main, nullptr, 1, 1, 0, 0),
		V(TEXT("BaseColor"), FGroup::Main, nullptr, 1, 1, 1, 1),
	};
	return Params;
}

TConstArrayView<FParam> GetOutlineVertexParams()
{
	static const FParam Params[] = {
		V(TEXT("MainTexST"), FGroup::Main, nullptr, 1, 1, 0, 0),
		S(TEXT("OutlineWidth"), FGroup::Outline, nullptr, 0.08f),
		T(TEXT("OutlineWidthMask"), FGroup::Outline, nullptr),
		S(TEXT("OutlineFixWidth"), FGroup::Outline, nullptr, 0.5f),
		S(TEXT("OutlineVertexR2Width"), FGroup::Outline, nullptr, 0),
		S(TEXT("OutlineZBias"), FGroup::Outline, nullptr, 0),
		S(TEXT("OutlineDeleteMesh"), FGroup::Outline, nullptr, 0),
		T(TEXT("OutlineVectorTex"), FGroup::Outline, UseOutlineVector, ETex::Normal),
		S(TEXT("OutlineVectorScale"), FGroup::Outline, UseOutlineVector, 1),
	};
	return Params;
}

TConstArrayView<FParam> GetOutlineColorParams()
{
	static const FParam Params[] = {
		V(TEXT("OutlineColor"), FGroup::Outline, nullptr, 0.3185f, 0.2623f, 0.3916f, 1),
		T(TEXT("OutlineColorTex"), FGroup::Outline, nullptr),
		V(TEXT("OutlineColorTexST"), FGroup::Outline, nullptr, 1, 1, 0, 0),
		V(TEXT("OutlineColorTexScrollRotate"), FGroup::Outline, nullptr, 0, 0, 0, 0),
		V(TEXT("OutlineTexHSVG"), FGroup::Outline, UseOutlineTexHSVG, 0, 1, 1, 1),
		V(TEXT("OutlineLitColor"), FGroup::Outline, nullptr, 1, 0.2140f, 0, 0),
		S(TEXT("OutlineLitApplyTex"), FGroup::Outline, nullptr, 0),
		S(TEXT("OutlineLitScale"), FGroup::Outline, nullptr, 10),
		S(TEXT("OutlineLitOffset"), FGroup::Outline, nullptr, -8),
		S(TEXT("OutlineEnableLighting"), FGroup::Outline, nullptr, 1),
		S(TEXT("AlphaCutoff"), FGroup::Alpha, nullptr, 0.5f),
		T(TEXT("AlphaMask"), FGroup::Alpha, UseAlphaMask),
		V(TEXT("AlphaMaskST"), FGroup::Alpha, UseAlphaMask, 1, 1, 0, 0),
		S(TEXT("AlphaMaskMode"), FGroup::Alpha, UseAlphaMask, 0),
		S(TEXT("AlphaMaskScale"), FGroup::Alpha, UseAlphaMask, 1),
		S(TEXT("AlphaMaskValue"), FGroup::Alpha, UseAlphaMask, 0),
		S(TEXT("LightMinLimit"), FGroup::Light, nullptr, 0.05f),
		S(TEXT("LightMaxLimit"), FGroup::Light, nullptr, 1),
		S(TEXT("MonochromeLighting"), FGroup::Light, nullptr, 0),
		S(TEXT("AsUnlit"), FGroup::Light, nullptr, 0),
	};
	return Params;
}

class FHostBuilder
{
public:
	explicit FHostBuilder(UMaterial* InMaterial) : Material(InMaterial) {}

	template <typename ExpressionType>
	ExpressionType* Add(int32 Column)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(Material, NAME_None, RF_Transactional);
		Expression->Material = Material;
		Expression->MaterialExpressionGuid = FGuid::NewDeterministicGuid(FString::Printf(TEXT("%s.%d"), *Material->GetName(), ExpressionCount++));
		Expression->MaterialExpressionEditorX = Column * 320 - 2400;
		Expression->MaterialExpressionEditorY = Rows.FindOrAdd(Column)++ * 90;
		Material->GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	UMaterialExpression* Param(const FParam& Info, int32 SortPriority)
	{
		if (UMaterialExpression** Found = Params.Find(Info.Name))
		{
			return *Found;
		}
		UMaterialExpression* Result = nullptr;
		if (Info.Kind == EKind::Scalar)
		{
			UMaterialExpressionScalarParameter* Node = Add<UMaterialExpressionScalarParameter>(0);
			Node->DefaultValue = Info.Default.R;
			SetParameter(Node, Info, SortPriority);
			Result = Node;
		}
		else if (Info.Kind == EKind::Vector)
		{
			UMaterialExpressionVectorParameter* Node = Add<UMaterialExpressionVectorParameter>(0);
			Node->DefaultValue = Info.Default;
			SetParameter(Node, Info, SortPriority);
			Result = Node;
		}
		else
		{
			UMaterialExpressionTextureObjectParameter* Node = Add<UMaterialExpressionTextureObjectParameter>(0);
			Node->Texture = LoadObject<UTexture2D>(nullptr,
				Info.Texture == ETex::White ? TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture") :
				Info.Texture == ETex::Black ? TEXT("/lilToonUE/Materials/Defaults/T_lilToonTransparentWhite.T_lilToonTransparentWhite") :
				TEXT("/Engine/EngineMaterials/FlatNormal.FlatNormal"));
			Node->AutoSetSampleType();
			Node->ParameterName = Info.Name;
			Node->Group = Info.Group;
			Node->SortPriority = SortPriority;
			Node->ExpressionGUID = Node->MaterialExpressionGuid;
			Result = Node;
		}
		Params.Add(Info.Name, Result);
		return Result;
	}

	UMaterialExpressionStaticSwitchParameter* Switch(const TCHAR* Name, int32 Column)
	{
		const FSwitch* Info = GetSwitches().FindByPredicate([Name](const FSwitch& Candidate) { return FCString::Strcmp(Candidate.Name, Name) == 0; });
		check(Info);
		UMaterialExpressionStaticSwitchParameter* Node = Add<UMaterialExpressionStaticSwitchParameter>(Column);
		Node->DefaultValue = Info->bDefault;
		Node->ParameterName = Name;
		Node->Group = Info->Group;
		Node->SortPriority = 0;
		Node->ExpressionGUID = FGuid::NewDeterministicGuid(FString::Printf(TEXT("%s.%s"), *Material->GetName(), Name));
		return Node;
	}

	/** 1 where the feature is on, 0 where it is off: a constant once compiled. */
	UMaterialExpression* SwitchValue(const TCHAR* Name)
	{
		if (UMaterialExpression** Found = SwitchValues.Find(Name))
		{
			return *Found;
		}
		UMaterialExpressionStaticSwitchParameter* Node = Switch(Name, 1);
		Node->A.Connect(0, Constant(1.0f));
		Node->B.Connect(0, Constant(0.0f));
		return SwitchValues.Add(Name, Node);
	}

	/** The parameter where its feature is on, its default where it is off, so that it leaves the compiled material. */
	void Connect(FExpressionInput& Input, const FParam& Info, int32 SortPriority)
	{
		UMaterialExpression* Value = Param(Info, SortPriority);
		// Output 5 of a vector parameter is RGBA; output 0 is RGB.
		const int32 ValueOutput = Info.Kind == EKind::Vector ? 5 : 0;
		if (!Info.Switch)
		{
			Input.Connect(ValueOutput, Value);
			return;
		}
		if (UMaterialExpression** Found = Gated.Find(Info.Name))
		{
			Input.Connect(0, *Found);
			return;
		}
		UMaterialExpressionStaticSwitchParameter* Node = Switch(Info.Switch, 1);
		Node->A.Connect(ValueOutput, Value);
		if (Info.Kind == EKind::Texture)
		{
			Node->B.Connect(0, Param(GetSurfaceParams()[0], 0));
		}
		else if (Info.Kind == EKind::Scalar)
		{
			Node->B.Connect(0, Constant(Info.Default.R));
		}
		else
		{
			UMaterialExpressionConstant4Vector* Default = Add<UMaterialExpressionConstant4Vector>(0);
			Default->Constant = Info.Default;
			Node->B.Connect(0, Default);
		}
		Gated.Add(Info.Name, Node);
		Input.Connect(0, Node);
	}

	UMaterialExpression* Constant(float Value)
	{
		UMaterialExpressionConstant*& Node = Constants.FindOrAdd(Value);
		if (!Node)
		{
			Node = Add<UMaterialExpressionConstant>(0);
			Node->R = Value;
		}
		return Node;
	}

	/** A Custom node whose body is a file under Shaders/Private. */
	UMaterialExpressionCustom* Body(const TCHAR* File, const TCHAR* Return, TConstArrayView<FParam> Inputs, TConstArrayView<const TCHAR*> Switches)
	{
		UMaterialExpressionCustom* Node = Add<UMaterialExpressionCustom>(2);
		Node->Description = File;
		Node->OutputType = CMOT_Float1;
		Node->IncludeFilePaths = {TEXT("/Plugin/lilToonUE/Private/lilToonCoreCommon.ush")};
		Node->Code = FString::Printf(TEXT("#include \"/Plugin/lilToonUE/Private/%s.ush\"\r\nreturn %s;"), File, Return);
		Node->Inputs.Reset();
		Node->Inputs.SetNum(Inputs.Num() + Switches.Num());
		for (int32 Index = 0; Index < Inputs.Num(); ++Index)
		{
			Node->Inputs[Index].InputName = Inputs[Index].Name;
			Connect(Node->Inputs[Index].Input, Inputs[Index], Index + 1);
		}
		for (int32 Index = 0; Index < Switches.Num(); ++Index)
		{
			FCustomInput& Input = Node->Inputs[Inputs.Num() + Index];
			Input.InputName = Switches[Index];
			Input.Input.Connect(0, SwitchValue(Switches[Index]));
		}
		return Node;
	}

	/** The other bodies read Parameters.TexCoords, which exist only where a node of the material uses them. */
	void AddUV(UMaterialExpressionCustom* Node)
	{
		Node->Inputs.AddDefaulted_GetRef().InputName = TEXT("UV");
		Node->Inputs.Last().Input.Connect(0, Add<UMaterialExpressionTextureCoordinate>(0));
	}

	UMaterialExpression* AlphaBody()
	{
		UMaterialExpressionCustom* Node = Body(TEXT("lilToonAlphaNode"), TEXT("lilAlpha"), GetAlphaParams(), {UseAlphaMask});
		AddUV(Node);
		Node->Inputs.AddDefaulted_GetRef().InputName = TEXT("Time");
		Node->Inputs.Last().Input.Connect(0, Add<UMaterialExpressionTime>(0));
		return Node;
	}

	/** The render state parameters, summed into one value that nothing evaluates. */
	UMaterialExpression* StateSum()
	{
		using namespace lilToon::Host::State;
		struct FState { FName Name; FLinearColor Default; const TCHAR* Channels[4]; };
		const FState States[] = {
			{Render, FLinearColor(0, 2000, 1, 2), {TEXT("Blend Mode"), TEXT("Queue"), TEXT("ZWrite"), TEXT("ZTest")}},
			{Blend, FLinearColor(1, 0, 0, 15), {TEXT("Source"), TEXT("Destination"), TEXT("Operation"), TEXT("Color Mask")}},
			{Stencil, FLinearColor(0, 255, 255, 8), {TEXT("Reference"), TEXT("Read Mask"), TEXT("Write Mask"), TEXT("Compare")}},
			{Surface, FLinearColor(2, 0, 0, 0), {TEXT("Cull"), TEXT("Receives Shadow"), TEXT("-"), TEXT("-")}},
			{StencilOps, FLinearColor(0, 0, 0, 0), {TEXT("Pass"), TEXT("Fail"), TEXT("ZFail"), TEXT("-")}},
			{Outline, FLinearColor(0, 1, 2, 1), {TEXT("Enabled"), TEXT("ZWrite"), TEXT("ZTest"), TEXT("Cull")}},
			{OutlineBlend, FLinearColor(1, 0, 0, 15), {TEXT("Source"), TEXT("Destination"), TEXT("Operation"), TEXT("Color Mask")}},
			{OutlineStencil, FLinearColor(0, 255, 255, 8), {TEXT("Reference"), TEXT("Read Mask"), TEXT("Write Mask"), TEXT("Compare")}},
			{OutlineStencilOps, FLinearColor(0, 0, 0, 0), {TEXT("Pass"), TEXT("Fail"), TEXT("ZFail"), TEXT("-")}},
		};
		UMaterialExpression* Sum = Constant(0.0f);
		int32 Priority = 0;
		for (const FState& Info : States)
		{
			UMaterialExpressionVectorParameter* Node = Add<UMaterialExpressionVectorParameter>(0);
			Node->DefaultValue = Info.Default;
			FParam AsParam = V(TEXT(""), FGroup::State, nullptr, 0, 0, 0, 0);
			SetParameter(Node, AsParam, Priority++);
			Node->ParameterName = Info.Name;
			Node->ChannelNames.R = FText::FromString(Info.Channels[0]);
			Node->ChannelNames.G = FText::FromString(Info.Channels[1]);
			Node->ChannelNames.B = FText::FromString(Info.Channels[2]);
			Node->ChannelNames.A = FText::FromString(Info.Channels[3]);
			UMaterialExpressionAdd* Next = Add<UMaterialExpressionAdd>(1);
			Next->A.Connect(0, Sum);
			Next->B.Connect(5, Node);
			Sum = Next;
		}
		// On in every imported instance. It gives the instance a shader map entry of its own, which is how the renderer
		// finds the instance's render state when the engine asks for the pipeline states to create ahead.
		UMaterialExpressionStaticSwitchParameter* Own = Switch(lilToon::Host::OwnStateSwitch, 2);
		Own->A.Connect(0, Sum);
		Own->B.Connect(0, Constant(0.0f));
		return Own;
	}

	static void SetParameter(UMaterialExpressionParameter* Node, const FParam& Info, int32 SortPriority)
	{
		Node->ParameterName = Info.Name;
		Node->Group = Info.Group;
		Node->SortPriority = SortPriority;
		Node->ExpressionGUID = Node->MaterialExpressionGuid;
	}

	UMaterial* Material;
	int32 ExpressionCount = 0;
	TMap<int32, int32> Rows;
	TMap<FString, UMaterialExpression*> Params;
	TMap<FString, UMaterialExpression*> Gated;
	TMap<FString, UMaterialExpression*> SwitchValues;
	TMap<float, UMaterialExpressionConstant*> Constants;
};

UMaterial* OpenHost(const TCHAR* ObjectPath)
{
	const FString PackageName = FPackageName::ObjectPathToPackageName(FString(ObjectPath));
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	UMaterial* Material = LoadObject<UMaterial>(nullptr, ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Material)
	{
		Material = NewObject<UMaterial>(CreatePackage(*PackageName), *AssetName, RF_Public | RF_Standalone | RF_Transactional);
	}
	Material->PreEditChange(nullptr);
	Material->GetExpressionCollection().Empty();
	UMaterialEditorOnlyData* Data = Material->GetEditorOnlyData();
	Data->EmissiveColor = FColorMaterialInput();
	Data->Opacity = FScalarMaterialInput();
	Data->OpacityMask = FScalarMaterialInput();
	Material->MaterialDomain = MD_Surface;
	Material->SetShadingModel(MSM_Unlit);
	Material->TwoSided = false;
	// Translucent instances draw nothing in the engine's translucency: keep them out of the separate pass, which costs a composite.
	Material->TranslucencyPass = MTP_BeforeDOF;
	Material->bAutomaticallySetUsageInEditor = false;
	Material->SetUsageByFlag(MATUSAGE_SkeletalMesh, true);
	Material->SetUsageByFlag(MATUSAGE_MorphTargets, true);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
	return Material;
}

bool SaveHost(UMaterial* Material)
{
	Material->PostEditChange();
	Material->MarkPackageDirty();
	UPackage* Package = Material->GetPackage();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	const bool bSaved = UPackage::SavePackage(Package, Material, *File, Args);
	UE_LOG(LoglilToonHostMaterial, Display, TEXT("%s: %d expressions, saved %d"), *Material->GetPathName(), Material->GetExpressions().Num(), bSaved);
	return bSaved;
}
}

bool UlilToonHostMaterialLibrary::BuildHostMaterials()
{
	bool bResult = true;
	{
		UMaterial* Material = OpenHost(lilToon::Host::SurfaceMaterialPath);
		Material->BlendMode = BLEND_Opaque;
		Material->OpacityMaskClipValue = 0.5f;
		FHostBuilder Builder(Material);
		UMaterialExpression* AlphaValue = Builder.AlphaBody();

		// The mask is the distance to the cutoff around the fixed clip value, so that the cutoff stays a parameter.
		UMaterialExpression* Cutoff = Builder.Param(S(TEXT("AlphaCutoff"), FGroup::Alpha, nullptr, 0.5f), 0);
		UMaterialExpressionSubtract* Above = Builder.Add<UMaterialExpressionSubtract>(3);
		Above->A.Connect(0, AlphaValue);
		Above->B.Connect(0, Cutoff);
		UMaterialExpressionAdd* Mask = Builder.Add<UMaterialExpressionAdd>(3);
		Mask->A.Connect(0, Above);
		Mask->B.Connect(0, Builder.Constant(0.5f));

		// A translucent instance (blended materials and those tested against stencil) is invisible to the engine and
		// casts its shadow through the opacity of the shadow pass.
		UMaterialExpressionShadowReplace* Opacity = Builder.Add<UMaterialExpressionShadowReplace>(4);
		Opacity->Default.Connect(0, Builder.Constant(0.0f));
		Opacity->Shadow.Connect(0, Mask);

		UMaterialExpressionlilToonOutput* Output = Builder.Add<UMaterialExpressionlilToonOutput>(4);
		Output->AlphaInput.Connect(0, AlphaValue);
		Output->SurfaceInput.Connect(0, Builder.Body(TEXT("lilToonSurfaceNode"), TEXT("0.0f"), GetSurfaceParams(),
			{UseMainColorAdjust, UseMainGradation, UseNormalMap, UseShadow, UseShadowMasks, UseShadowColorTex, UseReceiveShadow, UseMatCap, UseRim, UseEmission}));
		Output->OutlineVertexInput.Connect(0, Builder.Body(TEXT("lilToonOutlineVertexNode"), TEXT("0.0f"), GetOutlineVertexParams(), {UseOutlineVector}));
		Output->OutlineColorInput.Connect(0, Builder.Body(TEXT("lilToonOutlineColorNode"), TEXT("0.0f"), GetOutlineColorParams(), {UseOutlineTexHSVG, UseAlphaMask}));
		Output->StateInput.Connect(0, Builder.StateSum());

		UMaterialEditorOnlyData* Data = Material->GetEditorOnlyData();
		// Black for the engine's raster passes. A ray that hits the character sees a plain lit surface of its main color.
		UMaterialExpressionCustom* RayHit = Builder.Body(TEXT("lilToonRayHitNode"), TEXT("lilRayHit"), GetRayHitParams(), {});
		RayHit->OutputType = CMOT_Float3;
		Builder.AddUV(RayHit);
		UMaterialExpressionRayTracingQualitySwitch* Emissive = Builder.Add<UMaterialExpressionRayTracingQualitySwitch>(4);
		Emissive->Normal.Connect(0, Builder.Constant(0.0f));
		Emissive->RayTraced.Connect(0, RayHit);
		Data->EmissiveColor.Connect(0, Emissive);
		Data->OpacityMask.Connect(0, Mask);
		Data->Opacity.Connect(0, Opacity);
		bResult &= SaveHost(Material);
	}
	{
		UMaterial* Material = OpenHost(lilToon::Host::FakeShadowMaterialPath);
		Material->BlendMode = BLEND_Translucent;
		FHostBuilder Builder(Material);
		UMaterialExpressionlilToonOutput* Output = Builder.Add<UMaterialExpressionlilToonOutput>(4);
		Output->bFakeShadow = true;
		Output->AlphaInput.Connect(0, Builder.Constant(1.0f));
		static const FParam VertexParams[] = {V(TEXT("FakeShadowVector"), FGroup::Main, nullptr, 0, 0, 0, 0.05f)};
		static const FParam ColorParams[] = {
			T(TEXT("MainTex"), FGroup::Main, nullptr),
			V(TEXT("MainTexST"), FGroup::Main, nullptr, 1, 1, 0, 0),
			V(TEXT("MainTexScrollRotate"), FGroup::Main, nullptr, 0, 0, 0, 0),
			V(TEXT("BaseColor"), FGroup::Main, nullptr, 0.8f, 0.6f, 0.7f, 1),
		};
		Output->OutlineVertexInput.Connect(0, Builder.Body(TEXT("lilToonFakeShadowVertexNode"), TEXT("0.0f"), VertexParams, {}));
		UMaterialExpressionCustom* Color = Builder.Body(TEXT("lilToonFakeShadowColorNode"), TEXT("0.0f"), ColorParams, {});
		Builder.AddUV(Color);
		Output->SurfaceInput.Connect(0, Color);
		Output->StateInput.Connect(0, Builder.StateSum());
		UMaterialEditorOnlyData* Data = Material->GetEditorOnlyData();
		Data->EmissiveColor.Connect(0, Builder.Constant(0.0f));
		Data->Opacity.Connect(0, Builder.Constant(0.0f));
		bResult &= SaveHost(Material);
	}
	{
		UMaterial* Material = OpenHost(lilToon::Host::HiddenMaterialPath);
		Material->BlendMode = BLEND_Translucent;
		FHostBuilder Builder(Material);
		// No pass can be told to skip one section, so it is drawn as nothing. Moving its vertices away instead would
		// make the engine rebuild the whole mesh for ray tracing.
		UMaterialEditorOnlyData* Data = Material->GetEditorOnlyData();
		Data->EmissiveColor.Connect(0, Builder.Constant(0.0f));
		Data->Opacity.Connect(0, Builder.Constant(0.0f));
		bResult &= SaveHost(Material);
	}
	return bResult;
}

