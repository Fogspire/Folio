#pragma once

#include "FolioCore/FolioBehaviours.h"
#include "FolioCore/FolioMachine.h"
#include "FolioInputState.h"
#include "FolioRawInput.h"

#include "CoreMinimal.h"

#include <atomic>

namespace Rml
{
	class Context;
	class ElementDocument;
}

/**
 * One RmlUi context and the document in it, with everything that is true of a document wherever it is
 * drawn: loading, reloading, data models, localisation, and deciding whether it needs updating at all.
 *
 * Extracted because a world-space document needs all of it and none of Slate. Duplicating it would
 * have meant two copies of the invalidation logic in particular, and the failure mode there is a
 * frozen document - the kind of bug that is quiet in one copy and loud in neither.
 *
 * What stays with the host that owns this: input, geometry, and how the thing reaches a screen.
 */
class FOLIO_API FFolioDocumentHost
{
public:
	// Both out of line, for the members this header only forward declares. The destructor is the
	// obvious one; the constructor matters just as much, because it has to be able to unwind
	// already-built members and so needs them complete wherever it is instantiated. Leaving it
	// implicit compiles only while every including translation unit happens to be unity-built
	// alongside FolioDocumentHost.cpp, and breaks when adding a file elsewhere reshuffles the blobs.
	FFolioDocumentHost();
	~FFolioDocumentHost();

	/**
	 * Creates the context. Names are unique per process, so the label is only for diagnostics.
	 *
	 * A context needs a size before it lays anything out, so one is given up front rather than waiting
	 * for the first frame.
	 */
	bool Create(const TCHAR* Label, FIntPoint Size);
	void Destroy();

	bool IsValid() const { return Context != nullptr; }

	Rml::Context* GetContext() const { return Context; }
	Rml::ElementDocument* GetDocument() const { return Document; }

	/** Where the document came from, which is also what its gather namespace derives from. */
	const FString& GetDocumentPath() const { return DocumentPath; }

	/** Resizes the context. Marks dirty only when the size actually moved. */
	void SetSize(FIntPoint Size);

	/**
	 * Lays the body out at the size of its content: shrink-to-fit width, up to the context's, and auto
	 * height. Done with inline `position: absolute; width: auto; height: auto` on the body, so the
	 * context only has to be large enough to measure in. Read the result with GetContentSize.
	 */
	void SetSizeToContent(bool bInSizeToContent);
	bool IsSizingToContent() const { return bSizeToContent; }

	/** The body's margin box from the last update, in context units. Zero until sizing to content has laid out. */
	FVector2f GetContentSize() const { return ContentSize; }
	FIntPoint GetSize() const { return Size; }

	/**
	 * The component this host draws for, named in any error about its document.
	 *
	 * A path that resolves to nothing is only actionable if you know where it was written, and during a
	 * cook there is no level open to go looking in. Null for a host with no component behind it, such as
	 * a canvas put up from code, where the caller is on the stack anyway.
	 */
	void SetReferencer(const UObject* Referencer);

	/** Replaces the document. An empty path unloads without loading anything. */
	void LoadDocument(const FString& RelativePath);

	/** Rebuilds from disk, putting focus and scroll back. What a markup change needs. */
	void ReloadDocument();

	/** Re-reads stylesheets, leaving the DOM, focus, scroll and data models alone. */
	void ReloadStyleSheets();

	bool BindObjectModel(const FString& ModelName, UObject* Source, bool bPollEveryFrame);
	bool HasObjectModel(const FString& ModelName) const;

	/**
	 * Turns a theme on or off across every context, and remembers it for contexts made later.
	 *
	 * A theme in RmlUi is per-context and matched by `@media (theme: name)`, which is the only way a
	 * stylesheet can carry two looks at once: RCSS has no custom properties, so a theme cannot be a
	 * swapped value. A game sets one and every document answers, including documents not loaded yet.
	 * Setting a theme to the state it is already in does nothing.
	 */
	static void SetTheme(FName Theme, bool bActive);
	static bool IsThemeActive(FName Theme);
	static const TSet<FName>& GetActiveThemes();

