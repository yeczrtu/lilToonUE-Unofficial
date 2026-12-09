#include "lilToonAudioLinkAnalyzer.h"

FlilToonAudioLinkAnalyzer::FlilToonAudioLinkAnalyzer(const FlilToonAudioLinkAnalysisSettings& InSettings)
	: Settings(InSettings.Sanitized())
{
	Samples.SetNumZeroed(MaximumChannels * FFTSize);
	for (int32 Index = 0; Index < FFTSize; ++Index)
	{
		Window[Index] = 0.5f - 0.5f * FMath::Cos(2.0f * PI * Index / (FFTSize - 1));
		WindowEnergy += Window[Index] * Window[Index];
		uint16 Value = Index;
		uint16 Result = 0;
		for (int32 Bit = 0; Bit < 11; ++Bit) { Result = (Result << 1) | (Value & 1); Value >>= 1; }
		Reversed[Index] = Result;
	}
	for (int32 Index = 0; Index < FFTSize / 2; ++Index)
	{
		TwiddleReal[Index] = FMath::Cos(-2.0f * PI * Index / FFTSize);
		TwiddleImaginary[Index] = FMath::Sin(-2.0f * PI * Index / FFTSize);
	}
}

void FlilToonAudioLinkAnalyzer::Reset(int32 InChannels, int32 InSampleRate)
{
	Channels = InChannels;
	SampleRate = InSampleRate;
	WritePosition = HistoryPosition = 0;
	Frames = 0;
	NextHistory = 1;
	FMemory::Memzero(Samples.GetData(), Samples.Num() * sizeof(float));
	FMemory::Memzero(Bands);
	FMemory::Memzero(Spectrum);
	FMemory::Memzero(History);
	++Revision;
}

void FlilToonAudioLinkAnalyzer::Process(const float* Interleaved, int32 FrameCount)
{
	if (Channels < 1 || Channels > MaximumChannels || SampleRate < 1) return;
	for (int32 Frame = 0; Frame < FrameCount; ++Frame)
	{
		for (int32 Channel = 0; Channel < Channels; ++Channel)
		{
			const float Value = Interleaved[Frame * Channels + Channel];
			Samples[Channel * FFTSize + WritePosition] = FMath::IsFinite(Value) ? FMath::Clamp(Value, -1.e6f, 1.e6f) : 0.0f;
		}
		WritePosition = (WritePosition + 1) % FFTSize;
		++Frames;
		if (Frames >= FFTSize && (Frames - FFTSize) % HopSize == 0) AnalyzeWindow();
		// A rational sample counter keeps history at 60 Hz for every audio sample rate.
		if (Frames * 60 >= NextHistory * SampleRate)
		{
			WriteHistory();
			++NextHistory;
		}
	}
}

float FlilToonAudioLinkAnalyzer::Normalize(float Value) const
{
	const float Db = 10.0f * FMath::LogX(10.0f, FMath::Max(Value, 1.e-20f)) + Settings.GainDb;
	return FMath::Clamp((Db - Settings.MinimumDb) / (Settings.MaximumDb - Settings.MinimumDb), 0.0f, 1.0f);
}

float FlilToonAudioLinkAnalyzer::Smooth(float Current, float Target) const
{
	const float Ms = Target > Current ? Settings.AttackMs : Settings.ReleaseMs;
	const float Decay = Ms > 0.0f ? FMath::Exp(-1000.0f * HopSize / (SampleRate * Ms)) : 0.0f;
	return Target + (Current - Target) * Decay;
}

void FlilToonAudioLinkAnalyzer::AnalyzeWindow()
{
	FMemory::Memzero(Power);
	for (int32 Channel = 0; Channel < Channels; ++Channel)
	{
		for (int32 Index = 0; Index < FFTSize; ++Index)
		{
			Real[Reversed[Index]] = Samples[Channel * FFTSize + (WritePosition + Index) % FFTSize] * Window[Index];
			Imaginary[Reversed[Index]] = 0;
		}
		for (int32 Size = 2; Size <= FFTSize; Size *= 2)
		{
			const int32 Half = Size / 2;
			const int32 Step = FFTSize / Size;
			for (int32 Start = 0; Start < FFTSize; Start += Size)
			{
				for (int32 Index = 0; Index < Half; ++Index)
				{
					const int32 A = Start + Index;
					const int32 B = A + Half;
					const float R = TwiddleReal[Index * Step] * Real[B] - TwiddleImaginary[Index * Step] * Imaginary[B];
					const float I = TwiddleReal[Index * Step] * Imaginary[B] + TwiddleImaginary[Index * Step] * Real[B];
					Real[B] = Real[A] - R;
					Imaginary[B] = Imaginary[A] - I;
					Real[A] += R;
					Imaginary[A] += I;
				}
			}
		}
		for (int32 Bin = 0; Bin <= FFTSize / 2; ++Bin)
		{
			// One-sided, window-energy-corrected mean square; sum channel powers,
			// never waveforms, so opposite-phase stereo cannot cancel.
			const float Scale = (Bin == 0 || Bin == FFTSize / 2) ? 1.0f : 2.0f;
			Power[Bin] += Scale * (Real[Bin] * Real[Bin] + Imaginary[Bin] * Imaginary[Bin]) / (FFTSize * WindowEnergy * Channels);
		}
	}
	for (int32 Band = 0; Band < 4; ++Band)
	{
		float Energy = 0;
		for (int32 Bin = 0; Bin <= FFTSize / 2; ++Bin)
		{
			const float Hz = static_cast<float>(Bin * SampleRate) / FFTSize;
			if (Hz >= Settings.BandMinimumHz[Band] && Hz < Settings.BandMaximumHz[Band]) Energy += Power[Bin];
		}
		Bands[Band] = Smooth(Bands[Band], Normalize(Energy));
	}
	for (int32 Point = 0; Point < 256; ++Point)
	{
		const float Hz = 20.0f * FMath::Pow(1000.0f, Point / 255.0f);
		const float Bin = Hz * FFTSize / SampleRate;
		float Energy = 0;
		if (Bin <= FFTSize / 2)
		{
			const int32 Lower = FMath::FloorToInt(Bin);
			Energy = FMath::Lerp(Power[Lower], Power[FMath::Min(Lower + 1, FFTSize / 2)], Bin - Lower);
		}
		Spectrum[Point] = Smooth(Spectrum[Point], Normalize(Energy));
	}
}

void FlilToonAudioLinkAnalyzer::WriteHistory()
{
	HistoryPosition = (HistoryPosition + Width - 1) % Width;
	for (int32 Band = 0; Band < 4; ++Band) History[Band][HistoryPosition] = Bands[Band];
	++Revision;
}

FVector4 FlilToonAudioLinkAnalyzer::GetBandValues() const { return FVector4(Bands[0], Bands[1], Bands[2], Bands[3]); }

void FlilToonAudioLinkAnalyzer::GetPixels(TArray<FFloat16Color>& OutPixels) const
{
	OutPixels.SetNumZeroed(Width * Height);
	FMemory::Memzero(OutPixels.GetData(), OutPixels.Num() * sizeof(FFloat16Color));
	for (int32 Band = 0; Band < 4; ++Band)
		for (int32 X = 0; X < Width; ++X) OutPixels[Band * Width + X].R = History[Band][(HistoryPosition + X) % Width];
	for (int32 Point = 0; Point < 256; ++Point) OutPixels[4 * Width + Point].B = Spectrum[Point];
}
