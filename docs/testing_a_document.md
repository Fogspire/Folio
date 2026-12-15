# Testing a document

The most important habit in Folio: **run with `--strict`**.

Nearly every RCSS mistake is a warning rather than an error in RmlUi. A misspelled property, a decorator that does not exist, a `120ms` duration, a sprite that was never packed: all of them parse cleanly and produce nothing. A check that only looks at errors passes a thoroughly broken stylesheet.

```bash
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --strict
```

Non-zero exit means the document is not right.

## The tool

`uipreview` is the same layout engine the game runs, in a window that opens in half a second. It watches the files it loaded and re-renders on save.

It is `bin/win64/uipreview.exe` in the Folio folder. The [download](download.md) includes it. In a checkout, build it with `./scripts/build.sh --target uipreview`. See [building](building.md).

```bash
# Look at it.
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --size 1920x1080

# Take a picture and exit.
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --screenshot out.png

# Walk it with the keyboard, shooting each step.
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --keys "down,down,right,enter" --shot-each out/

# One picture per frame from the first, for an animation a single capture cannot show.
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --filmstrip out/ --filmstrip-frames 30

# Keep running without a window, and take the picture again each time you save.
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --watch-shot out.png
```

`--watch-shot` prints `shot out.png n=3 errors=0 warnings=1` after each picture, so a script or an agent can edit a file, wait for the line and look at the result. It takes the same flags as `--screenshot`, such as `--theme` and `--size`. It can't be combined with `--keys`, `--filmstrip` or the reports, because those render once and exit.

To follow game data over time, give the filmstrip `--filmstrip-data frames.json`. It is a JSON array with one entry per frame, or `null` where nothing changes. Each entry names data models and the values to write into them before that frame, as the game would. Values you leave out keep what they had. `"@themes"` turns themes on and off, and `"@text-scale"` sets the text scale:

```json
[{"hud": {"Health": 80}}, null, {"hud": {"Health": 72}, "@themes": {"high-contrast": true}, "@text-scale": 1.5}]
```

`--filmstrip-start 600` runs 600 frames before writing the first, which lets you make a long capture in parts. Frames are named by their index from the document's first.

`--root` is the project directory, and it makes `/UI/...` and `/folio/...` resolve. Getting it wrong is the most common reason nothing appears.

To compare two screenshots pixel for pixel, take both with `--no-font-cache`. The glyph cache holds glyphs from the documents you opened before and packs them in a different order from one run to the next. A few text pixels can then differ by a level.

**[Folio Studio](studio.md)** draws with the same renderer and shows which rule set each property.

## Screenshots of many screens

`scripts/shots.sh` renders a set of screens in parallel and puts them all on one contact sheet:

```bash
./scripts/shots.sh "UI/screens/*.rml" --root .
```

The pictures go to `Saved/FolioShots/latest/<screen>/<variant>.png`. `contact.png` beside them shows them all in one image, and `index.html` shows them with each screen's warnings. The contact sheet needs Pillow (`pip install pillow`). Without it you still get the pictures and the page.

To see what a change did, render before it, then diff against that render:

```bash
./scripts/shots.sh "UI/screens/*.rml" --root . --out Saved/FolioShots/before
# ...change something...
./scripts/shots.sh "UI/screens/*.rml" --root . --baseline Saved/FolioShots/before
```

Each changed shot is listed with the share of pixels that moved and the box they are in. `contact_changed.png` shows only those shots, as before, after and a heat map. `--fail-on-change` exits 6 if anything changed, and `--strict` exits 5 if any shot warns.

`--watch` renders the set again when you save a file under the root.

For states, themes and sizes, write a manifest and pass `--manifest UI/shots.json`. Paths in it are relative to `root`, which is relative to the manifest:

```json
{
  "root": "..",
  "size": "1920x1080",
  "variants": {
    "default": [],
    "gamepad": ["--input-device", "gamepad"],
    "big-text": ["--text-scale", "1.5"]
  },
  "screens": [
    "UI/screens/*.rml",
    {"name": "settings-audio", "document": "UI/screens/settings.rml", "keys": "down,down,enter", "variants": ["default"]}
  ]
}
```

Each screen is rendered once per variant. A screen can set `keys` to take its picture after that input, `data` for a mock data file, `size`, its own `args`, and `variants` to use only some of them. `--only "settings*/*"` renders the shots whose `screen/variant` matches. Flags after `--` go to every run.

