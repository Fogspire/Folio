#pragma once

#include "Components/Widget.h"
#include "FolioDocumentPath.h"

#include "CoreMinimal.h"

#include "FolioScale.h"
#include "FolioUpdateThread.h"

#include "FolioWidget.generated.h"

class SFolioCanvas;
class UTexture;

namespace Rml
{
	class Element;
}

/** One requested binding, kept so it can be applied before the document loads and again on rebuild. */
USTRUCT()
struct FFolioViewModelBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FString ModelName;

	/** Strong: a view model handed to a widget and referenced nowhere else must not be collected. */
	UPROPERTY()
	TObjectPtr<UObject> Source;

	UPROPERTY()
	bool bPollEveryFrame = true;
};

/**
 * A document as a UMG widget, so it can sit in a game's existing widget tree.
 *
 * Folio replaces UMG for building UI; this exists for the boundary, not for building anything. A
 * game keeps whatever it already has - a HUD layout, a CommonUI stack, a menu flow - and puts a
 * document inside it, rather than porting the shell before the first screen exists.
 *
 * It also solves focus. CommonUI's action router asks its leaf-most activatable widget for a
 * GetDesiredFocusTarget() and, when it gets none it can use, focuses the game viewport instead -
 * silently taking focus off a document that had it. Returning one of these from that override hands
 * focus to the canvas properly, because UWidget::SupportsKeyboardFocus defers to the Slate widget
 * underneath and the canvas supports it:
 *
 *     UWidget* UMyScreen::GetDesiredFocusTarget() const override { return Document; }
 *
 * That is the whole integration, and it needs nothing from Folio but this class - which is why
 * Folio links no CommonUI and works the same in a project that has never heard of it.
 */
