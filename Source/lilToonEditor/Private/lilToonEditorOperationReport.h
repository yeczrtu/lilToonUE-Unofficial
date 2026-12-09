#pragma once

#include "CoreMinimal.h"
#include "Logging/TokenizedMessage.h"

/** One line of an editor operation's outcome. Code is a stable PascalCase identifier. */
struct FlilToonEditorMessage
{
	EMessageSeverity::Type Severity = EMessageSeverity::Info;
	FString Code;
	FString Text;
};

/** Outcome of an editor operation on one source asset. */
struct FlilToonEditorOperationResult
{
	bool bSucceeded = false;
	TArray<FlilToonEditorMessage> Messages;
	/** Assets the operation created or rewrote. */
	TArray<UObject*> Outputs;

	void Add(EMessageSeverity::Type Severity, const FString& Code, const FString& Text)
	{
		Messages.Add({Severity, Code, Text});
	}
	void Append(const FlilToonEditorOperationResult& Other)
	{
		Messages.Append(Other.Messages);
		for (UObject* Output : Other.Outputs) { Outputs.AddUnique(Output); }
	}
};

namespace lilToon::Editor
{
/**
 * Logs every message, shows warnings and errors in one dialog, and confirms success with a
 * notification. Done is formatted with the number of sources that succeeded.
 */
void ReportOperationResults(const FText& Done, const TArray<TPair<FString, FlilToonEditorOperationResult>>& Results);
}
