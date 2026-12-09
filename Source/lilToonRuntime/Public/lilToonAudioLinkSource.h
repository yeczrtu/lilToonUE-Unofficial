#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "lilToonAudioLinkSource.generated.h"

class USoundSubmix;

UENUM(BlueprintType)
enum class ElilToonAudioLinkInput : uint8 { Master, Submix };

UENUM(BlueprintType)
enum class ElilToonAudioLinkStatus : uint8
{
	Stopped, WaitingForAudioDevice, WaitingForAudio, Running, DuplicateSources, InvalidSubmix, WorkerUnavailable
};

/** UE audio analysis settings; levels are absolute dBFS, without automatic gain. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAudioLinkAnalysisSettings
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(Units="dB", ClampMin="-60", ClampMax="60"))
	float GainDb = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(Units="dB", ClampMin="-120", ClampMax="0"))
	float MinimumDb = -60.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(Units="dB", ClampMin="-119", ClampMax="24"))
	float MaximumDb = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(Units="ms", ClampMin="0", ClampMax="10000"))
	float AttackMs = 20.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(Units="ms", ClampMin="0", ClampMax="10000"))
	float ReleaseMs = 150.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(ToolTip="Bass, Low Mid, High Mid, Treble lower frequencies in Hz."))
	FVector4 BandMinimumHz = FVector4(20, 250, 1000, 4000);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Analysis", meta=(ToolTip="Bass, Low Mid, High Mid, Treble upper frequencies in Hz."))
	FVector4 BandMaximumHz = FVector4(250, 1000, 4000, 20000);

	FlilToonAudioLinkAnalysisSettings Sanitized() const;
	bool operator==(const FlilToonAudioLinkAnalysisSettings& Other) const;
};

/** Place one enabled Source in a game World to drive its AudioLink materials. */
UCLASS(Blueprintable, meta=(DisplayName="lilToon AudioLink Source"))
class LILTOONRUNTIME_API AlilToonAudioLinkSource : public AActor
{
	GENERATED_BODY()
public:
	AlilToonAudioLinkSource();
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="lilToon|AudioLink")
	bool bEnabled = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="lilToon|AudioLink")
	ElilToonAudioLinkInput Input = ElilToonAudioLinkInput::Master;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="lilToon|AudioLink", meta=(EditCondition="Input == ElilToonAudioLinkInput::Submix"))
	TObjectPtr<USoundSubmix> Submix;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="lilToon|AudioLink")
	FlilToonAudioLinkAnalysisSettings Analysis;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="lilToon|AudioLink")
	ElilToonAudioLinkStatus Status = ElilToonAudioLinkStatus::Stopped;
	/** Bass, Low Mid, High Mid, Treble, in the range 0..1. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="lilToon|AudioLink")
	FVector4 BandValues = FVector4(0, 0, 0, 0);

	UFUNCTION(BlueprintCallable, Category="lilToon|AudioLink") void Start();
	UFUNCTION(BlueprintCallable, Category="lilToon|AudioLink") void Stop();
	/** A null submix selects the Master output. */
	UFUNCTION(BlueprintCallable, Category="lilToon|AudioLink") void SetSubmix(USoundSubmix* InSubmix);
	UFUNCTION(BlueprintPure, Category="lilToon|AudioLink") ElilToonAudioLinkStatus GetStatus() const { return Status; }
	UFUNCTION(BlueprintPure, Category="lilToon|AudioLink") FVector4 GetBandValues() const { return BandValues; }
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
