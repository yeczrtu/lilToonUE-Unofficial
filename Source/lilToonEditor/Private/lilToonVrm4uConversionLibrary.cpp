#include "lilToonVrm4uConversionLibrary.h"

#include "lilToonVrm4uConversionOperations.h"

namespace
{
namespace Vrm4u = lilToon::Vrm4u;

Vrm4u::FConversionOptions ToVrm4uConversionOptions(const FlilToonVrm4uConversionSettings& Settings)
{
	Vrm4u::FConversionOptions Options;
	Options.Target = static_cast<Vrm4u::ETarget>(Settings.MaterialType);
	Options.bReplaceMeshSlots = Settings.bReplaceMeshSlots;
	Options.bCreatePreviewBlueprint = Settings.bCreatePreviewBlueprint;
	Options.bOverwriteEditedOutputs = Settings.bOverwriteEditedOutputs;
	return Options;
}

FlilToonVrm4uConversionReport RunVrm4uConversion(UObject* Source, Vrm4u::EDirection Direction, const FlilToonVrm4uConversionSettings& Settings)
{
	FlilToonVrm4uConversionReport Report;
	if (!Source)
	{
		Report.Messages.Add(TEXT("[Error] Vrm4uNoSource: No asset was given."));
		return Report;
	}
	const FlilToonEditorOperationResult Result = Vrm4u::Convert(*Source, Direction, ToVrm4uConversionOptions(Settings));
	Report.bSucceeded = Result.bSucceeded;
	for (const FlilToonEditorMessage& Message : Result.Messages)
	{
		const TCHAR* Severity = Message.Severity == EMessageSeverity::Error ? TEXT("Error") : Message.Severity == EMessageSeverity::Warning ? TEXT("Warning") : TEXT("Info");
		Report.Messages.Add(FString::Printf(TEXT("[%s] %s: %s"), Severity, *Message.Code, *Message.Text));
	}
	for (UObject* Output : Result.Outputs) { Report.Outputs.Add(Output); }
	return Report;
}
}

static_assert(static_cast<uint8>(ElilToonVrm4uMaterialType::SubsurfaceProfile) == static_cast<uint8>(Vrm4u::ETarget::SubsurfaceProfile));

bool UlilToonVrm4uConversionLibrary::IsVrm4uAvailable()
{
	return Vrm4u::IsAvailable();
}

FString UlilToonVrm4uConversionLibrary::GetVrm4uUnavailableReason()
{
	FString Reason;
	Vrm4u::IsAvailable(&Reason);
	return Reason;
}

FlilToonVrm4uConversionReport UlilToonVrm4uConversionLibrary::ConvertVrm4uTolilToon(UObject* Source, const FlilToonVrm4uConversionSettings& Settings)
{
	return RunVrm4uConversion(Source, Vrm4u::EDirection::Vrm4uTolilToon, Settings);
}

FlilToonVrm4uConversionReport UlilToonVrm4uConversionLibrary::ConvertlilToonToVrm4u(UObject* Source, const FlilToonVrm4uConversionSettings& Settings)
{
	return RunVrm4uConversion(Source, Vrm4u::EDirection::lilToonToVrm4u, Settings);
}

TArray<FString> UlilToonVrm4uConversionLibrary::FindEditedConversionOutputs(UObject* Source, bool bTolilToon, const FlilToonVrm4uConversionSettings& Settings)
{
	if (!Source) { return {}; }
	UObject* Sources[] = {Source};
	return Vrm4u::FindEditedOutputs(Sources, bTolilToon ? Vrm4u::EDirection::Vrm4uTolilToon : Vrm4u::EDirection::lilToonToVrm4u, ToVrm4uConversionOptions(Settings));
}
