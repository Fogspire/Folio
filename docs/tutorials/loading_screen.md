# A loading screen that keeps moving

Keep a Folio loading screen animating while a map loads, instead of freezing on its first frame or on the screen you left.

<!-- Clip wanted: a loading screen animating through a map load in a packaged build. -->

Opening a level blocks the game thread until the map is loaded, which can take tens of seconds. Slate draws on the game thread, so the screen does not change in that time. Unreal's movie player can draw a widget from a thread of its own while the game thread is blocked. `SFolioMirror` is a widget it can draw. It shows the document of a canvas that is already on screen, and the loading screen carries on from the frame it was on.

**This does not work in Play In Editor.** The movie player is switched off in the editor, so in PIE the loading screen stops moving for the length of the load. Test it with **Standalone Game** from the Play button's menu, or in a packaged build.

---

## 1. Animate the document in RCSS

While the mirror is drawing, the game thread is blocked and cannot change the document. RCSS animations and transitions run as normal, and input and focus do nothing. Put the motion in the stylesheet:

```css
@keyframes spin { from { transform: rotate(0deg); } to { transform: rotate(360deg); } }
.wheel { animation: 1.2s linear-in-out infinite spin; }
```

## 2. Put the document up before the level opens

Show the document in a `UFolioWidget` before you call `OpenLevel`. The mirror needs the widget's canvas, which exists once the widget has been built. A widget added to the viewport is built when it is added.

If you use the CommonLoadingScreen plugin, set its **Loading Screen Widget** to a widget that holds the `UFolioWidget`. It puts the widget up when the map load starts, before the movie player asks for a loading screen.

## 3. Give the movie player a mirror of the canvas

The movie player asks for a loading screen through `OnPrepareLoadingScreen` when a map load starts and it has none set up. Set up an `SFolioMirror` of the loading screen's canvas there. A game instance subsystem is a good place for this. Add `MoviePlayer` to your module's dependencies, then:

```cpp
#include "FolioWidget.h"
#include "MoviePlayer.h"
#include "SFolioMirror.h"

void UMyLoadingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (IsMoviePlayerEnabled())
	{
		PrepareHandle = GetMoviePlayer()->OnPrepareLoadingScreen().AddUObject(this, &ThisClass::PrepareLoadingScreen);
	}
}

void UMyLoadingSubsystem::Deinitialize()
{
	if (IsMoviePlayerEnabled())
	{
		GetMoviePlayer()->OnPrepareLoadingScreen().Remove(PrepareHandle);
	}
	Super::Deinitialize();
}

void UMyLoadingSubsystem::PrepareLoadingScreen()
{
	// LoadingWidget is the UFolioWidget showing the loading document.
	if (!LoadingWidget || !LoadingWidget->GetCanvas().IsValid())
	{
		return;
	}

	FLoadingScreenAttributes Attributes;
	Attributes.WidgetLoadingScreen = SNew(SFolioMirror).Source(LoadingWidget->GetCanvas());
	Attributes.bAutoCompleteWhenLoadingCompletes = true;
	GetMoviePlayer()->SetupLoadingScreen(Attributes);
}
```

The mirror fills the window. If the `UFolioWidget` sits inside a scale box or a fixed-size box on the viewport, wrap the mirror in the same Slate widgets. The document then lays out at the same size in both and does not jump when the movie player hands the screen back.

When the map has loaded, the movie player drops the mirror and the original widget carries on drawing on the viewport.

## 4. Feed it data during the load (optional)

Bound data models are read on the game thread, so by default they show the values they had when the load started. To change one during the load, for example with levels from the music that is still playing, fill it from the mirror's own thread:

```cpp
SNew(SFolioMirror)
	.Source(LoadingWidget->GetCanvas())
	.TickDataModels(true)
	.OnTick(FSimpleDelegate::CreateWeakLambda(this, [this]() { LoadingModel->Level = ReadLevelAnyThread(); }))
```

`OnTick` runs before each frame the mirror draws, with garbage collection held off. `TickDataModels` makes the document read its bound models on that thread too. Write only to models that nothing on the game thread writes while the load runs, and read only data that is safe off the game thread: values copied when the load started, or a clock.

---

## Troubleshooting

**The loading screen freezes in Play In Editor.** The movie player does not run in the editor. Use **Standalone Game**.

**It freezes in a standalone game too.** `OnPrepareLoadingScreen` is only called when the movie player has no loading screen set up for this load. If something else called `SetupLoadingScreen` first, such as a startup movie or the project's **Movies** settings, yours is never asked for. Check that `PrepareLoadingScreen` runs and that the canvas is valid by then. A widget created but not yet added to the viewport has no canvas.

**Text is missing during the load.** The material that draws text is loaded the first time any document draws text on the game thread. If the loading screen is the first text the game shows, it has none until the load ends. Showing any text before the load, such as a menu, fixes it.

**Values from the game stop changing.** Data models are read on the game thread and hold their last value until the load ends. Fill the model from `OnTick` (step 4), or move that motion into RCSS keyframes.

**Edges look harder during the load.** The mirror draws without supersampling, which needs the game thread. The canvas goes back to its supersampled look when the load ends.
