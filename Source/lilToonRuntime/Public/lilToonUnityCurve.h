#pragma once

#include "CoreMinimal.h"
#include "lilToonUnityCurve.generated.h"

/** Unity tangent weights are horizontal Bezier handle fractions. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityCurveKey
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") float Time = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") float Value = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") float InSlope = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") float OutSlope = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") float InWeight = 1.0f / 3.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") float OutWeight = 1.0f / 3.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") int32 WeightedMode = 0;
};

USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonUnityCurve
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") TArray<FlilToonUnityCurveKey> Keys;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") int32 PreInfinity = 2;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Unity Curve") int32 PostInfinity = 2;
};
