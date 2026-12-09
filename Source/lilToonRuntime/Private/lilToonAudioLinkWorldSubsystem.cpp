#include "lilToonAudioLinkWorldSubsystem.h"
#include "lilToonAudioLinkAnalyzer.h"
#include "lilToonAudioLinkSource.h"
#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "ISubmixBufferListener.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "RHICommandList.h"
#include "Sound/SoundSubmix.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>

namespace
{
FRWLock SceneInputsLock;
TMap<const FSceneInterface*, FlilToonAudioLinkRenderInput> SceneInputs;

/** Audio callback is the sole producer; worker is the sole consumer. No audio locks or allocations. */
class FAudioLinkCapture final : public ISubmixBufferListener, public FRunnable
{
public:
	static constexpr uint32 QueueSize = 64;
	static constexpr int32 PacketFrames = 1024;
	struct FPacket
	{
		float Samples[PacketFrames * FlilToonAudioLinkAnalyzer::MaximumChannels];
		int32 Frames = 0;
		int32 Channels = 0;
		int32 Rate = 0;
		uint64 FirstFrame = 0;
		double CaptureTime = 0;
	};

	explicit FAudioLinkCapture(const FlilToonAudioLinkAnalysisSettings& Settings, USoundSubmix* InSubmix)
		: Submix(InSubmix), Analyzer(Settings), Name(TEXT("lilToonAudioLink-") + FGuid::NewGuid().ToString())
	{
		Packets.SetNum(QueueSize);
		WakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
		Thread.Reset(FRunnableThread::Create(this, *Name, 0, TPri_BelowNormal));
	}
	virtual ~FAudioLinkCapture() override
	{
		StopAndJoin();
		FPlatformProcess::ReturnSynchEventToPool(WakeEvent);
	}
	bool IsAvailable() const { return Thread.IsValid(); }
	virtual const FString& GetListenerName() const override { return Name; }
	// Keep an attached submix evaluating while silent so valid silence produces zero input.
	virtual bool IsRenderingAudio() const override { return bAccept.load(std::memory_order_relaxed); }
	virtual void Stop() override
	{
		bAccept.store(false, std::memory_order_release);
		WakeEvent->Trigger();
	}
	void StopAndJoin()
	{
		Stop();
		if (Thread) { Thread->WaitForCompletion(); Thread.Reset(); }
	}
	virtual void OnNewSubmixBuffer(const USoundSubmix*, float* Data, int32 NumSamples, int32 Channels, const int32 Rate, double) override
	{
		if (!bAccept.load(std::memory_order_acquire) || !Data || Channels < 1
			|| Channels > FlilToonAudioLinkAnalyzer::MaximumChannels || Rate < 1 || NumSamples < Channels) return;
		const int32 Frames = NumSamples / Channels;
		const double Now = FPlatformTime::Seconds();
		for (int32 Offset = 0; Offset < Frames; Offset += PacketFrames)
		{
			const int32 Count = FMath::Min(PacketFrames, Frames - Offset);
			const uint32 Write = WriteIndex.load(std::memory_order_relaxed);
			const uint32 Next = (Write + 1) % QueueSize;
			if (Next != ReadIndex.load(std::memory_order_acquire))
			{
				FPacket& Packet = Packets[Write];
				Packet.Frames = Count;
				Packet.Channels = Channels;
				Packet.Rate = Rate;
				Packet.FirstFrame = ProducedFrames;
				Packet.CaptureTime = Now;
				FMemory::Memcpy(Packet.Samples, Data + Offset * Channels, Count * Channels * sizeof(float));
				WriteIndex.store(Next, std::memory_order_release);
			}
			// Advance even on overflow: the consumer clears history after a discontinuity.
			ProducedFrames += Count;
		}
		WakeEvent->Trigger();
	}
	virtual uint32 Run() override
	{
		int32 PreviousChannels = 0;
		int32 PreviousRate = 0;
		uint64 ExpectedFrame = 0;
		double PreviousCaptureTime = 0;
		while (bAccept.load(std::memory_order_acquire))
		{
			uint32 Read = ReadIndex.load(std::memory_order_relaxed);
			if (Read == WriteIndex.load(std::memory_order_acquire)) { WakeEvent->Wait(20); continue; }
			const FPacket& Packet = Packets[Read];
			if (PreviousChannels != Packet.Channels || PreviousRate != Packet.Rate || ExpectedFrame != Packet.FirstFrame
				|| (PreviousCaptureTime > 0 && Packet.CaptureTime - PreviousCaptureTime >= 0.5))
			{
				Analyzer.Reset(Packet.Channels, Packet.Rate);
				PreviousChannels = Packet.Channels;
				PreviousRate = Packet.Rate;
				FScopeLock Lock(&ResultLock);
				LastCaptureTime = 0;
			}
			Analyzer.Process(Packet.Samples, Packet.Frames);
			ExpectedFrame = Packet.FirstFrame + Packet.Frames;
			PreviousCaptureTime = Packet.CaptureTime;
			if (Analyzer.HasCompleteWindow())
			{
				FScopeLock Lock(&ResultLock);
				if (ResultRevision != Analyzer.GetRevision())
				{
					Analyzer.GetPixels(ResultPixels);
					ResultBands = Analyzer.GetBandValues();
					ResultRevision = Analyzer.GetRevision();
				}
				LastCaptureTime = Packet.CaptureTime;
			}
			ReadIndex.store((Read + 1) % QueueSize, std::memory_order_release);
		}
		return 0;
	}
	bool ReadResult(uint64& Revision, TArray<FFloat16Color>& Pixels, FVector4& Bands, double& LastTime)
	{
		FScopeLock Lock(&ResultLock);
		LastTime = LastCaptureTime;
		Bands = ResultBands;
		if (Revision == ResultRevision) return false;
		Revision = ResultRevision;
		Pixels = ResultPixels;
		return true;
	}
private:
	// Queued listener commands retain this capture. Keep their weak submix reference
	// alive until unregister finishes, including when the source changes before GC.
	TStrongObjectPtr<USoundSubmix> Submix;
	FlilToonAudioLinkAnalyzer Analyzer;
	FString Name;
	TArray<FPacket> Packets;
	TUniquePtr<FRunnableThread> Thread;
	FEvent* WakeEvent = nullptr;
	std::atomic<bool> bAccept{true};
	std::atomic<uint32> WriteIndex{0};
	std::atomic<uint32> ReadIndex{0};
	uint64 ProducedFrames = 0;
	FCriticalSection ResultLock;
	TArray<FFloat16Color> ResultPixels;
	FVector4 ResultBands = FVector4(0, 0, 0, 0);
	uint64 ResultRevision = 0;
	double LastCaptureTime = 0;
};
}

