# Folio preview for VSCode

Renders the open `.rml` beside it, and re-renders on save.

## Installing

No build step and no dependencies. Symlink or copy this directory into your VSCode extensions folder and reload the window:

```bash
# Windows
mklink /D "%USERPROFILE%\.vscode\extensions\folio-preview" "<repo>\Plugins\Folio\Tools\vscode-folio"

# Linux and macOS
ln -s <repo>/Plugins/Folio/Tools/vscode-folio ~/.vscode/extensions/folio-preview
```

Then open a document and click the preview icon in the editor's title bar, or press `ctrl+shift+v`. The icon shows only on `.rml` files.

It finds `uipreview` under `Plugins/Folio/bin/` in the workspace. Build it first with `./scripts/build.sh`, or point `folio.uipreviewPath` at it.

## What it is, and what it is worth trusting

A webview over `uipreview`, so it renders with the same code the game does.

**Layout is proven to match the engine.** `./scripts/compare_renderers.sh` renders every document through both renderers and compares where each text line landed. It passes exactly, not within a tolerance, across the documents the game ships.

**Colour matches a screenshot of the game.** The preview draws with Slate's colour pipeline, and `./scripts/compare_renderers.sh --images` compares the pictures. A blurred `box-shadow` and the edge of a blur still differ. See [known gaps](../../docs/known_gaps.md#renderer).

## Zooming

`Ctrl` and the wheel, the toolbar buttons, or `Ctrl` with `+`, `-` and `0`.

**Zooming re-renders.** It scales the dp ratio rather than magnifying the image, as a browser's zoom does: the viewport stays the size you configured and the content within it grows. Text and vector art get *sharper* as they grow, because they are distance fields, so zoom shows whether the real thing is crisp.

## The timeline

The `timeline` button renders a frame per step from the document's first and gives you a scrubber, a play button and arrow keys to step by one. It is the only way to see an entry animation here: a render otherwise shows what the document settles into.

The strip comes out of the same `uipreview` run as the still, so the still *is* its last frame. Elements can only be picked there: provenance describes one instant, and a box over any other frame is in the wrong place.

It costs a render per frame, on every save while it is open. Off by default.

## Editing

Hover to see what a click would take: the element is outlined and labelled with its tag, id, classes and size. Click to select it, and the bar lists every rule that reaches it; click one to open it. Click past everything, or press `Escape`, to deselect. Drag a selection to move it, and pick which rule the move should edit: `.btn` moves every button, `#continue` moves one.

Edits are a protocol rather than a rewrite: one property, one rule, applied in place with every comment and indent preserved, through the editor's undo stack. `rcss.js` does that work and `rcss.test.js` covers it; run `npm test`, or `node rcss.test.js`.

Put the caret in a rule in an `.rcss` and the elements it reaches light up in the preview.

## Sprites and paths

Sprite names complete inside `sprite=""` and in decorators such as `image()`. Image, font, stylesheet and state machine paths complete wherever a file can be named.

Press F2 on a sprite to rename it in its `@spritesheet` and everywhere it is drawn. Rename or move a file or folder in the Explorer and the paths that name it are updated, in the files under `UI/`.

`assets.js` is built from Folio Studio's source. After changing `Tools/studio/app/src/edit/assets.ts`, run `npm run build:vscode` in `Tools/studio`.

## Syntax highlighting

`.rml` and `.rcss` get highlighted on install, reusing VSCode's built-in grammars (XML for markup, CSS for stylesheets).

They are their own language ids rather than extra extensions on `xml` and `css`: VSCode's CSS validator is bound to the `css` language, and would flag RCSS properties it does not know (`decorator`, `nav`, `font-effect`, `drag`) and `dp` units.

A `<style>` block inside a document is highlighted as RCSS.

## Settings

| | |
|---|---|
| `folio.uipreviewPath` | Path to the binary. Empty searches the workspace. |
| `folio.root` | Passed as `--root`. Empty uses the workspace folder. |
| `folio.size` | Render size, default `1280x720`. |
| `folio.dpRatio` | Pinned dp ratio, default `1`. Set it to whatever the game uses, or every length here differs from the game's. |
| `folio.timelineDuration` | Seconds of simulated time the timeline covers, default `2`. |
| `folio.timelineFps` | Frames per second it samples at, default `30`. |
| `folio.strict` | Report warnings rather than rendering past them. On by default. |
| `folio.culture` | `pseudo` inflates strings and accents them, which finds overflow before translation exists. |
| `folio.themes` | Themes to activate, matching `folio.Theme` in the engine. |