	/**
	 * Every document alive right now, in the order they were created.
	 *
	 * What anything that has to reach all of them walks: a theme switch, and the screen reader's
	 * review cursor, which is the one thing that has to see a document in the world as well as one on
	 * a Slate widget.
	 */
	static const TArray<FFolioDocumentHost*>& GetLiveHosts();

	/** The host whose context this is, or null. How an element reaches the document it sits in. */
	static FFolioDocumentHost* FindHost(const Rml::Context* InContext);

	/** True while a text field has focus, so letters are text rather than directions. */
	bool IsTakingText() const;

	/**
	 * Says the document changed. The reason is what folio.Invalidation.Trace prints.
	 *
	 * Safe from any thread and takes no lock, so it never waits on a worker update. A mark made while one
	 * runs is kept for the next.
	 */
	void MarkDirty(const TCHAR* Reason);

	/**
	 * Updates the document if anything needs it, and returns whether it did.
	 *
	 * `DpRatio` is what `dp` units resolve against. `RenderScale` is how many document units one
	 * rendered pixel is, which the background antialiasing works in.
	 *
	 * A false return means the frame was skipped because nothing had changed and RmlUi had asked not
	 * to be disturbed yet - so a caller that caches its output can keep the cache.
	 */
	bool Update(float DeltaSeconds, float DpRatio, float RenderScale);

	/**
	 * Asks for Update to run on the worker before Slate next ticks. See Folio::Async.
	 *
	 * Deltas from frames the worker has not run yet add up, so a skipped frame still counts down
	 * RmlUi's requested delay.
	 */
	void RequestUpdate(float DeltaSeconds, float DpRatio, float RenderScale);

	/** Runs the requested update, if there is one. Called by the worker with Folio::RmlLock held. */
	void RunRequestedUpdate();

	/** Whether a requested update has run and changed the document since the last call. */
	bool TakeRequestedUpdate();

	/**
	 * Whether the document has been laid out at least once.
	 *
	 * A document that has loaded but never updated has no computed styles, and RmlUi's defaults are
	 * not the author's: a body with no background rule yet is opaque white. Painting one is a white
	 * frame every time a screen opens, which reads as a flash and is really the document being shown
	 * before it has been dressed.
	 */
	bool IsLaidOut() const { return bLaidOut; }

	/**
	 * Counts the updates that ran. A paint recorded at one revision is the picture until the next, which is
	 * what lets an unchanged document hand its last paint to Slate again instead of drawing it.
	 */
	uint64 GetRenderRevision() const { return RenderRevision.load(std::memory_order_acquire); }

	/** Polled sources are read here even when the update is skipped, so one still reports a change. */
	void TickDataModels();

	/**
	 * Called before the current document closes, while it is still alive.
	 *
	 * Anything holding a pointer into the document has to let go here rather than on the next load: by
	 * then the elements are freed, and removing a listener from one is a use-after-free rather than a
	 * no-op.
	 */
	TFunction<void()> OnDocumentClosing;

	/** Called after a document loads, for whatever the owner attaches to it. */
	TFunction<void(Rml::ElementDocument*)> OnDocumentLoaded;

	/** Called when the document is marked dirty, so an owner can invalidate its own cached output. */
	TFunction<void()> OnDirty;

	/**
	 * Sets an input on one of the document's state machines, named by its element's id (or the machine
	 * file's name when the element has none). The value is text, as a `folio-input-*` attribute is:
	 * `true`, `0.5`, or an enum's value. False when there is no such machine or input.
	 */
	bool SetMachineInput(const FString& Machine, const FString& Input, const FString& Value);

	/** Fires a trigger on one of the document's state machines. Taken on the next update. */
	bool FireMachineTrigger(const FString& Machine, const FString& Trigger);

	/** The state a machine is in, or empty when the document has no such machine. */
	FString GetMachineState(const FString& Machine) const;

	/** Re-reads every machine's definition, keeping the state each one is in. What a changed `.fsm` needs. */
	void ReloadMachines();

