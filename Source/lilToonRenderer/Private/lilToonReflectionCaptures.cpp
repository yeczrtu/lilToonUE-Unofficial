#include "lilToonReflectionCaptures.h"

#include "HAL/IConsoleManager.h"
#include "SceneProxies/ReflectionCaptureProxy.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"

bool MakelilToonReflectionCapture(
	const FDFVector3& Position,
	float Radius,
	const FVector4f& CaptureProperties,
	const FVector4f& CaptureOffsetAndAverageBrightness,
	const FMatrix44f& BoxTransform,
	const FVector4f& BoxScales,
	FlilToonReflectionCapture& OutCapture)
{
	const FVector3d WorldPosition = Position.GetVector3d();
	const int32 Shape = FMath::RoundToInt32(CaptureProperties.Z);
	// UE packs a plane capture as a box with zero scale; its composite is degenerate.
	if (Shape != EReflectionCaptureShape::Sphere && Shape != EReflectionCaptureShape::Box) return false;
	if (!FMath::IsFinite(Radius) || Radius <= 0.0f || !FMath::IsFinite(CaptureProperties.Y) || CaptureProperties.Y < 0.0f ||
		WorldPosition.ContainsNaN()) return false;
	const bool bBox = Shape == EReflectionCaptureShape::Box;
	OutCapture = FlilToonReflectionCapture();
	OutCapture.WorldPosition = WorldPosition;
	OutCapture.Radius = Radius;
	OutCapture.PositionHighAndRadius = FVector4f(Position.High, Radius);
	OutCapture.PositionLowAndShape = FVector4f(Position.Low, bBox ? 1.0f : 0.0f);
	OutCapture.Properties = FVector4f(CaptureProperties.X, CaptureProperties.Y, CaptureProperties.W, bBox ? BoxScales.W : 0.0f);
	OutCapture.Offset = FVector4f(CaptureOffsetAndAverageBrightness.X, CaptureOffsetAndAverageBrightness.Y, CaptureOffsetAndAverageBrightness.Z, 0.0f);
	if (bBox)
	{
		// UE samples mul(float4(P, 1), BoxTransform); the translation row is zero.
		for (int32 Row = 0; Row < 3; ++Row)
		{
			OutCapture.BoxRows[Row] = FVector4f(BoxTransform.M[Row][0], BoxTransform.M[Row][1], BoxTransform.M[Row][2], BoxScales[Row]);
		}
	}
	return true;
}

int32 SelectlilToonReflectionCaptures(
	TConstArrayView<FlilToonReflectionCapture> Captures,
	const FVector3d& BoundsOrigin,
	double BoundsRadius,
	TArrayView<int32> OutIndices)
{
	int32 Count = 0;
	for (int32 Index = 0; Index < Captures.Num() && Count < OutIndices.Num(); ++Index)
	{
		const FlilToonReflectionCapture& Capture = Captures[Index];
		if (FVector3d::DistSquared(Capture.WorldPosition, BoundsOrigin) <= FMath::Square(Capture.Radius + FMath::Max(BoundsRadius, 0.0)))
		{
			OutIndices[Count++] = Index;
		}
	}
	return Count;
}

TSharedPtr<const FlilToonViewReflectionCaptures, ESPMode::ThreadSafe> BuildlilToonViewReflectionCaptures(const FViewInfo& View)
{
	static const auto* ReflectionEnvironment = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.ReflectionEnvironment"));
	const FScene* Scene = View.Family && View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
	// The view counts are zero without ShowFlags.ReflectionEnvironment and while rendering a capture.
	if (!Scene || View.NumBoxReflectionCaptures + View.NumSphereReflectionCaptures <= 0 ||
		(ReflectionEnvironment && ReflectionEnvironment->GetValueOnRenderThread() == 0) ||
		!Scene->ReflectionSceneData.CubemapArray.IsValid())
	{
		return nullptr;
	}
	TSharedPtr<FlilToonViewReflectionCaptures, ESPMode::ThreadSafe> Result = MakeShared<FlilToonViewReflectionCaptures, ESPMode::ThreadSafe>();
	Result->CubemapArray = Scene->ReflectionSceneData.CubemapArray.GetRenderTarget()->GetRHI();
	// UE already left out captures without uploaded data or an unfinished render.
	for (const FReflectionCaptureSortData& Sorted : Scene->ReflectionSceneData.SortedCaptures)
	{
		FlilToonReflectionCapture Capture;
		if (MakelilToonReflectionCapture(Sorted.Position, Sorted.Radius, Sorted.CaptureProperties,
			Sorted.CaptureOffsetAndAverageBrightness, Sorted.BoxTransform, Sorted.BoxScales, Capture))
		{
			Result->Captures.Add(Capture);
		}
	}
	if (Result->Captures.IsEmpty() || !Result->CubemapArray) return nullptr;
	return Result;
}
