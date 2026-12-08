# Upgrading from 1.x to 2.0

Folio 2.0 changes how some existing documents look. Your markup and C++ still compile, but a screen can shift by a few pixels or wrap a line differently. Go through the list below, and check each screen in the engine after you upgrade.

## Before you start

If you use the [download](download.md), replace your `Plugins/Folio` folder with the 2.0 zip's contents. From a checkout, rebuild the RmlUi libraries with `./scripts/build_ue_libs.sh`, because 2.0 adds RmlUi patches and a new SheenBidi library under `Source/ThirdParty`. Then build your project as usual.

## What looks different

**`1fr` grid tracks grow to fit their content.** A long word or a wide item now widens its column instead of overflowing it, as in a browser. If you want equal columns whatever they hold, write `minmax(0, 1fr)`. See [layout](layout.md).

**Small text is hinted.** Text at 18 physical pixels or smaller is drawn from hinted bitmaps, so stems are sharper and line up with the pixel grid. To draw it from distance fields as before, set `folio.Font.HintBelow 0`, or give one element `text-rendering: geometricPrecision`. See [text and fonts](text_and_fonts.md).

**Lines can wrap at different words.** Glyph advances add up in fractional pixels, and a variable font's optical size follows the size in dp rather than in screen pixels. A line that barely fitted can now wrap, or the other way round. Don't size a box to fit its text exactly.

**`text-align` defaults to `start`.** Left-to-right text still aligns left. Right-to-left text now aligns right without being told to.

**Transformed boxes have sharper edges.** A rotated, skewed or scaled panel's edges are antialiased across one screen pixel. Before, they stepped or blurred.

**A screen document draws as one Slate element.** Folio records a screen's draws and draws them on the render thread, which takes most of its render thread cost away. Documents using `filter`, `backdrop-filter` or `mask-image`, and HDR output, still draw the way they did. If a screen looks different, set `folio.Paint.SingleElement 0` to compare. See [benchmarks](benchmarks.md).

**The preview's colour matches the engine.** `uipreview` and Studio now draw with Slate's colour pipeline, so antialiased edges, translucent colours and gradients look brighter than they did in the preview. If you compare screenshots against saved references, record them again. `--draw-mode after-tonemap` draws the way a world document drawn after the tonemapper looks.

## What behaves differently

**Confirm clicks when you let go.** Enter, Space and a gamepad's confirm button send `mousedown` when pressed and `click` when released, like a mouse. A handler that ran on key down now runs on release. Hold interactions now work with a pad.

**Reduced motion stops every animation.** Before, an animation on a more specific selector than the reduced-motion rule kept playing. Check any screen that relied on that.

**Mock data writes back with its types.** When a binding writes back to `UI/mock/*.json` data, a bool stays a bool and a number stays a number. Before, the preview turned them into text.

**A replaced document goes at once.** Loading a new document into a widget removes the old one without playing its `exit-animation`. To take a screen away with its exits, call **Hide Document** on the widget.

## Recipes

Recipe class names start with the recipe's file name, such as `.nameplate-bar` in `nameplate.rml`. A recipe you already copied into your game still works, because its class names don't change. If you copy one again, update any game code or stylesheet that names its classes.

## If something looks wrong

- **A grid column is too wide:** an item in it has a long word or a fixed width. Use `minmax(0, 1fr)` for that track.
- **A screen looks slightly different from 1.x:** set `folio.Paint.SingleElement 0` and compare. If that fixes it, report it with a screenshot of each.
- **Small text looks different:** set `folio.Font.HintBelow 0` to draw it from distance fields, and compare the two in the engine.