/** Raised when the player asks to go back and the document did not handle it. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FFolioBackSignature);

UCLASS(MinimalAPI, meta = (DisplayName = "Folio Document"))
class UFolioWidget : public UWidget
{
	GENERATED_BODY()

public:
	/**
	 * Document to load, relative to the project directory.
	 *
	 * A leading /folio/ resolves inside the plugin instead, which is how its own diagnostic
	 * documents are reachable from any project.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio",
		meta = (FolioSizeProperty = "DesiredSize"))
	FFolioDocumentPath DocumentPath;

	/** Reported to Slate layout. A document is laid out to whatever size it ends up with. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio", meta = (EditCondition = "!bSizeToContent"))
	FVector2D DesiredSize = FVector2D(1920.0, 1080.0);

	/**
	 * Report the document's content as the desired size, as UMG text does, instead of DesiredSize.
	 *
	 * The body is laid out shrink-to-fit, so a percentage width or height on it has nothing to resolve
	 * against. Desired Size is reported until the first layout.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio")
	bool bSizeToContent = false;

	/** In dp. While sizing to content, text wraps at this width; zero lets lines run as long as they are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio",
		meta = (EditCondition = "bSizeToContent", ClampMin = "0.0"))
	float MaxContentWidth = 0.0f;

	/**
	 * Whether the document takes input at all.
	 *
	 * Turn it off for a HUD. A HUD is a readout drawn over a game that is still being played, and it
	 * must never be a focus target: Slate restores focus to a focusable widget when the window is
	 * reactivated, so a HUD that can hold focus takes it on alt-tab and the game stops receiving input
	 * with nothing in the log to say why. Off also makes the widget hit-test invisible, so clicks
	 * reach the game rather than being swallowed by a readout that does nothing with them.
	 *
	 * A document with `<meta name="folio-interactive" content="false"/>` in its head is
	 * non-interactive whatever this says, so a HUD's markup can turn it off for every host.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio")
	bool bInteractive = true;

	/**
	 * Whether a click that lands on no element goes to the game instead of the document.
	 *
	 * For a document that is panels over a world the player still clicks into, like an inventory or an
	 * action bar. Give the document `body { pointer-events: none; }` and the panels
	 * `pointer-events: auto;`, because the body is an element and a click on it counts as a hit.
	 * A press that passes through does not take focus, and its release goes to the game as well.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio", meta = (EditCondition = "bInteractive"))
	bool bPassThroughEmptySpace = false;

	/**
	 * How much dp follows the viewport.
	 *
	 * 1 is Unreal's UI scale, so the document keeps the same fraction of the screen at every
	 * resolution - right for a menu. 0 is a constant pixel size. A HUD wants something in between:
	 * around 0.5 it grows with the window without inflating, and the corners still move.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Folio|Scale", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ScaleFollow = 1.0f;

	/** A multiplier on the result. A HUD scale slider writes this. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Folio|Scale", meta = (ClampMin = "0.1", ClampMax = "8.0"))
	float Scale = 1.0f;

	/** Bounds on the result, so a 4K window does not have to draw a HUD twice the size. Zero for no bound. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Folio|Scale", meta = (ClampMin = "0.0", ClampMax = "8.0"))
	float MinScale = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Folio|Scale", meta = (ClampMin = "0.0", ClampMax = "8.0"))
	float MaxScale = 0.0f;

	/**
	 * Samples per pixel each way. One draws straight to the screen.
	 *
	 * Two is four samples an edge, which is what a slanted or curved edge needs: a background's own
	 * antialiasing is a single pixel of coverage, and a shallow diagonal advances a pixel every six
	 * or more, so the run between two steps stays visible however exact the blend is.
	 *
	 * Text is a distance field and is drawn at the screen's own resolution either way, so a screen that
	 * is mostly text gains nothing from this.
	 *
	 * Two is the one worth paying for. Four is sixteen times the pixels and four times the memory of
	 * two, per layer, for an edge nobody sees: at 4K that is half a gigabyte of render target before
	 * the document pushes a single shadow. See docs/supersampling.md.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Folio|Scale", meta = (ClampMin = "1", ClampMax = "4"))
	int32 Supersample = 1;

	/**
	 * Where this document runs its update (style, layout and animation).
	 *
	 * Worker frees that time on the game thread, and what is drawn is then one frame behind the game. Project
	 * Default follows Update Off Game Thread in the project settings. See docs/performance_profiling.md.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Folio|Performance")
	EFolioUpdateThread UpdateThread = EFolioUpdateThread::ProjectDefault;

	/** Changes where this document runs its update, from the next frame. */
	UFUNCTION(BlueprintCallable, Category = "Folio|Performance")
	FOLIO_API void SetUpdateThread(EFolioUpdateThread InUpdateThread);

	/** Loads a different document, replacing whatever is up. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void LoadDocument(const FString& InDocumentPath);

	/**
	 * Binds a UObject's properties as a named data model, so a document can read them.
	 *
	 * This is the view model path, and it takes any UObject. A source implementing
	 * INotifyFieldValueChanged - which UMVVMViewModelBase does - updates the document as its fields
	 * change. One that does not is re-read once a frame instead, which costs work per bound field, so
	 * a view model is the better source when there is a choice.
	 *
	 * The document reads them as it would any model: <body data-model="player"> and {{ health }}.
	 *
	 * Callable at any point, including before the widget is built, which is the ordinary case in a
	 * User Widget's OnInitialized: Construct and PreConstruct run after this widget is built. A
	 * document resolves its bindings when it loads, so this is the one call that must happen first -
	 * the widget defers loading until its bindings are in, and rebuilds the document if one is
	 * already up, replacing any mock of the same name.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool BindViewModel(
		UPARAM(meta = (GetOptions = "Folio.FolioDocumentPathLibrary.GetModelOptions")) const FString& ModelName,
		UObject* Source, bool bPollEveryFrame = true);

	/**
	 * Writes one inline property on an element, by id, and marks the document dirty.
	 *
	 * For a value the game drives every frame from something a stylesheet cannot express - a spring, a
	 * signal that never settles - which is what UFolioHudMotion does through the same route. Anything
	 * that is really a state change belongs in RCSS as a class and a transition, and anything that is
	 * really data belongs in a view model; reach for this when it is neither.
	 *
	 * False if no document is up or nothing carries that id.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool SetElementProperty(const FString& ElementId, const FString& Property, const FString& Value);

	/**
	 * Gives a `<text>` element a new line, and starts it revealing.
	 *
	 * The route for prose the game owns rather than the document: a line of dialogue, a log entry, a
	 * quest description. Markup is Folio's own - `<angry>x</>`, `{tag:Place.X}`, `{delay:0.2}` - and
	 * a data binding cannot carry it, because the braces belong to the markup.
	 *
	 * The string is the game's, so it is translated as game text, through the asset it came from,
	 * rather than by a `data-loc` key on the document.
	 *
	 * False if no document is up, nothing carries that id, or what does is not a `<text>`.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool SetElementMarkup(const FString& ElementId, const FString& Markup);

	/**
	 * Sets an element's `transform` to a translation and then a scale, from numbers rather than RCSS text.
	 *
	 * For a value the game drives every frame, such as a bar's fill, where a data binding would build a string for
	 * the document to parse. A translation in percent is of the element's own size, as `translateX(50%)` is.
	 * The element is looked up by id once and remembered until the document changes.
	 *
	 * False if no document is up or nothing carries that id.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool SetElementTransform(const FString& ElementId, FVector2D ElementTranslation, FVector2D ElementScale,
		bool bTranslationInPercent = false);

	/** Completes a revealing `<text>` at once, as a player pressing skip would. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool SkipElementReveal(const FString& ElementId);

	/** Whether that `<text>` is still typing. False for anything that is not one. */
	UFUNCTION(BlueprintPure, Category = "Folio")
	FOLIO_API bool IsElementRevealing(const FString& ElementId) const;

	/** Seconds the whole line takes from the start, which is what an auto-advance timer wants. */
	UFUNCTION(BlueprintPure, Category = "Folio")
	FOLIO_API float GetElementRevealDuration(const FString& ElementId) const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FFolioTextRevealed, const FString&, ElementId);

	/**
	 * A `<text>` finished revealing, named by its id.
	 *
	 * Fires for a line that was skipped as well as one that ran to the end: what it reports is that
	 * the line is fully on screen, which is the question a caller is asking.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Folio")
	FFolioTextRevealed OnTextRevealed;

	/**
	 * Hands a texture to this document under a name it can draw.
	 *
	 *     Widget->RegisterTexture(TEXT("minimap"), CaptureTarget);
	 *     <img src="folio://minimap"/>
	 *
	 * For anything a document cannot reach as a file: a scene capture behind a minimap, a paper doll,
	 * a rendered item. It works everywhere a source does - `img`, every decorator, `mask-image`.
	 *
	 * The widget releases the names it registered when it is torn down, so a screen cleans up after
	 * itself. **Names are global**, because RmlUi caches a texture against its source string and Folio
	 * has one render manager for the application: two documents naming `portrait` share whichever
	 * texture was registered last, and the swap is logged. Prefix by screen when that could happen.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void RegisterTexture(FName Name, UTexture* Texture);

	/** Drops a name this widget registered. Called for all of them when the widget goes away. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void UnregisterTexture(FName Name);

	/** Changes DesiredSize on a widget that is already built. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void SetDesiredSize(FVector2D InDesiredSize);

	/** Changes bSizeToContent and MaxContentWidth on a widget that is already built. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void SetSizeToContent(bool bInSizeToContent, float InMaxContentWidth = 0.0f);

	/**
	 * Where an element is on screen, in viewport pixels: the same space as the Folio Marker Document's
	 * GetScreenRect and UGameplayStatics::ProjectWorldToScreen.
	 *
	 * The element's layout box from the last frame. A `transform` on it or an ancestor is not applied.
	 * False if no document is up, nothing carries that id, or the widget has not been laid out.
	 */
	UFUNCTION(BlueprintPure, Category = "Folio")
	FOLIO_API bool GetElementRect(const FString& ElementId, FVector2D& TopLeft, FVector2D& RectSize) const;

	/** Turns input on or off on a document that is already up. See bInteractive. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void SetInteractive(bool bInInteractive);

	/** Changes bPassThroughEmptySpace on a document that is already up. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void SetPassThroughEmptySpace(bool bInPassThrough);

	/** Applies the scale properties to a document that is already up. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void ApplyScale();

	/** Moves keyboard focus to the document. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void TakeFocus();

	/**
	 * Puts the focus ring on one named element.
	 *
	 * For a screen that swaps pages inside one document. Closing a page hides the element that held
	 * focus, and a hidden element is one nothing can navigate from, so the next direction press
	 * starts again from the top rather than from where the player was. Focusing whatever opened the
	 * page puts them back where they left off.
	 *
	 * Returns false if the id names nothing, or names something that cannot take focus.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool FocusElement(const FString& ElementId, bool bVisible = true);

	/**
	 * Scrolls one element to a fraction of its own range. Zero is the top, one is the bottom.
	 *
	 * For an affordance beside a scrolling box rather than in it: a fade or an arrow saying there is
	 * more, which a player should be able to press rather than only read.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API bool ScrollElement(const FString& ElementId, float Fraction);

	/**
	 * Sets a bool input on one of the document's state machines.
	 *
	 * A machine is named by the id of the element carrying `folio-machine`, or by its file's name
	 * (`door` for `machines/door.fsm`) when that element has no id. The machine steps on the next
	 * frame, exactly as it would for a bound `folio-input-*` attribute changing. See docs/state_machines.md.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio|State Machine")
	FOLIO_API bool SetMachineBool(const FString& Machine, const FString& Input, bool bValue);

	/** Sets a number input on one of the document's state machines. */
	UFUNCTION(BlueprintCallable, Category = "Folio|State Machine")
	FOLIO_API bool SetMachineNumber(const FString& Machine, const FString& Input, float Value);

	/** Sets an enum input on one of the document's state machines, by the name of the value. */
	UFUNCTION(BlueprintCallable, Category = "Folio|State Machine")
	FOLIO_API bool SetMachineEnum(const FString& Machine, const FString& Input, const FString& Value);

	/** Fires a trigger, as `folio-fire` does from markup. A state not waiting for it ignores it. */
	UFUNCTION(BlueprintCallable, Category = "Folio|State Machine")
	FOLIO_API bool FireMachineTrigger(const FString& Machine, const FString& Trigger);

	/** The state a machine is in, or empty when the document has no such machine. */
	UFUNCTION(BlueprintPure, Category = "Folio|State Machine")
	FOLIO_API FString GetMachineState(const FString& Machine) const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FFolioMachineStateChanged, const FString&, Machine, const FString&, FromState, const FString&, ToState);

	/** A state machine in the document entered a state. FromState is empty for the first state it enters. */
	UPROPERTY(BlueprintAssignable, Category = "Folio|State Machine")
	FFolioMachineStateChanged OnMachineStateChanged;

	/**
	 * Hides the document, playing every `exit-animation` in it first, then broadcasts OnDocumentHidden.
	 * With bRemoveWhenHidden the widget also removes itself from its parent once the exits end.
	 * A plain RemoveFromParent removes it at once, without exits.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void HideDocument(bool bRemoveWhenHidden = false);

	/** Shows a document hidden by HideDocument again, cancelling any exit still playing. */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void ShowDocument();

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FFolioDocumentHidden);

	/** The document finished leaving after HideDocument. */
	UPROPERTY(BlueprintAssignable, Category = "Folio")
	FFolioDocumentHidden OnDocumentHidden;

	/** A key the document had no meaning for, so a game can bind one while a screen is up. */
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FFolioUnclaimedKey, FKey, Key);

	UPROPERTY(BlueprintAssignable, Category = "Folio")
	FFolioUnclaimedKey OnUnclaimedKey;

	/**
	 * Takes a key for the game while this document holds focus.
	 *
	 * It arrives through OnUnclaimedKey and goes no further, so a player controller binding for the
	 * same key does not also fire. Without this a menu key that closes on the document and opens on
	 * the controller does both in one press.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void ClaimKey(FKey Key);

	/**
	 * Hands a claimed key back to the document.
	 *
	 * For a screen that wants a key only some of the time: a claim is absolute, so a document that
	 * navigates with the arrows while a question is up has to give them back for as long as it is.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void ReleaseKey(FKey Key);

private:
	/** Held here as well as on the canvas, because a claim usually arrives before there is one. */
	UPROPERTY()
	TArray<FKey> ClaimedKeys;

