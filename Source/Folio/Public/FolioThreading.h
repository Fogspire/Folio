#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"

namespace Folio
{
	/**
	 * The lock every call into RmlUi takes.
	 *
	 * RmlUi keeps process-wide state (fonts, style sheet caches, the render interface's per-frame state)
	 * and none of it is thread-safe. A document is only ever drawn off the game thread through
	 * SFolioMirror, and the mirror holds this for its whole tick and paint, so the game thread creating or
	 * destroying documents meanwhile waits for one frame rather than racing it. Recursive.
	 */
	FOLIO_API FCriticalSection& RmlLock();
}

/** Takes Folio::RmlLock for the rest of the scope. */
#define FOLIO_RML_SCOPE() FScopeLock FolioRmlScope(&Folio::RmlLock())
