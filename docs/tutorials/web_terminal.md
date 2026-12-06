# A web browser on an in-game computer

Build a computer screen in the level that shows a live web page, with bookmarks, the page's title and address, and a message when a page fails to load. The player walks up to it and uses the page with a mouse or a gamepad.

<!-- Image wanted: the terminal in a level, showing a page with the title bar and bookmarks above it. -->

You need a game module you can add a dependency to. Read **[web pages](../web.md)** for what `<web>` does on its own.

---

## 1. Add the browser to your game

Add `WebBrowser` to your game module's `.Build.cs`:

```csharp
PrivateDependencyModuleNames.Add("WebBrowser");
```

Play In Editor works without this, because the editor already loads the module. A packaged game without it shows an empty element.

## 2. The model

The model has the page to open, and the title, address and load result the page reports back. The document writes to it, which a mock can't take, so it is an object the game binds:

```cpp
UCLASS()
class UBrowserModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY() FString Page = TEXT("https://example.com");
	UPROPERTY() FString Title;
	UPROPERTY() FString Address;
	UPROPERTY() bool bFailed = false;
};
```

To lay the screen out in Studio before the C++ builds, put the same shape in `UI/mock/browser.json`. The title and address don't change there, because a mock is read-only.

```json
{ "Page": "https://example.com", "Title": "Example Domain", "Address": "https://example.com/", "bFailed": false }
```

## 3. The screen

Create `UI/screens/web_terminal.rml`:

```html
<rml>
<head>
	<title>Terminal</title>
	<meta name="folio-size" content="1024x768"/>
	<link type="text/template" href="/folio/lib/lib.rml"/>
	<style>
		body { width: 100%; height: 100%; box-sizing: border-box; background-color: #101418; padding: 16dp; display: flex; flex-direction: column; nav: auto; }
		.toolbar { flex-shrink: 0; display: flex; align-items: center; margin-bottom: 10dp; }
		.title { flex: 1; color: #e8e8f0; font-size: 1.1rem; }
		.address { flex-shrink: 0; color: #8a8a99; font-size: 0.8rem; margin-bottom: 10dp; }
		.btn { margin-left: 8dp; }
		.page { position: relative; flex: 1; }
		web { height: 100%; }
		web.is-engaged { border: 2dp #f0c674; }
		.failed { position: absolute; top: 40%; width: 100%; text-align: center; color: #ef8d95; }
	</style>
</head>
<body data-model="browser">
	<div class="toolbar">
		<div class="title">{{ Title }}</div>
		<button class="btn focusable" data-event-click="Page = 'https://example.com'">Home</button>
		<button class="btn focusable" data-event-click="Page = 'https://en.wikipedia.org'">Wiki</button>
	</div>
	<div class="address">{{ Address }}</div>
	<div class="page">
		<web data-attr-src="Page"
			data-event-webtitle="Title = ev.title"
			data-event-weburl="Address = ev.url"
			data-event-webload="bFailed = !ev.ok"/>
		<div class="failed" data-if="bFailed">This page could not be reached.</div>
	</div>
</body>
</rml>
```

The bookmarks set `Page`, and `data-attr-src` sends the element there. The three events write what the page reports into the model. The title bar and address change when the player clicks a link inside the page too.

## 4. Put it on a computer in the level

1. Add a **Folio World Document** component to the computer actor, over the screen face.
2. Set **Document Path** to `UI/screens/web_terminal.rml` and **World Size** to the screen's size in world units.
3. Tick **Pointer From Player View**. The player can now aim at the page and click it with the left mouse button.
4. Bind the model in the actor's `BeginPlay`, where `Screen` is the component and `Model` is a `UPROPERTY` on the actor:

   ```cpp
   Model = NewObject<UBrowserModel>(this);
   Screen->BindViewModel(TEXT("browser"), Model);
   ```

5. For a gamepad, call **Focus Document** when the player interacts with the computer, and **Release Focus** when they walk away. The player moves focus onto the page with the d-pad and presses confirm to start using it.

Start Play In Editor and walk up to the computer. Click a bookmark, then a link on the page, and the title and address change with each page. To see the failure message, set `Page` to `https://nothing.invalid` in `UBrowserModel`.

To open a page from game code, set `Model->Page`. The document reads the model every frame and sends the element there.

**[Documents in the world](../world_documents.md)** covers the draw modes and pointing with your own ray.

---

## Troubleshooting

**The title bar shows `{{ Title }}`.** Nothing is bound to `browser`. Check `BindViewModel` runs and its name matches `data-model`.

**The title and address don't change.** The document is reading the mock, which is read-only. Bind the model as in step 4.

**The page area is empty in a packaged game.** The game does not depend on `WebBrowser`. Do step 1.

**Clicking the page on the computer does nothing.** The pointer hits the component's rectangle, not the mesh. Place the component over the screen face, with **World Size** matching it.

**Typing goes to the game.** The page is not engaged. Click it, or focus it and press confirm. The yellow border shows when it is engaged.

For problems with `<web>` itself, see [troubleshooting in web pages](../web.md#troubleshooting).
