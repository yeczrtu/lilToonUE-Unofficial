#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"

DECLARE_LOG_CATEGORY_EXTERN(LoglilToonUnityPackageImporter, Log, All);

/** Logs "ImportStep <Name> seconds=..." when the scope ends; sub-stage timing next to the ImportStage lines. */
struct FUnityImportStepTimer
{
	explicit FUnityImportStepTimer(const TCHAR* InName) : Name(InName), Start(FPlatformTime::Seconds()) {}
	~FUnityImportStepTimer()
	{
		UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStep %s seconds=%.6f"), Name, FPlatformTime::Seconds() - Start);
	}

	const TCHAR* Name;
	double Start;
};

/** Sums repeated work (per clip, per material) and logs one ImportStep line with the count when destroyed. */
struct FUnityImportStepTotal
{
	explicit FUnityImportStepTotal(const TCHAR* InName) : Name(InName) {}
	~FUnityImportStepTotal()
	{
		if (Count > 0)
		{
			UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStep %s seconds=%.6f count=%d"), Name, Seconds, Count);
		}
	}

	struct FScope
	{
		explicit FScope(FUnityImportStepTotal& InTotal) : Total(InTotal), Start(FPlatformTime::Seconds()) {}
		~FScope()
		{
			Total.Seconds += FPlatformTime::Seconds() - Start;
			++Total.Count;
		}

		FUnityImportStepTotal& Total;
		double Start;
	};

	const TCHAR* Name;
	double Seconds = 0.0;
	int32 Count = 0;
};
