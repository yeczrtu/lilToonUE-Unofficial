#include "UnityPackageDiagnostics.h"

#include "UObject/SoftObjectPath.h"

void AddDiagnostic(
	FlilToonUnityPackageImportContext& Context,
	ElilToonUnityPackageDiagnosticSeverity Severity,
	const FString& Code,
	const FString& Message,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset)
{
	if (!Context.Report)
	{
		return;
	}

	FlilToonUnityPackageDiagnostic& Diagnostic = Context.Report->Diagnostics.AddDefaulted_GetRef();
	Diagnostic.Severity = Severity;
	Diagnostic.Code = FName(*Code);
	Diagnostic.Message = Message;
	Diagnostic.UnityGuid = UnityGuid;
	Diagnostic.UnityPath = UnityPath;
	if (Asset)
	{
		Diagnostic.AssetPath = FSoftObjectPath(Asset);
	}
}

void AddDiagnosticWithActions(
	FlilToonUnityPackageImportContext& Context,
	ElilToonUnityPackageDiagnosticSeverity Severity,
	const FString& Code,
	const FString& Message,
	std::initializer_list<const TCHAR*> SuggestedActions,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset)
{
	const int32 PreviousCount = Context.Report ? Context.Report->Diagnostics.Num() : 0;
	AddDiagnostic(Context, Severity, Code, Message, UnityGuid, UnityPath, Asset);
	if (!Context.Report || Context.Report->Diagnostics.Num() <= PreviousCount)
	{
		return;
	}

	FlilToonUnityPackageDiagnostic& Diagnostic = Context.Report->Diagnostics.Last();
	for (const TCHAR* Action : SuggestedActions)
	{
		Diagnostic.SuggestedActions.Add(Action);
	}
}

void AddGeneratedAsset(
	FlilToonUnityPackageImportContext& Context,
	const FString& Role,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset)
{
	Context.RecordGeneratedAsset(Role, UnityGuid, UnityPath, Asset);
}

