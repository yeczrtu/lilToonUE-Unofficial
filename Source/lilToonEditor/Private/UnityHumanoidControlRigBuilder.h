#pragma once

#include "UnityPackageImportContext.h"

/** Factory-scoped task.save policy. Returns the previous value for scope-exit restoration. */
bool SetUnityHumanoidControlRigEarlySaveEnabled(bool bEnabled);

/** Unsupported humanoids are diagnosed and skipped. Creation errors/cancellation roll back the import. */
bool CreateUnityHumanoidControlRigAssets(
	FlilToonUnityPackageImportContext& Context, FlilToonImportProgress EnterProgress, bool bFinishProgress = true);
