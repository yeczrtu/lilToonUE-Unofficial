#pragma once

#include "CoreMinimal.h"
#include "Math/Float16Color.h"
#include "lilToonAudioLinkSource.h"

/** Pure DSP state, owned and called exclusively by the analysis worker. */
class FlilToonAudioLinkAnalyzer
{
public:
	static constexpr int32 FFTSize = 2048;
	static constexpr int32 HopSize = FFTSize / 2;
	static constexpr int32 MaximumChannels = 16;
	static constexpr int32 Width = 128;
	static constexpr int32 Height = 64;
	explicit FlilToonAudioLinkAnalyzer(const FlilToonAudioLinkAnalysisSettings& InSettings);
	void Reset(int32 InChannels, int32 InSampleRate);
	void Process(const float* Interleaved, int32 FrameCount);
	uint64 GetRevision() const { return Revision; }
	bool HasCompleteWindow() const { return Frames >= FFTSize; }
	void GetPixels(TArray<FFloat16Color>& OutPixels) const;
	FVector4 GetBandValues() const;
private:
	void AnalyzeWindow();
	void WriteHistory();
	float Normalize(float Power) const;
	float Smooth(float Current, float Target) const;
	FlilToonAudioLinkAnalysisSettings Settings;
	TArray<float> Samples;
	float Window[FFTSize];
	float Real[FFTSize];
	float Imaginary[FFTSize];
	float Power[FFTSize / 2 + 1];
	float TwiddleReal[FFTSize / 2];
	float TwiddleImaginary[FFTSize / 2];
	uint16 Reversed[FFTSize];
	float Bands[4] = {};
	float Spectrum[256] = {};
	float History[4][Width] = {};
	float WindowEnergy = 0;
	int32 Channels = 0;
	int32 SampleRate = 0;
	int32 WritePosition = 0;
	int32 HistoryPosition = 0;
	int64 Frames = 0;
	int64 NextHistory = 0;
	uint64 Revision = 0;
};
