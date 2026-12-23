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

void AddGeneratedAsset(
	FlilToonUnityPackageImportContext& Context,
	const FString& Role,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset)
{
	Context.RecordGeneratedAsset(Role, UnityGuid, UnityPath, Asset);
}

