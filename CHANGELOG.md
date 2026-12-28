# Changelog

## 2.7.1
* Folio Studio doesn't load a document's images again when you edit its mock data or open the timeline. Large PNGs made it freeze each time
* The timeline in Folio Studio plays from the start after a slow load. It skipped ahead by the time the load took
* Folio Studio's canvas shows a notice when a document draws images far larger than it needs
* `W-PERF-OVERSIZEDIMAGE` also warns about smaller PNGs when a document's oversized images add up to 64 MB
* Markers you hide while the game is paused disappear straight away. They stayed on screen until it resumed

## 2.7.0
* `ramp` picks a colour off a gradient from a bound value, like a colour ramp in a material: `data-style-background-color="Health | ramp('#d9534f', '#f0c832', '#63c98a')"`. See [data binding](docs/data_binding.md#a-colour-from-a-value)
* Folio Studio edits colour ramps on a gradient bar: click the swatch beside a colour binding in **Properties**. A ramp saved to `UI/ramps/health.ramp` can be used anywhere as `ramp('health')`
* Folio Studio completes `arc`, `wedge` and `ramp` after a `|` in an expression

## 2.6.3
* Elements with a 3D transform, such as `rotateX` under `perspective`, take less CPU time to draw when they aren't moving

## 2.6.2
* Press Ctrl+F in Folio Studio's **Properties** to find a property by name, label or value. See [Studio reference](docs/studio_reference.md#panels)
* A `rotateX` or `rotateY` of a few degrees under a deep `perspective` draws tilted. It was drawn flat

## 2.6.1
* Folio Studio's **Code** shows a colour swatch for colours inside a function, such as `filter: glow(#5636b1b6 6dp 4)` or `linear-gradient(...)`. Picking a colour there writes the hex Folio reads
* A `<text>` with `reveal` follows its parent's `opacity` and `color` while it types. It stayed invisible until the reveal finished if the parent was fading in from 0

## 2.6.0
* Folio Studio searches the project's files with **Search** (Ctrl+Shift+F), including changes you haven't saved. See [Studio reference](docs/studio_reference.md#panels)
* `box-shadow` draws in Folio Studio again. 2.5.1 stopped it drawing there, but not in the engine
* Clicking a stylesheet problem in Folio Studio's **Problems** opens that stylesheet at the line, rather than the document
* Group headings in Folio Studio's **Library** and **Docs** lists are bold, with their items indented under them

## 2.5.1
* A `mask-image` over a dark colour no longer breaks into coloured bands in Folio Studio. 2.4.1 fixed it in the engine and uipreview, but not in Studio.

## 2.5.0
* `uipreview --watch-shot out.png` runs without a window and takes the screenshot again each time you save. See [testing a document](docs/testing_a_document.md)
* `scripts/shots.sh` renders many screens at once onto a contact sheet, and can diff them against an earlier render. See [screenshots of many screens](docs/testing_a_document.md#screenshots-of-many-screens)
* **Show in Folder** in Folio Studio opens your default file manager when it isn't Explorer

## 2.4.1
* A `mask-image` over a dark colour no longer breaks into coloured bands, in the engine or in Folio Studio

## 2.4.0
* Folio Studio edits `mask-image` in **Properties**. You can drag a linear, radial or conic gradient's stops and centre, or turn the gradient into a PNG and paint it in your image editor. See [masks](docs/studio_reference.md#masks)

## 2.3.2
* Changing a value in Folio Studio's inspector, such as a colour, no longer scrolls **Code** back to the selected element

## 2.3.1
* Folio supports Unreal 5.9, with its own prebuilt download for Windows. See [download](docs/download.md)

## 2.3.0
* Folio Studio and the VS Code extension complete sprite names and image, font and stylesheet paths as you type
* Renaming or moving a file updates the paths that name it, with **Rename or Move** in Studio's **Files** or a rename in VS Code's Explorer. See [renaming art](docs/images.md#renaming-art)
* F2 renames a sprite in its `@spritesheet` and everywhere it is drawn. **Pack** does the same for a packed sprite you renamed

## 2.2.0
* A world document can run its update on a worker thread with **Update Thread** set to **Worker**. What it shows is then a frame behind the game. See [world document settings](docs/world_document_settings.md)
* `box-shadow`, `filter` and `mask-image` work on world documents in **After Tonemap** and **In Scene**. Only `backdrop-filter` still needs **Surface**
* Folio Studio exports the timeline to an MP4, a GIF or numbered PNGs with **File > Export Animation**. See [Studio reference](docs/studio_reference.md#export-animation)
* Large documents are faster. Opening 50,000 elements with an `:nth-child` rule takes 155 ms instead of 458 ms, and changing one row in 7,000 takes 10 ms instead of 118 ms
* Glyphs are generated on every core, so text that needs 1,258 new glyphs appears in 0.25 s instead of 4 s
* Many gradients changing size together no longer re-bake every frame
* `ScrollElement` scrolls a document that has stopped animating
* Folio Studio opens a project whose `UI/` folder is larger than a gigabyte

## 2.1.0
* Furigana, pinyin and other readings with `<ruby>` and `<rt>`, and `{ruby:}` in a `<text>`. See [text and fonts](docs/text_and_fonts.md#furigana-and-other-ruby)
* A screen reader reads a `<text>` as one line, however many styles it is built from
* A new logo and plugin icon, drawn by Folio from `Resources/Logo/UI/logo.rml`
* Folio Studio's desktop and Start menu shortcuts show a changed icon after **File > Create Shortcuts**

## 2.0.0
* Prebuilt downloads for Windows: Folio for Unreal 5.8 and Folio Studio, on the releases page. See [download](docs/download.md)
* A screen that changes every frame costs about the same as its UMG twin, and an idle one less. Each document reaches Slate as one element drawn on the render thread. See [benchmarks](docs/benchmarks.md)
* **Folio 2.0 changes how some existing screens look.** Read [Upgrading from 1.x](docs/upgrading_2.md) before you upgrade, and rebuild the RmlUi libraries with `./scripts/build_ue_libs.sh`
* Right-to-left and mixed-direction text, with the `direction` property, the `dir` attribute and `text-align: start` and `end`. Text fields move the caret and select in visual order. See [text and fonts](docs/text_and_fonts.md)
* Small text is drawn from hinted bitmaps, so 12 to 14dp body text is sharper. `folio.Font.HintBelow` sets the size, and `text-rendering: geometricPrecision` keeps one element on distance fields
* Words that cross a script or an element boundary are shaped together, so an Arabic word split by a `<b>` stays joined
* State machines: name an element's states in a `.fsm` file or a `<machine>` element, drive them with `folio-fire`, `folio-set` and bound inputs, and animate each state in the stylesheet. Studio has a graph editor for them. See [state machines](docs/state_machines.md)
* `spring()` timing for transitions and animations. A spring keeps its speed when its target changes mid-flight. See [animation](docs/animation.md)
* `animation-stagger` delays each sibling's animation by its index, and `exit-animation` plays before an element is hidden or removed. **Hide Document** on the widget plays a screen's exits before it goes
* Studio's State Machine panel has **Delete**, which moves the machine's file to the trash and names the documents still using it
* **File > Rebuild and Restart** also rebuilds Folio's Unreal libraries when their patches changed, and a changed patch no longer needs a `--clean` build
* Studio's Timeline edits keyframes, delays, durations and easings, and writes them back to the stylesheet
* Grid: `grid-template-areas`, `grid-area`, named lines and `grid-auto-flow: dense`. `1fr` tracks grow to fit their content; `minmax(0, 1fr)` gives equal tracks. See [layout](docs/layout.md)
* Grid: the `grid-template` and `grid` shorthands, the `grid-row-start` and other `-start` and `-end` longhands, `repeat(auto-fill, ...)`, `repeat(auto-fit, ...)` and `fit-content()`. An item placed before the first line adds tracks there. See [layout](docs/layout.md)
* Paths take gradients: `path-fill` and the new `path-stroke` accept `linear-`, `radial-` and `conic-gradient`. A translucent stroke is drawn once, so it no longer darkens where it crosses itself. See [paths](docs/path.md)
* Rotated, skewed and scaled boxes antialias their edges across one screen pixel
* In the engine, an outer `box-shadow` no longer paints over its own element, a rounded clip under a `transform` follows the curve, and inset shadows draw correctly in both renderers
* `uipreview` and Studio draw with Slate's colour pipeline, so the preview's colours match the engine. `compare_renderers.sh --images` compares screenshots from both, and `folio.Screen.Shot` captures a document in the engine
* A list inside a list row binds from C++ and Blueprint view models. See [data binding](docs/data_binding.md)
* Enter, Space and a gamepad's confirm button press on the way down and click on the way up, so hold interactions work with a pad
* Directional navigation enters a scroll container from outside and scrolls the focused child into view
* PlayStation prompts draw cross, circle, square and triangle marks
* The high-contrast theme reaches 7:1 on every component
* Reduced motion stops every animation and transition, including ones on more specific selectors
* Mock data written back by a binding keeps its JSON type
* `SetHighContrast`, `SetScreenEffects` and `SetTheme` do nothing when the value hasn't changed
* Announcements are queued and spaced, so two close together both reach a screen reader. `folio-announce` also reaches platform readers
* Speech for the game's own screen reader on macOS (AVSpeechSynthesizer) and Linux (speech-dispatcher). Neither has been run on those platforms yet
* `folio-intended-clip` on a box tells `--a11y` that it shows part of something larger on purpose, so `W-A11Y-CLIPPED` skips it. The compass recipe uses it, and its text is 12dp
* `uipreview --flash-check` judges flashes by area, as WCAG defines them, and names the region and time
* Recipe class names start with the recipe's file name, and `check_recipes.sh` fails a recipe whose classes could collide with the library
* [Other engines](docs/other_engines.md): an unsupported starting point for hosting Folio's core outside Unreal, with Godot as the worked example
* Buttons, panels, modals and menu items in the default theme are larger and lit from above, with a pressed state and a clearer disabled state. Class names are unchanged. A recipe that wants a flat `.btn` sets `decorator: none`
* The main menu, pause, confirm, bindings, dialogue, subtitles, nameplate, compass, skill tree and reference recipes are rebuilt for 1080p from a sofa. Dialogue gains replies, the nameplate gains health states, and the skill tree gains icons (an optional `Icon` field per skill)
* Studio's Library groups recipes by genre, and the Docs panel groups tutorials the same way
* 27 recipes with a tutorial each, by genre. Shooters: a crosshair with a settings screen and share codes, a weapon wheel, a kill feed. RPG and MMO: an action bar, buffs, a quest tracker, an item card, party frames, a character creator. Action and arcade: a style rank, a score and combo counter, a boss health bar, a results screen. Strategy and racing: a minimap, a resource bar, a build menu, unit selection, a speedometer, a race HUD. Survival: vitals and crafting. Menus: settings, save slots, a shop, toasts, an interaction prompt. See [docs/README.md](docs/README.md#tutorials)
* The docs site groups tutorials by genre, and a Gallery page shows what each one builds
* `.panel` draws a 1dp border and a dark shadow. It drew a 20dp border and a red shadow
* Tutorial code that set `DocumentPath` from a `TEXT()` literal did not compile. It now wraps it in `FString`
* Folio's gamepad input pre-processor registers in a standalone or packaged game too. There the module loads before Slate starts, and the pre-processor was skipped.
* A text outline, glow or shadow now fades with the element's `opacity`. Before, it stayed at full strength after the text had faded out
* A Folio widget can update on a worker thread while the world ticks, so what it shows is one frame behind the game. Set **Update Thread** per widget, or **Update Off Game Thread** in the project settings for the rest. Off by default. See [docs/performance_profiling.md](docs/performance_profiling.md#update-screens-off-the-game-thread)
* A `damage_numbers.rml` recipe and a tutorial for floating damage numbers that pop out of a hit, rise and fade. Crits are larger, and heals, damage taken and misses each have their own look. See [docs/tutorials/damage_numbers.md](docs/tutorials/damage_numbers.md)
* The nameplate recipe no longer logs "Could not animate background-color" when a bar turns critical. The pulse now fades a lighter layer over the fill, so the fill's colour transition still plays
* `uipreview --filmstrip-data` writes values into data models before each frame of a filmstrip, and can turn themes and the text scale on and off, so a capture can follow game data over time. `--filmstrip-start` runs frames before the first one written, so a long capture can be made in parts. See [testing a document](docs/testing_a_document.md)
* Right-aligned text with `text-overflow: ellipsis` is no longer cut when it fits, so a count like "x2" in a list cell shows in full instead of "x…"
* An element shown in the same update another is hidden is laid out at its new size, so a path that `data-if` shows in an existing list row is drawn

## 1.23.0
* `reveal-scramble` makes each character of a `<text>` show a few random characters before the real one, like a line being decoded. See [docs/rich_text.md](docs/rich_text.md#scramble)
* A `<text>` line can be bound to a data model with `data-attr-folio-markup`. In a `data-for` list, `folio-reveal-key` stops rows that move up when an entry is removed from typing their lines again. See [docs/rich_text.md](docs/rich_text.md#binding-it-to-a-data-model)
* A tutorial puts a web page on a computer in the level, with bookmarks and a title bar. See [docs/tutorials/web_terminal.md](docs/tutorials/web_terminal.md)

## 1.22.0
* A loading screen can show changing values from the game during a load. `SFolioMirror` calls `OnTick` before each frame it draws, and with `TickDataModels` the document reads its bound models on that thread too. See [docs/tutorials/loading_screen.md](docs/tutorials/loading_screen.md#4-feed-it-data-during-the-load-optional)

## 1.21.0
* `<web>` shows a live web page in a document, on screen or on a world surface. Players can use it with a mouse, keyboard or gamepad, and right-clicking shows a menu. A page's `alert`, `confirm` and `prompt` appear as Folio dialogs. Your game needs to depend on the `WebBrowser` module. See [docs/web.md](docs/web.md)

## 1.20.0
* A loading screen can keep animating while a map loads. `SFolioMirror` gives a document to Unreal's movie player, which draws it on a thread of its own while the game thread is blocked. This does not work in Play In Editor, where the movie player is off. See [docs/tutorials/loading_screen.md](docs/tutorials/loading_screen.md)
* Markup can read the members of a bound struct property by name, such as `{{ Slider.Value }}`
* In Play In Editor, an input prompt for Escape shows Shift+Esc, because Escape stops the session there
* A stick or trigger the game has claimed no longer also moves focus in the document

## 1.19.0
* Fixed Folio Studio freezing each time you stop typing when a document draws large images: an edit no longer decodes every image again
* `uipreview` and Studio's **Problems** warn with `W-PERF-OVERSIZEDIMAGE` when a PNG is far larger than the document ever draws it, and name the size that is enough. **Resize...** on the row in **Problems** shrinks the file in place. See [docs/performance_profiling.md](docs/performance_profiling.md)

## 1.18.1
* Fixed MSVC warning C4996 (`sscanf`) when building FolioCore

## 1.18.0
* Compass recipe, `rcss/recipes/compass.rml`: a heading strip that wraps past north, with objective pips and a heading readout
* Studio opens the project you last had open, rather than the project its own checkout sits in

## 1.17.0
* Fixed a crash when a document using `display: grid` is opened a second time. In Studio it turned the canvas black and stopped every panel updating
* When Studio's renderer crashes, a bar over the canvas says which document it was on, with **Copy Details** for a bug report and **Restart**
* **File > Rebuild and Restart** builds Studio from its checkout and starts it again, for after a `git pull`
* Sliders are documented in [docs/form_controls.md](docs/form_controls.md#sliders)

## 1.16.0
* Studio has its own colour picker in **Properties** and for the canvas and bake backgrounds: a saturation square and hue strip, HSV, RGB or HSL sliders with alpha, hex with copy and paste, an eyedropper, and swatches of recent picks, the document's colours and shades. The canvas updates while you drag; the document is written once when the picker closes, so one undo takes back a whole pick
* **Ctrl+Q** (**File > Exit**) closes Studio, and asks to save first when there are unsaved changes
* `build-studio.cmd` in the plugin root builds Studio on Windows. Double-clicked, it stays open on a failed build so the error can be read

## 1.15.0
* Skill tree recipe, `rcss/recipes/skill_tree.rml`, with a tutorial for the game side. See [docs/tutorials/skill_tree.md](docs/tutorials/skill_tree.md)
* Studio's **Player** button draws the document under the player's settings: input device, confirm button, text size, colour vision, themes, screen effects, reduced motion and text speed. See [docs/studio_reference.md](docs/studio_reference.md#canvas)
* Studio's **Problems** runs the accessibility and performance checks, and has a **With Notes** filter, a **Contrast** target and **Check Flashing**
* Studio's **Screen Reader** panel lists what a screen reader reads out, in order
* Tutorials preview and check documents in Studio rather than with `uipreview`

## 1.14.0
* The **Model Name** pin on **Bind View Model** is a dropdown of every `data-model` your documents declare. See [docs/data_binding.md](docs/data_binding.md#4-bind-the-real-thing)
* Studio completes `data-model` with names declared in any document under `UI/`
* The warning for a declared model with nothing bound lists the names that were bound

## 1.13.0
* `data-alias-<name>` takes a quoted constant as well as a variable, so a template placed several times can take a different label per instance. RmlUi patch `0011-data-alias-literal.patch`; run `scripts/build_ue_libs.sh` for each platform you ship. See [docs/components_and_themes.md](docs/components_and_themes.md#one-template-many-instances)
* **Size To Content** and **Max Content Width** on the Folio Document widget and the Folio Marker Document component: the document reports the size of its content, as UMG text does. See [docs/hosting.md](docs/hosting.md#sizing-to-the-content) and [docs/markers.md](docs/markers.md#fitting-the-content)
* `GetElementRect` on the widget and `GetScreenRect` on a marker give boxes in viewport pixels, for overlap tests. See [docs/hosting.md](docs/hosting.md#where-an-element-is-on-screen) and [docs/markers.md](docs/markers.md#keeping-markers-apart)
* `SetDesiredSize` changes a built widget's desired size

## 1.12.0
* **Marker Layer Z Order** in Project Settings > Plugins > Folio: where the marker layer sits among the viewport's widgets, so a HUD can draw under markers. See [docs/markers.md](docs/markers.md#if-it-looks-wrong)

## 1.11.1
* Dedicated servers build Folio without FreeType, as Slate does, so a Linux server target no longer fails at `FreeType2.Build.cs`. RmlUi is not started on a server; game code using Folio links unchanged
* **Set CommonUI Settings** (formerly Set CommonUI Console Variables) also writes `CommonButtonAcceptKeyHandling=TriggerClick` to `DefaultGame.ini`, so CommonButtons take the pad's confirm with the virtual accept click off. See [docs/input_and_navigation.md](docs/input_and_navigation.md#if-the-gamepad-confirms-the-wrong-control)

## 1.11.0
* `filter: shader("name args")` and `backdrop-filter: shader(...)` run a GPU pass the game registers with `Folio::RegisterShaderFilter`; the preview and Studio run `UI/filters/<name>.frag` in its place. See [docs/shader_filters.md](docs/shader_filters.md)
* `filter: glow(<colour> <radius> <strength>)`: a halo of any size, where a font effect stops at 0.1em
* `filter: drop-shadow` draws in the engine
* `display: grid`, `calc()`, and custom properties with `var()`, through RmlUi patch `0010-calc-var-grid.patch`. Run `scripts/build_ue_libs.sh` for each platform you ship. See [docs/layout.md](docs/layout.md#grid)
* `align-items` and `align-self` accept `start` and `end`
* `folio.Layers.HalfFloat`: layers carrying a glow, drop shadow or shader filter are 16-bit float, so dark soft gradients stop banding
* `folio.Layers.PoolBudgetMB`: idle layer targets past the budget are freed, longest idle first
* Blur scratch targets keep the layer's format, and a blur wider than the tap cap spreads its taps instead of ending in an edge
* `IFolioShaderFilter` is exported, so a filter written in a game module links

## 1.10.0
* `<meta name="folio-interactive" content="false"/>` in a document's head turns its input off whatever the host sets, so a HUD's markup keeps it from taking focus; see [docs/hosting.md](docs/hosting.md#a-hud-is-not-a-screen)
* `folio.Input.ForceNonInteractive`: turns input off on every screen document, to rule Folio out when input is lost after alt-tab
* `GetDocumentMeta`: reads any `<meta>` value from a document's head
* A change to `bInteractive` made while `folio.Debugger` is visible is kept when it hides

## 1.9.0
* `<path>`: SVG path data drawn as an antialiased stroke and fill, with joins, caps, dashes, arcs, nonzero and even-odd fills and a view box. `d` binds to data, and the `arc` and `wedge` transforms build it from a value. Clicks land only on the drawn shape; see [docs/path.md](docs/path.md)
* RmlUi patch `0008-property-id-cap.patch` raises the element property limit from 128 to 254. Run `scripts/build_ue_libs.sh` for each platform you ship
* `<scale>`: a gauge's ticks and numbers along a line or an arc; see [docs/scale.md](docs/scale.md)
* Verify compares the path and scale screenshots against references in `Tools/uipreview/tests/references`; `--update-references` records them again
* `examples/gauge.rml`: a speed dial built from `<scale>`, `arc`, `wedge` and a bound needle
* The front page shows data-driven vector gauges; [docs/vectors.md](docs/vectors.md) opens with which kind of art to use
* `BindViewModel` after a document has loaded replaces a mock model of the same name instead of failing with "Data model name already exists"
* [docs/hosting.md](docs/hosting.md): bind in a User Widget's On Initialized, since Construct runs after the document loads

## 1.8.0
* `<line-graph>`: `min`/`max` so values stay in their own units, fills (solid, hatch, crosshatch, columns, rows, dots) that fade and take the line's tones, a `baseline` to fill either side of, points on every value, and `smooth` and `step` curves; see [docs/line_graph.md](docs/line_graph.md)
* Weapon falloff tutorial: a line graph from a mock JSON file to game code; see [docs/tutorials/weapon_falloff.md](docs/tutorials/weapon_falloff.md)

## 1.7.0
* Studio: a **Sprites** panel packs a folder of pixel-art frames into an atlas and its `@spritesheet`, with a live preview; see [docs/studio_reference.md](docs/studio_reference.md#pack-sprites)
* `pack_sprites.py`: writes a `.spritepack.json` beside the stylesheet, and `--pack` packs one again, so Studio and the script share sheets

## 1.6.0
* Documentation site, generated from the markdown and published to GitHub Pages: https://fogspire.github.io/Folio/
* `<flipbook>`: an animated image from a grid sheet or numbered sprites, bindable to pause, seek or pick its frame; see [docs/flipbook.md](docs/flipbook.md)
* Sprite HUD tutorial: a pixel-art character on an angled HUD panel that copies the player's movement; see [docs/tutorials/sprite_hud.md](docs/tutorials/sprite_hud.md)

## 1.5.1
* `build_ue_libs.sh` and `build.sh`: opened from Explorer, PowerShell or cmd, the Git Bash window waits for Enter before closing, so the error can be read

## 1.5.0
* Studio: a **Language** picker on the canvas draws the document in a `UI/loc` translation or pseudo-localized, to find layouts that only fit English
* Studio: the active tab stays in view however many files are open, and the wheel scrolls the tab strip
* Studio: Electron 45
* Grid inventory tutorial and example, with items spanning several cells; see [docs/tutorials/grid_inventory.md](docs/tutorials/grid_inventory.md)

## 1.4.0
* `UFolioWidget::bPassThroughEmptySpace`: a click on no element goes to the game, so panels can sit over a world the player still clicks; see [docs/hosting.md](docs/hosting.md#panels-over-a-world-the-player-still-clicks)

## 1.3.2
* `build_ue_libs.sh`: builds with the MSVC toolset UnrealBuildTool picks rather than the newest installed, which failed to link with unresolved `__std_*` symbols when they differed

## 1.3.1
* `build_ue_libs.sh`: the engine FreeType path follows `--engine-dir`, so rebuilding against another engine no longer needs `--clean`

## 1.3.0
* `<line-graph>`: a line coloured per point between low, mid and high tones, with a dot on the newest point and an average line; see [docs/line_graph.md](docs/line_graph.md)
* World documents drawn after tonemap can set `bAfterPostProcessMaterials` to draw over the after-tonemap post process materials, so a fade or vignette never covers a menu
* World documents report the pad's back button through `OnBack`
* Struct members in bound arrays match regardless of case: packaged builds do not keep FName spelling, so `Rows[i].Position` could fail to resolve outside the editor

## 1.2.0
* Studio: a project reopens with the documents it last had open
* Editor: **Set Up Packaging** in the Folio toolbar menu stages the UI tree, stylesheets and fonts and cooks Folio's content

## 1.1.0
* `border-radius` takes percentages and elliptical corners: `50%` on a square is a circle, `a / b` gives the vertical radii, and `border-top-left-radius: a b` sets one corner
* `:disabled` is set from the `disabled` attribute on any element, which also takes it out of navigation and clicks
* `@import` and `@font-face`
* Font effect lengths resolve in `dp` and `em`
* 3D transforms render
* Layers are sized to what they draw, and unchanged layers are reused between frames
* World documents can fade under translucency; hidden ones are skipped in the world pass, and a torn-down one leaves no recordings behind
* Sampled texels are re-encoded for after-tonemap world documents
* Array rows bind nested structs
* Glyph shapes, and reading and setting the active input device
* Rebinding binds to each row's own slot and keeps bindings to the page's device
* Gradient bakes are shared between shaders
* Fixed a generated texture leak
* Stamina wheel recipe
* Studio: Activity panel, listing what keeps a document from idling
* Studio: library components in the Elements palette
* Studio: bake every document in a folder to PNG, and choose the canvas background
* Studio: documents with a declared size open at 1x scale
* Studio: picks up files created or deleted on disk, and remembers collapsed folders per project
* Studio: offers to rebuild out-of-date Unreal libraries and uipreview
* Studio: copy from the terminal, and its output is kept after a build
* Studio: Code completes tags, attributes, RCSS properties and values, classes and bindings, with hover docs and go-to-definition
* Studio: Code underlines CSS that RCSS ignores, and renderer and schema problems, on their lines
* Studio: Format Document (Alt+Shift+F) for `.rml` and `.rcss`, optionally on save, on Enter, on paste or when Code loses focus
* Studio: Preferences and Keyboard Shortcuts are under Edit; Ctrl+Shift+, opens Keyboard Shortcuts, and shortcuts with Shift and punctuation can be bound
* The Unreal build refuses RmlUi libraries built with other patches
* A new RmlUi patch applies to an existing build tree; CMake build folders configured at another path are discarded

## 1.0.0
* Initial release to the general public