struct FlilToonAudioLinkRuntime
{
	FAudioDeviceHandle Device;
	TWeakObjectPtr<USoundSubmix> Submix;
	TWeakObjectPtr<AlilToonAudioLinkSource> Source;
	FlilToonAudioLinkAnalysisSettings Settings;
	TSharedPtr<FAudioLinkCapture, ESPMode::ThreadSafe> Capture;
	uint64 Revision = 0;
	const FSceneInterface* Scene = nullptr;
};

UlilToonAudioLinkWorldSubsystem::UlilToonAudioLinkWorldSubsystem() = default;
// The generated vtable-helper constructor also needs the complete runtime type.
UlilToonAudioLinkWorldSubsystem::UlilToonAudioLinkWorldSubsystem(FVTableHelper& Helper)
	: Super(Helper)
{
}
UlilToonAudioLinkWorldSubsystem::~UlilToonAudioLinkWorldSubsystem() = default;

bool UlilToonAudioLinkWorldSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
	return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UlilToonAudioLinkWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Runtime = MakeUnique<FlilToonAudioLinkRuntime>();
	Runtime->Scene = GetWorld()->Scene;
}

void UlilToonAudioLinkWorldSubsystem::Deinitialize()
{
	StopCapture();
	if (Runtime)
	{
		const FSceneInterface* Scene = Runtime->Scene;
		ENQUEUE_RENDER_COMMAND(lilToonAudioLinkRemove)([Scene](FRHICommandListImmediate&)
		{
			FWriteScopeLock Lock(SceneInputsLock);
			SceneInputs.Remove(Scene);
		});
	}
	Sources.Reset();
	Runtime.Reset();
	AudioTexture = nullptr;
	Super::Deinitialize();
}