If a shot reads as changed when nothing was edited, it is usually a text pixel off by one level from the glyph cache. Raise `--tolerance`, or pass `--exact`, which renders without the cache and is slower.

## The checks

| | |
|---|---|
| `--strict` | Warnings fail the run. Always on in CI, and locally. |
| `--a11y` | Contrast, text size, hit targets, control names, focus visibility. See **[accessibility](accessibility.md)**. |
| `--a11y-tree` | Prints what a screen reader reads out, in reading order: the same walk the engine builds its accessibility tree from. |
| `--a11y-contrast 7` | The ratio normal text is held to. 7 is what a high-contrast theme should meet. |
| `--culture pseudo` | Inflates and accents every string, which finds overflow before translation exists. Also enables the localisation lint, which `--strict` alone does not run. |
| `--dp-ratio 2` | The document at a different UI scale. Text wraps in different places at different ratios; a container sized to fit its content exactly at one ratio breaks at another. |
| `--input-device gamepad` | Pins what the document thinks the player is holding, so a gamepad screenshot needs no gamepad. |
| `--theme high-contrast` | Renders with a theme on. Pair it with `--a11y-contrast 7`. |
| `--text-scale 1.5` | The accessibility text scale. With `--a11y`, also reports the text it could not move and anything that stopped fitting. |
| `--reduced-motion` | Every transition, animation and smooth scroll off, as the setting does. |
| `--no-screen-effects` | Hides the layers marked `folio-screen-effect`. |
| `--bake <SEL>=<FILE>` | Renders one element alone, on nothing, cropped to its box, as a PNG with alpha. Repeatable. Refuses a layer effect and names the `folio.Bake` line to use in the editor instead, since the two renderers draw those differently. See [performance](performance_profiling.md). |
| `--text-speed 4`, `--instant-text` | How fast `<text>` types, and whether it types at all. Separate from reduced motion. |
| `--draw-mode after-tonemap` | Draws with the colour of an After Tonemap world document instead of a screen document's. |
| `--simulate deuteranopia` | Redraws captures, and re-runs the contrast pass, as that colour vision sees them. Also `protanopia`, `tritanopia`, `achromatopsia`. |
| `--flash-check` | Renders `--filmstrip-frames` frames and reports more than three flashes a second over part of the screen, with where and when. A seizure risk and a certification question. See [flashing](accessibility.md#flashing). |

Before committing a screen:

```bash
./bin/win64/uipreview.exe UI/screens/settings.rml --root . --strict --a11y --culture pseudo
```

## The reports

**`--json-report`**: every diagnostic, machine readable, for CI.

**`--metrics-report`**: where every text element and every wrapped line landed. Run it before and after a text engine change and diff the numbers: lines that broke somewhere new are the likeliest regression and the hardest to spot by eye. Compare like for like: same size, same dp ratio.

**`--provenance-report`**: every element, its box, and every rule that reached it with the file and line. The VSCode extension uses it to answer "which rule did this".

**`--a11y-report`**: the accessibility findings with the numbers rather than the prose.

**`--a11y-tree-report`**: the screen reader tree with bounds, ranges and element paths. `verify.sh` compares `tests/a11y_tree.rml` against a committed transcript, so a change in what a document reads as fails a test.

## Output and exit codes

`uipreview` writes program output to stdout and diagnostics to stderr as `path:line:col: severity: [CODE] message`, which matches what editors and `grep` expect. Paths are relative to the content root, so output is identical across machines.

Exit codes: `0` ok, `1` document errors, `2` usage, `3` init failure, `4` runtime failure, `5` warnings present under `--strict`.

**Use `--strict` in CI.**

`uipreview --help` lists every flag.

## The harnesses

**`./scripts/verify.sh`**: every document in `Tools/uipreview/tests/` under `--strict` at two dp ratios, with metrics reports and screenshots. Diff a run against a previous one:

```bash
./scripts/verify.sh --out build/verify-before
# ...change something...
./scripts/verify.sh --baseline build/verify-before
```

**`./scripts/compare_renderers.sh`**: renders every document through *both* renderers and compares where each text line landed. This backs the claim that the preview lays out identically to the engine, not within a tolerance. Run it after touching anything in the text or layout path.

With `--images` it compares the pictures instead, at 1280x720 and a dp ratio of 1. The engine draws each document on its game viewport with `folio.Screen.Shot`, and each pair is reported with its largest difference, its mean and the share of pixels more than `--tolerance` levels apart (4 by default). A document fails past `--allow` percent of pixels (0.5 by default). The pictures and a heat map of each pair are written to the project's `Saved/FolioCompare/images`. Run it after touching anything that draws: a shader, a filter, a layer.

```bash
./scripts/compare_renderers.sh --images
./scripts/compare_renderers.sh --images --filter shadow --tolerance 6 --allow 1
```

**`./scripts/check_a11y.sh <dir>`**: every `.rml` under a directory, accessibility only, non-zero if anything is found.

`./scripts/check_world_path.sh` is for anyone changing the renderer rather than a document: it catches a property the world-space path silently drops.

**`./scripts/compare_images.sh <a.png> <b.png>`** compares two shots numerically, which catches a shadow that moved by two pixels.

```bash
./scripts/compare_images.sh before.png after.png --gate rgba --out diff.png
```

It reports max and mean difference for colour and for alpha **separately**, how many pixels are past the tolerance, and the box containing them. `--out` writes a heat map: black where the two agree, rising through red to white where they do not.

It gates on `rgb` by default. Use `--gate rgba` for two shots from the same renderer, where any difference is a regression. Use `--gate alpha` for two shots on a transparent ground, such as two `folio.Surface.Shot` pictures, to compare where the coverage lands.

**It warns about one trap:** a document with an opaque background has the same alpha in every pixel, so `--gate alpha` compares nothing and passes whatever it is given. Compare on a transparent ground, or gate on `rgb`.

`./scripts/check_recipes.sh` runs every shipped recipe under `--strict --a11y` four times: as authored, under the high-contrast theme at 7:1, at 150% text scale, and simulating deuteranopia. People copy them to start a screen, so a finding in one is inherited by everyone who uses it.

`./scripts/check_headers.sh` catches a public header that includes a private one. The build cannot: a module's own sources have `Private` on their include path, so it compiles here and fails only for whoever consumes the plugin, naming the public header that looked fine.

**`./scripts/check_tests.sh`** runs the engine-side automation tests headlessly, which is everything that needs a real UObject: the view model bridge. It finds the editor from the `.uproject`'s engine association, or `UE_ROOT` if you set one.

```bash
./scripts/check_tests.sh                        # everything under Folio.
./scripts/check_tests.sh --filter Folio.ViewModel
```

## What the preview is worth trusting

**Layout matches the engine exactly.** `compare_renderers.sh` proves it across every document the project ships.

**Colour matches a screenshot of the game.** The preview draws with Slate's colour pipeline, so a screen document lands within a few levels out of 255 of the engine, layer effects included. `compare_renderers.sh --images` measures it. A blurred `box-shadow` and the edge of a blur still differ, and an In Scene or Surface world document's colour is the engine's to show; see [known gaps](known_gaps.md#renderer).

## In the engine

| | |
|---|---|
| `folio.Reload` | Rebuild the open documents from disk. |
| `folio.ReloadTextures` | Pick up a re-baked atlas without reopening. Otherwise RmlUi caches a texture by path forever. |
| `folio.Theme <name>` | Switch a theme live. |
| `stat Folio` | What the UI costs. See **[performance](performance_profiling.md)**. |
| `folio.Screen.Shot <document> <out.png>` | The document as the screen draws it, written to a PNG to compare with `uipreview --screenshot`. |
| `folio.Font.Report` | Which faces are loaded and what they cost. |

## If something does nothing

In this order:

1. **Look it up in [UI_CONVENTIONS.md](../UI_CONVENTIONS.md).** It is usually on the banned list: `background-image`, `text-shadow`, `outline`, `clamp()`, `::before`.
2. **Run with `--strict`.** Most of the rest warns.
3. **Check the units.** `120ms` is not a duration: times are seconds. `rgba(0,0,0,0.5)` is fully transparent: alpha is 0-255. A bare number where a length is expected is a warning, not `px`.
4. **Check the easing name.** They are RmlUi's, not CSS's: `cubic-out`, not `ease-out`. A misspelled one is read as a property name and the transition silently never fires.
5. **Select it in [Folio Studio](studio.md)** and read the rule each value in **Properties** comes from. Often a rule you did not expect won.

## Where to go next

- **[Setting up VSCode](vscode.md)**: the same tool, without the command line.
- **[UI_CONVENTIONS.md](../UI_CONVENTIONS.md)**: what exists, what does not.
- **[Performance and profiling](performance_profiling.md)**: when it works but is slow.
