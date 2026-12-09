#include "lilToonAudioLinkSource.h"
#include "lilToonAudioLinkWorldSubsystem.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Sound/SoundSubmix.h"

FlilToonAudioLinkAnalysisSettings FlilToonAudioLinkAnalysisSettings::Sanitized() const
{
	FlilToonAudioLinkAnalysisSettings Result = *this;
	auto Safe = [](double Value, double Low, double High, double Default)
	{ return FMath::Clamp(FMath::IsFinite(Value) ? Value : Default, Low, High); };
	Result.GainDb = Safe(GainDb, -60, 60, 0);
	Result.MinimumDb = Safe(MinimumDb, -120, 0, -60);
	Result.MaximumDb = Safe(MaximumDb, Result.MinimumDb + 1, 24, 0);
	Result.AttackMs = Safe(AttackMs, 0, 10000, 20);
	Result.ReleaseMs = Safe(ReleaseMs, 0, 10000, 150);
	const FlilToonAudioLinkAnalysisSettings Defaults;
	for (int32 Band = 0; Band < 4; ++Band)
	{
		Result.BandMinimumHz[Band] = Safe(BandMinimumHz[Band], 0, 19999, Defaults.BandMinimumHz[Band]);
		Result.BandMaximumHz[Band] = Safe(BandMaximumHz[Band], Result.BandMinimumHz[Band] + 1, 20000, Defaults.BandMaximumHz[Band]);
	}
	return Result;
}

bool FlilToonAudioLinkAnalysisSettings::operator==(const FlilToonAudioLinkAnalysisSettings& Other) const
{
	return GainDb == Other.GainDb && MinimumDb == Other.MinimumDb && MaximumDb == Other.MaximumDb
		&& AttackMs == Other.AttackMs && ReleaseMs == Other.ReleaseMs
		&& BandMinimumHz == Other.BandMinimumHz && BandMaximumHz == Other.BandMaximumHz;
}

AlilToonAudioLinkSource::AlilToonAudioLinkSource()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AlilToonAudioLinkSource::BeginPlay()
{
	Super::BeginPlay();
	if (auto* System = GetWorld()->GetSubsystem<UlilToonAudioLinkWorldSubsystem>()) System->RegisterSource(this);
}

void AlilToonAudioLinkSource::EndPlay(const EEndPlayReason::Type Reason)
{
	if (auto* System = GetWorld()->GetSubsystem<UlilToonAudioLinkWorldSubsystem>()) System->UnregisterSource(this);
	Super::EndPlay(Reason);
}

void AlilToonAudioLinkSource::Start() { bEnabled = true; }
void AlilToonAudioLinkSource::Stop() { bEnabled = false; }
void AlilToonAudioLinkSource::SetSubmix(USoundSubmix* InSubmix)
{
	Submix = InSubmix;
	Input = InSubmix ? ElilToonAudioLinkInput::Submix : ElilToonAudioLinkInput::Master;
}
