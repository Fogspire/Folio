# Web pages

`<web>` shows a live web page inside a document. Players use it as they would in a browser, with a mouse, keyboard or gamepad. It works in screen documents and on world surfaces.

![A web page in a Folio document, showing the page's alert as a Folio dialog](images/web.png)

## Show a page

1. Add `WebBrowser` to your game module's dependencies in its `.Build.cs`:

   ```csharp
   PrivateDependencyModuleNames.Add("WebBrowser");
   ```

   This puts Chromium in your packaged game, about 200 MB. Folio doesn't link it itself, so games without `<web>` don't pay for it. The editor already has it, so Play In Editor works without this step.

2. Give the element a size and a URL:

   ```html
   <link type="text/template" href="/folio/lib/lib.rml"/>
   ...
   <web src="https://example.com" style="width: 960dp; height: 600dp;"/>
   ```

To try it without a level, run `folio.ShowWindow UI/screens/your_screen.rml` in the editor console.

## Use it

With a mouse, the page works as it does in a browser. Clicking the page gives it the keyboard. Press Escape to give the keyboard back to the document. If the page uses Escape itself, click outside the page instead.

With a gamepad or keyboard, focus the page like any other control, then press confirm or Enter to start using it.

| Gamepad | Does |
|---|---|
| Left stick | Moves a cursor over the page |
| Right stick | Scrolls |
| Confirm (A, Cross) | Clicks. Hold it to drag |
| Left face button (X, Square) | Right-clicks |
| D-pad | Arrow keys |
| Shoulders | Back and forward |
| Back (B, Circle) | Gives control back to the document |

Right-clicking shows a menu that depends on what you clicked:

- A link or image: open it, or copy its address.
- A text field: cut, copy, paste and select all.
- Selected text: copy it.
- Anywhere else: back, forward and reload.

A page with its own right-click menu keeps it.

When a page calls `alert`, `confirm` or `prompt`, or asks before you leave it, the question appears as a dialog in the document. Links that open a new window open in the same element. Dropdowns open over the page.

Pages share one browser profile, so a player who signs in on one page is signed in on the others, and next session too.

## Troubleshooting

- **The element is empty, and the log says `<web> cannot show ...: the WebBrowser module is not part of this build`**: do step 1 of [Show a page](#show-a-page).
- **The element is empty and the log says nothing**: it has no size, or no `src`. A page has no natural size, so set `width` and `height` or let a flex layout size it.
- **Typing goes to the game instead of the page**: the page isn't engaged. Click it, or focus it and press confirm.
- **A file upload button does nothing in a packaged game**: the engine blocks file dialogs outside the editor. Add `bAllowFileDialogsInClientBuilds=true` under `[Browser]` in `DefaultEngine.ini`.
- **The page looks blurry**: `zoom` is above 1. A page renders at the monitor's scale, so text is sharp at `zoom="1"`.
- **The menu and dialogs have no styling**: the document doesn't link `/folio/lib/lib.rml`, which brings in `web.rcss` and the theme.

## Attributes and events

| Attribute | Default | |
|---|---|---|
| `src` | | The page to load. Bind it with `data-attr-src` to navigate from game data. |
| `transparent` | off | No white background behind the page. Set it before the page first loads. |
| `zoom` | `1` | Scales the page on top of the monitor's scale. |
| `fps` | `60` | The most frames a second Chromium paints. Set it before the page first loads. |

| Event | Parameters | When |
|---|---|---|
| `webload` | `url`, `ok` | A page finishes loading, or fails to |
| `weburl` | `url` | The address changes |
| `webtitle` | `title` | The page's title changes |

While a player is using the page, the element has the class `is-engaged`. The theme styles the menu (`.web-menu`, `.web-menu-item`), the dialog (the `modal` classes plus `.web-dialog`) and the gamepad cursor (`.web-cursor`).

Each `<web>` runs its own Chromium page, which costs memory and CPU. A page that is hidden stops painting.