public:

	/**
	 * Escape, or the pad's back button, when nothing in the document consumed it.
	 *
	 * This is what makes an input-only screen closable: with `FInputModeUIOnly` the player controller
	 * receives nothing, so the game cannot bind those keys itself.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Folio")
	FFolioBackSignature OnBack;

	/**
	 * Holds focus against anything that reassigns it.
	 *
	 * A last resort, for a document that is not reachable through a CommonUI focus target. Prefer
	 * the GetDesiredFocusTarget override: this one wins the argument rather than avoiding it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	FOLIO_API void SetKeepFocus(bool bKeepFocus);

	/** The canvas, once built. Null before construction and after release. */
	TSharedPtr<SFolioCanvas> GetCanvas() const { return Canvas; }

	FOLIO_API virtual void SynchronizeProperties() override;
	FOLIO_API virtual void ReleaseSlateResources(bool bReleaseChildren) override;

#if WITH_EDITOR
	FOLIO_API virtual const FText GetPaletteCategory() override;
#endif

protected:
	FOLIO_API virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Applies every requested binding to the canvas. Must run before the document loads. */
	void ApplyBindings();

	/** @return The element with that id in the document that is up, or null. */
	Rml::Element* ResolveElement(const FString& ElementId) const;

	/** Elements SetElementTransform has looked up, and the document they belong to. */
	TSharedPtr<struct FFolioResolvedElements> ResolvedElements;

	void HandleTextRevealed(Rml::Element* Element);

	void HandleDocumentHidden();

	bool bRemoveWhenDocumentHidden = false;

	UPROPERTY()
	TArray<FFolioViewModelBinding> Bindings;

	/** Names this widget put in the registry, so they can be taken back out. */
	TSet<FName> OwnedTextures;

	TSharedPtr<SFolioCanvas> Canvas;

	/**
	 * Subscription to the module's reveal report, which is process-wide because the element that
	 * finished has no idea which widget is hosting it. Filtered here by owning document.
	 */
	FDelegateHandle RevealHandle;
};