	/**
	 * Hides the document, playing every `exit-animation` in it first. OnDocumentHidden runs once the last
	 * one ends, or on the next update when there are none or reduced motion is on.
	 */
	void HideDocument();

	/** Shows a hidden document again. Cancels any exit still playing. */
	void ShowDocument();

	/** Called on the update that finds a document hidden by HideDocument has finished leaving. */
	TFunction<void()> OnDocumentHidden;

	/** Called after a machine changes state: its name, the state it left and the state it entered. */
	TFunction<void(const FString& Machine, const FString& From, const FString& To)> OnMachineStateChanged;

	FFolioMachines& GetMachines() { return Machines; }

	FFolioInputModel& GetInputModel() { return InputModel; }

	/** Hands input to elements that take it raw, such as `<web>`. Every host's input path consults it. */
	Folio::FRawInputRouter& GetRawInput() { return RawInput; }

private:
	/** Mounts UI/mock/<model>.json for each model the document declares, so bindings resolve. */
	void MountDataModel(const FString& RelativePath);

	/** Writes the accessibility text scale onto the document root, where every `rem` resolves against it. */
	void ApplyTextScale(float DpRatio);

	Rml::Context* Context = nullptr;
	Rml::ElementDocument* Document = nullptr;

	std::atomic<uint64> RenderRevision{ 0 };
	FString DocumentPath;
	TWeakObjectPtr<const UObject> Referencer;
	FIntPoint Size = FIntPoint(1920, 1080);

	FFolioInputModel InputModel;

	Folio::FRawInputRouter RawInput;

	/** Dragging, dropping and closing, which every document gets whatever hosts it. */
	FFolioBehaviours Behaviours;

	bool bHidingDocument = false;

	/** The document's state machines, stepped after each context update. */
	FFolioMachines Machines;

	/** Rebuilt with the context: a model cannot be added once a document is loaded. */
	TMap<FString, TUniquePtr<class FFolioDataModel>> DataModels;

	/** Bound UObject sources. Held here because a data model belongs to its context. */
	TArray<TUniquePtr<class FFolioObjectModel>> ObjectModels;

	/**
	 * Seconds until RmlUi says it must be updated again, from `Context::GetNextUpdateDelay()`.
	 *
	 * Infinity means nothing changes without input; zero means something is animating. Upstream
	 * requests it for a running transition, a blinking caret, a held scroll arrow and a smooth
	 * scroll, so those are not ours to track.
	 */
	double NextUpdateIn = 0.0;

	/**
	 * The document is dirty while these differ. A count rather than a flag, so a mark made on another
	 * thread during an update is not cleared by that update finishing.
	 */
	std::atomic<uint32> DirtySerial{1};
	uint32 CleanSerial = 0;

	bool IsDirty() const { return DirtySerial.load() != CleanSerial; }

	bool bUpdateRequested = false;
	bool bRequestedUpdateRan = false;
	float RequestedDelta = 0.0f;
	float RequestedDpRatio = 1.0f;
	float RequestedRenderScale = 1.0f;

	/**
	 * The root font size the document's own stylesheet asked for, in dp, or zero before it is known.
	 *
	 * Captured rather than assumed, because the text scale multiplies what the author wrote and every
	 * theme writes something different. Cleared with the document.
	 */
	float BaseFontSizeDp = 0.0f;

	/** Which revision of the presentation settings this document is showing. */
	uint32 PresentationRevision = 0;

	/** Set once the document has been through a context update, so it has computed styles. */
	bool bLaidOut = false;

	/** The dp ratio the last update laid out with, so a scale change alone still forces a layout. */
	float AppliedDpRatio = 0.0f;
	std::atomic<const TCHAR*> DirtyReason{TEXT("first frame")};

	bool bSizeToContent = false;
	FVector2f ContentSize = FVector2f::ZeroVector;

	/** The document carrying the size-to-content style, so a newly loaded one gets it too. */
	Rml::ElementDocument* SizedDocument = nullptr;

	void ApplySizeToContentStyle();
};
