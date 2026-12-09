#include "lilToonEditorOperationReport.h"

#include "Framework/Notifications/NotificationManager.h"
#include "lilToonMaterialEditorLayout.h"
#include "Misc/App.h"
#include "Misc/MessageDialog.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonEditorOperation, Log, All);

namespace lilToon::Editor
{
void ReportOperationResults(const FText& Done, const TArray<TPair<FString, FlilToonEditorOperationResult>>& Results)
{
	using MaterialEditorLayout::Localize;
	TArray<FString> Problems;
	int32 Succeeded = 0;
	for (const TPair<FString, FlilToonEditorOperationResult>& Pair : Results)
	{
		Succeeded += Pair.Value.bSucceeded ? 1 : 0;
		for (const FlilToonEditorMessage& Message : Pair.Value.Messages)
		{
			const FString Line = FString::Printf(TEXT("%s: [%s] %s"), *Pair.Key, *Message.Code, *Message.Text);
			if (Message.Severity == EMessageSeverity::Info) { UE_LOG(LoglilToonEditorOperation, Display, TEXT("%s"), *Line); continue; }
			UE_LOG(LoglilToonEditorOperation, Warning, TEXT("%s"), *Line);
			Problems.Add(Line);
		}
	}
	if (!Problems.IsEmpty() && !FApp::IsUnattended())
	{
		// A dialog taller than the screen cannot be closed; the log keeps every line.
		constexpr int32 MaxLines = 40;
		const int32 Count = Problems.Num();
		if (Count > MaxLines)
		{
			Problems.SetNum(MaxLines);
			Problems.Add(FString::Printf(TEXT("... (+%d, see the Output Log)"), Count - MaxLines));
		}
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(
			Localize(TEXT("{0} of {1} asset(s) succeeded. Warnings and errors:\n\n{2}"), TEXT("{1} 件中 {0} 件が成功しました。警告とエラー:\n\n{2}")),
			FText::AsNumber(Succeeded), FText::AsNumber(Results.Num()), FText::FromString(FString::Join(Problems, TEXT("\n")))));
	}
	if (Succeeded > 0)
	{
		FNotificationInfo Info(FText::Format(Done, FText::AsNumber(Succeeded)));
		Info.ExpireDuration = 5.f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
}
}