TStatId UlilToonAudioLinkWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UlilToonAudioLinkWorldSubsystem, STATGROUP_Tickables);
}

void UlilToonAudioLinkWorldSubsystem::RegisterSource(AlilToonAudioLinkSource* Source)
{
	if (Source && Source->GetWorld() == GetWorld()) Sources.AddUnique(Source);
}

void UlilToonAudioLinkWorldSubsystem::UnregisterSource(AlilToonAudioLinkSource* Source)
{
	Sources.Remove(Source);
	if (Runtime && Runtime->Source == Source) StopCapture();
	Source->Status = ElilToonAudioLinkStatus::Stopped;
	Source->BandValues = FVector4(0, 0, 0, 0);
}

void UlilToonAudioLinkWorldSubsystem::StopCapture()
{
	if (!Runtime) return;
	if (Runtime->Capture)
	{
		Runtime->Capture->StopAndJoin();
		if (Runtime->Device && Runtime->Submix.IsValid())
			Runtime->Device->UnregisterSubmixBufferListener(Runtime->Capture.ToSharedRef(), *Runtime->Submix.Get());
		Runtime->Capture.Reset();
	}
	Runtime->Device.Reset();
	Runtime->Submix.Reset();
	Runtime->Source.Reset();
	Runtime->Revision = 0;
	PublishValidity(false);
}

void UlilToonAudioLinkWorldSubsystem::PublishValidity(bool bValid)
{
	if (bHasLiveInput == bValid) return;
	bHasLiveInput = bValid;
	const FSceneInterface* Scene = Runtime->Scene;
	ENQUEUE_RENDER_COMMAND(lilToonAudioLinkValidity)([Scene, bValid](FRHICommandListImmediate&)
	{
		FWriteScopeLock Lock(SceneInputsLock);
		if (auto* Entry = SceneInputs.Find(Scene)) Entry->bValid = bValid && Entry->Texture.IsValid();
	});
}

void UlilToonAudioLinkWorldSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!Runtime) return;
	if (Runtime->Scene != GetWorld()->Scene)
	{
		const FSceneInterface* OldScene = Runtime->Scene;
		ENQUEUE_RENDER_COMMAND(lilToonAudioLinkSceneChanged)([OldScene](FRHICommandListImmediate&)
		{
			FWriteScopeLock Lock(SceneInputsLock);
			SceneInputs.Remove(OldScene);
		});
		Runtime->Scene = GetWorld()->Scene;
		Runtime->Revision = 0;
		bHasLiveInput = false;
	}
	Sources.RemoveAll([](const auto& Source) { return !Source.IsValid(); });
	AlilToonAudioLinkSource* Selected = nullptr;
	int32 EnabledCount = 0;
	for (auto& WeakSource : Sources)
	{
		auto* Source = WeakSource.Get();
		Source->BandValues = FVector4(0, 0, 0, 0);
		Source->Status = ElilToonAudioLinkStatus::Stopped;
		if (Source->bEnabled) { Selected = Source; ++EnabledCount; }
	}
	if (EnabledCount != 1)
	{
		StopCapture();
		if (EnabledCount > 1)
			for (auto& Source : Sources) if (Source->bEnabled) Source->Status = ElilToonAudioLinkStatus::DuplicateSources;
		return;
	}
	FAudioDeviceHandle Device = GetWorld()->GetAudioDevice();
	if (!Device)
	{
		StopCapture();
		Selected->Status = ElilToonAudioLinkStatus::WaitingForAudioDevice;
		return;
	}
	USoundSubmix* Submix = Selected->Input == ElilToonAudioLinkInput::Master ? &Device->GetMainSubmixObject() : Selected->Submix.Get();
	if (!IsValid(Submix) || Submix->HasAnyFlags(RF_ClassDefaultObject))
	{
		StopCapture();
		Selected->Status = ElilToonAudioLinkStatus::InvalidSubmix;
		return;
	}
	const auto Settings = Selected->Analysis.Sanitized();
	if (!Runtime->Capture || Runtime->Source != Selected || Runtime->Device.GetDeviceID() != Device.GetDeviceID()
		|| Runtime->Submix != Submix || !(Runtime->Settings == Settings))
	{
		StopCapture();
		Runtime->Device = Device;
		Runtime->Source = Selected;
		Runtime->Submix = Submix;
		Runtime->Settings = Settings;
		Runtime->Capture = MakeShared<FAudioLinkCapture, ESPMode::ThreadSafe>(Settings, Submix);
		if (!Runtime->Capture->IsAvailable())
		{
			StopCapture();
			Selected->Status = ElilToonAudioLinkStatus::WorkerUnavailable;
			return;
		}
		// The listener API retains shared ownership through queued registration/unregistration.
		// It does not change routing, effect chains, or the submix's built-in analysis settings.
		Device->RegisterSubmixBufferListener(Runtime->Capture.ToSharedRef(), *Submix);
	}
	TArray<FFloat16Color> Pixels;
	double LastCaptureTime = 0;
	const bool bNewResult = Runtime->Capture->ReadResult(Runtime->Revision, Pixels, Selected->BandValues, LastCaptureTime);
	const bool bFresh = LastCaptureTime > 0 && FPlatformTime::Seconds() - LastCaptureTime < 0.5;
	Selected->Status = bFresh ? ElilToonAudioLinkStatus::Running : ElilToonAudioLinkStatus::WaitingForAudio;
	if (!bFresh)
	{
		Selected->BandValues = FVector4(0, 0, 0, 0);
		PublishValidity(false);
		return;
	}
	if (!bNewResult) return;
	if (!AudioTexture)
	{
		AudioTexture = UTexture2D::CreateTransient(128, 64, PF_FloatRGBA, NAME_None);
		if (!AudioTexture) return;
		AudioTexture->SRGB = false;
		AudioTexture->Filter = TF_Bilinear;
		AudioTexture->AddressX = TA_Clamp;
		AudioTexture->AddressY = TA_Clamp;
		AudioTexture->NeverStream = true;
		AudioTexture->UpdateResource();
	}
	FTextureResource* Resource = AudioTexture->GetResource();
	if (!Resource) return;
	bHasLiveInput = true;
	const FSceneInterface* Scene = Runtime->Scene;
	ENQUEUE_RENDER_COMMAND(lilToonAudioLinkUpload)([Resource, Scene, Pixels = MoveTemp(Pixels)](FRHICommandListImmediate& RHICmdList)
	{
		FTextureRHIRef Texture = Resource->GetTextureRHI();
		if (!Texture.IsValid()) return;
		RHICmdList.UpdateTexture2D(Texture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 128, 64),
			128 * sizeof(FFloat16Color), reinterpret_cast<const uint8*>(Pixels.GetData()));
		FWriteScopeLock Lock(SceneInputsLock);
		if (Scene) SceneInputs.Add(Scene, {Texture, true});
	});
}

FlilToonAudioLinkRenderInput UlilToonAudioLinkWorldSubsystem::GetForScene(const FSceneInterface* Scene)
{
	if (!Scene) return {};
	FReadScopeLock Lock(SceneInputsLock);
	if (const auto* Input = SceneInputs.Find(Scene)) return *Input;
	return {};
}
