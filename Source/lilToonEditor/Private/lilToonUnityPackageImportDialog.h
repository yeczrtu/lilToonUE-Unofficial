#pragma once

#include "CoreMinimal.h"
#include "lilToonUnityPackageImporter.h"

namespace lilToon::Editor::UnityPackageImportDialog
{
enum class EResult : uint8
{
	Cancel,
	Import,
	/** Import, and import the files that follow in the same batch with these options without asking. */
	ImportAll
};

/**
 * Shows what a prepared package holds and where it goes, and lets the user change this
 * import's DeferredImportOptions. Blocks until the dialog closes.
 *
 * ProjectDefaults are the values of the project settings. InOutOptions gives the initial
 * values and receives the chosen ones unless the result is Cancel.
 */
EResult Show(
	const UE::lilToon::UnityPackage::FImportPreview& Preview,
	const FlilToonUnityPackageImportOptions& ProjectDefaults,
	FlilToonUnityPackageImportOptions& InOutOptions);
}
