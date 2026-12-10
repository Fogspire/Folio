# What Folio does not do yet

Every known limit, each with what to do instead. What *does* work is in **[UI_CONVENTIONS.md](../UI_CONVENTIONS.md)**.

## Renderer

**A blur's edges differ slightly between renderers.** `filter: blur` and `backdrop-filter: blur` use a different kernel in each, so the band where a blur meets an unblurred edge can differ by up to about 20 levels out of 255, and more at the edge of the screen. The colour inside the blur matches.

**In the world, `backdrop-filter` works only in Surface mode.** In `After Tonemap` and `In Scene` it is skipped and the element draws over an unfiltered backdrop. `box-shadow`, `filter` and `mask-image` work in every mode.

**A layer costs about 3/255 of brightness.** The 8-bit sRGB round trip through the render target lands it slightly darker than the same colour drawn directly, visible only side by side. Nothing to do; it is not worth a wider target format.

**A decorator's edge steps under a skew or a scale.** `background-color` and a border of one colour keep a one pixel edge under any `transform`, but a gradient or image decorator on the same element antialiases in the element's own space, so a skewed gradient panel steps and a scaled one blurs. Draw such shapes as art, a vector sprite or a PNG baked with more than one sample; [supersampling](supersampling.md#reach-for-art-first) is the last resort.

**A border of mixed colours has a hard outer edge.** A border whose sides differ in colour, or that leaves a side out, is drawn without the antialiased edge a single-colour border has. Untransformed, a border's inner edge is hard too. Both show only on a curve or under a rotation. Use one border colour there.

**On screen in the engine, a rounded clip without a transform has square corners.** `overflow: hidden` with `border-radius` clips children to the element's bounding rectangle there, while `uipreview`, world documents and any transformed element follow the curve. Give the children their own `border-radius`, or check the corners in the engine.

**`overflow: hidden` lets absolutely positioned and transformed children draw outside the box.** Unlike CSS, RmlUi clips only when the in-flow content overflows. Add `clip: always` to the same element.

**A rounded corner scaled up shows facets.** A corner is a polygon sized for the radius before `transform`, so `scale(3)` on a small radius shows its straight pieces. Give the element its real size and radius instead of scaling it up.

**The preview shows the colour of a screen document or an After Tonemap world document.** `uipreview` draws as Slate draws by default, and as an After Tonemap world document draws with `--draw-mode after-tonemap`. An In Scene or Surface document passes through the tonemapper or a lit material first, which the preview cannot reproduce. Check those in the engine.

**Scrolling a long list draws every row.** RmlUi paints every element in a document when it redraws, including rows scrolled out of view, so scrolling a list of 7,000 rows (50,000 elements) costs about 30 ms a frame. Bind only the rows near the view with `data-for` and move that window as the list scrolls.

**Very deep nesting costs more than its size.** Opening 1,000 nested elements takes about 20 ms and 2,000 about 60 ms. Flat structure is cheap: 50,000 elements in a list open in about 160 ms.

## Text

**Text justification is missing, and so is vertical text.** `text-align: justify` lays out as `start`, and there is no `writing-mode`.

**Line breaks can still move at a fractional dp ratio.** A paragraph breaks into the same lines at ratio 1 and 2, but `font-size` rounds to whole pixels at the font engine, so at 1.5 a size can round and a word move. Never size a container to fit its text exactly at one ratio; check two with `--dp-ratio`.

**Hinted text has no subpixel antialiasing.** Small text is grayscale hinted, with gamma correction set by its colour rather than the colour behind it, so mid-grey text on a mid-grey ground is corrected for neither. Look at small text on its real background.

**Font effects reach about 0.104em.** An `outline`, `glow`, `shadow` or `blur` past that clamps, with a warning naming the limit. For more, use `filter: glow(...)` or `filter: drop-shadow(...)` on the element, or re-bake with a higher `pxrange` at a quadratic cost in atlas area.

**Shader filters preview as GLSL you write.** A `filter: shader(...)` pass is the game's engine code; `uipreview` and Studio run `UI/filters/<name>.frag` instead, or draw the element unfiltered without one. See [shader filters](shader_filters.md).

**Grid is a subset.** It lacks `subgrid` and `inline-grid`, and a grid ignores `justify-content` and `align-content`. See [layout](layout.md).

**A revealing `<text>` rebuilds its geometry every frame while it types.** It returns to cached geometry when the last character lands, and nothing enforces a limit. Fine for a dialogue box; avoid a screen full of them typing at once.

**`text-transform` and the reveal disagree.** A transform that changes the text's length breaks the reveal's character matching, and it falls back to timing characters in order: usually right, not guaranteed. Avoid length-changing transforms on revealing text.

**A `<text>` holds prose and nothing else.** No `<img>`, no data binding, no `{{ }}` (the braces belong to its markup). To name the player, use a term or `SetMarkup` from game code.

## Vector art

**`<use>` is dropped.** The drawing bakes with instanced pieces missing; the baker reports it by name and `--strict` fails the run. Expand the instances before exporting.

**Filled paths bake coarser than their own strokes.** A fill resolves slightly softer than a stroke of the same drawing, noticeable only side by side. Nothing to do.

**Conical and mesh gradients cannot bake.** Affinity exports them as an embedded bitmap the parser discards, so the drawing bakes as an empty outline; the baker reports it and `--strict` fails the run. Export those fills as PNGs and use raster sprites.

**A gradient fill is a raster.** Linear, radial and elliptical fills are evaluated per texel, so the fill softens under extreme magnification while the silhouette's edge stays exact. Nothing to do; gradients upscale almost invisibly.

## Paths

**A path gradient is laid out over the content box only.** SVG's `gradientUnits` and `gradientTransform` have no equivalent. Size the box to the shape, or shade with a vector sprite.

**A translucent path rebuilds more slowly than an opaque one.** Its stroke is unioned before it is drawn, which takes around 0.1 to 1 ms each time `d` or a property changes on a long, curvy path. One gauge updating every frame is fine, but dozens of translucent paths changing at once are not. `opacity` below 1 counts as translucent. Use an opaque colour on paths that change often. Its antialiased edge also has a few pixels slightly brighter than the rest, where pieces of the stroke meet at its outline.

## Accessibility

**World and marker documents reach only the game's own reader.** `UFolioWorldDocument` and `UFolioMarkerDocument` have no widget tree for NVDA or a console narrator; screen documents do. The review cursor still reads them and `folio.Accessibility.Dump` lists them; for a terminal the player uses, put its interface on a screen document while in use.

**Roles are limited to what the platform layer has.** To a platform screen reader a heading reads as text, a region as a pane and a progress bar as a read-only slider. The game's own reader announces headings and table columns properly; the platform half needs engine work on `EAccessibleWidgetType`.

**The macOS and Linux voices have not been run.** `SetScreenReader` speaks through AVSpeechSynthesizer on macOS and speech-dispatcher on Linux, but neither back end has been compiled on its platform or heard. Check both before relying on them, and report what you find. On a console, `SetScreenReader` reports unavailable: use the platform narrator, or write an `ISpeechBackend` (six functions) against the platform's speech API and install it with `Folio::FSpeech::SetBackend`.

**Text scale reaches `rem` and nothing else.** Rules in `dp` or `px` stay where they are. Size your type in `rem` against one `dp` root as the shipped theme does, and run `uipreview --text-scale 1.5 --a11y` to list text that could not move.

**Reduced motion cannot reach motion that is drawn.** It stops transitions, animations and smooth scroll, but not a video, a render-target surface or anything a game writes from its own tick. Read `IsReducedMotionOn` in anything you drive per frame (`UFolioHudMotion` already does); a typing `<text>` has its own [text speed](presentation_settings.md#text-speed) setting.

**An exit on a `data-for` row animates the last row.** `data-for` has no keys, so removing an item from the middle shifts the rows below it up at once, and the last row plays the exit. Exits look right on lists that grow and shrink at the end.

**Siblings close up at once after an exit.** An element playing its `exit-animation` keeps its layout box until it has gone, and then the elements around it move into the space in one frame. Animating the gap closed would mean animating `height`, which costs a layout each frame.

**A shown element does not replay its entry.** `animation` restarts only when the property changes, so an element that `data-if` hides and shows again appears in its finished state. Put the entry `animation` on a class that the game sets each time it shows the element.

**Reduced motion stops transition-completed events.** No transition starts, so no `transitionend` arrives. Sequence off a timer, an animation-completed callback or an explicit call instead.

**Announcement pacing is an estimate.** A platform reader never says when it finished a line, so Folio spaces `folio-announce` and `Announce` lines by their length at `folio.Accessibility.AnnounceRate`. A player reading slower than that can still be cut off, and one reading faster waits. Unreal's `MakeAccessibleAnnouncement` reaches readers only on Windows, Mac and iOS, so never use an announcement for something the player cannot get any other way.

**The accessibility walk covers the whole document, ten times a second.** A changed document is walked in full, at a cost proportional to its size, and nothing is walked while nobody is listening. Measure a large screen under a reader with `stat Folio` (*Accessibility walk*); `folio.Accessibility.WalkInterval` sets the rate.

**The flash check sees only what the preview renders.** `--flash-check` measures by area as WCAG defines it, but not the scene, a video or a shader on its own clock, and its ten-degree field is scaled to the capture size rather than to a real screen and viewing distance. Judge anything near the threshold by eye as well; see **[accessibility](accessibility.md#flashing)**.

## Engine integration

**macOS and Linux are beta, and `uipreview` is untested there.** The plugin is enabled and builds on both but is not tested there by the author. `uipreview` has Linux and macOS code and [Linux build steps](building.md#linux-cloud-sessions-ci), but nobody checks a build on either between releases. Report rough edges; use [Folio Studio](studio.md), which runs on all three.

**A dedicated server builds Folio with nothing to draw.** Server targets leave FreeType out, as Slate does, and RmlUi is never started, so every document stays empty. Game code that uses Folio builds for the server unchanged; nothing needs moving into a client-only module.

**Stereo has not been run on a headset.** World documents draw correctly in both views under plain and instanced stereo with `-emulatestereo`. Check on your headset before relying on it.

**Mock data does not hot reload in the engine.** A change to `UI/mock/<model>.json` is not picked up by a running game. Reopen the document; Studio and `uipreview` do reload it.

**Surface mode is softer than the other draw modes.** It resolves the document at its render target's resolution rather than at final pixels. Use `After Tonemap` unless you need `backdrop-filter` or non-planar geometry, and raise `Max Surface Scale` past 2 for a surface the player walks up to; see **[documents in the world](world_documents.md#if-it-looks-wrong)**.

**The marker component has not been profiled.** Each `UFolioMarkerDocument` is one document and one context; idle ones skip their update, animating ones each lay out every frame. Measure with `stat Folio` before designing around a number; see **[performance](performance_profiling.md)**.

## Authoring

**The debugger takes the mouse while it is visible.** `folio.Debugger` forces its host canvas interactive, so firing and looking stop, and the log says so. Hide it or run `folio.Debugger off`.

**Baking is not automatic.** `msdfbake` does not watch its source art. Re-run it after changing an SVG or a font, then `folio.ReloadTextures` to pick up the new atlas without reopening the document.

**[Folio Studio](studio.md) does not edit everything visually.** It still shows and inspects these; edit them as follows:

- **An element from a template** (`<body template="...">`): edit the template's own file.
- **A row of a `data-for`**: every row edits the one element written in the markup.
- **`@keyframes`, `@spritesheet` and transitions**: edit them as text in Code; they preview live.
- **Rules Folio ships**: never edited; a change is written as an override in your own rule.

**Studio's renderer differs where a blur reaches the edge of the screen.** A blur sampling past the viewport, such as a full-screen inset `box-shadow`, differs by up to 14 levels out of 255 on a few edge pixels; everything else matches `uipreview` within two levels and layout is unaffected. Judge such blurs in the engine.

**Studio's zoom draws at another resolution.** Lengths in `dp` and `rem` scale with zoom and `px` does not, and past sixteen million pixels (about 2.8x for 1920x1080) the canvas stretches and softens. Judge a `px`-based layout at 100%.

**Studio is developed on Windows.** It builds for macOS and Linux but is not regularly run there, terminal panel included. Treat it as beta on those platforms.

## Where to go next

- **[UI_CONVENTIONS.md](../UI_CONVENTIONS.md)**: the complete list of what works.
- **[Testing a document](testing_a_document.md)**: the checks that catch most of what is catchable.
