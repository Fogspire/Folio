#pragma once

#include "CoreMinimal.h"

#include "FolioUpdateThread.h"

/**
 * Updating documents on a worker thread, a frame behind.
 *
 * Opt-in, per document or from the project setting, and `folio.UpdateOffGameThread` overrides both. A
 * document drawn on Slate then asks for its update during its widget tick, and the update (style,
 * layout, animation) runs on a worker while the world ticks the next frame. Slate waits for it before
 * ticking widgets, and the document is drawn on the game thread as before. What the player sees is one
 * frame older than the game state.
 *
 * Marker and world-space documents update on the worker when their own Update Thread asks, and only then.
 * A world-space document asks after the world's actors tick, so its update runs during the next world tick.
 */
namespace Folio::Async
{
	/** Whether a document with this choice updates on the worker this frame. Game thread. */
	bool UsesWorker(EFolioUpdateThread Choice);

	/** Says a document asked for a worker update, so the next Kick starts one. Game thread. */
	void NoteRequest();

	/** Hooks Slate's frame. Called once RmlUi is up. */
	void Startup();
	void Shutdown();

	/** Starts the worker on every document that asked for an update. Game thread, before the world ticks. */
	void Kick();

	/** Waits for the worker, if it is running. Game thread. */
	void Wait();

	/**
	 * Runs Fn on the game thread: at once when called there, otherwise after the worker finishes and
	 * before Slate ticks. For game callbacks an update can raise, such as a data event or a sound.
	 */
	void RunOnGameThread(TFunction<void()> Fn);

	/**
	 * Broadcast on the game thread after the worker has finished and before Slate ticks. Where a document
	 * outside a widget, a marker, reads its data and asks for its next update, while nothing else can be
	 * touching RmlUi.
	 */
	FSimpleMulticastDelegate& OnFinished();
}
