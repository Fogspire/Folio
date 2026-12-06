#pragma once

#include "CoreMinimal.h"

#include "FolioUpdateThread.generated.h"

/** Where a document drawn on Slate runs its update (style, layout and animation). */
UENUM(BlueprintType)
enum class EFolioUpdateThread : uint8
{
	/** Whatever Update Off Game Thread in the project settings says. */
	ProjectDefault,

	/** On the game thread, in the same frame it is drawn. */
	GameThread,

	/** On a worker while the world ticks, so what is drawn is one frame behind the game. */
	Worker,
};
