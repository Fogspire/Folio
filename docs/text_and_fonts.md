# Text and fonts

Sharp text at any size, under `transform: scale`, at 4K and at any DPI, in your own fonts, with outlines, glows and shadows.

![One face from 10 dp to 96 dp, sharp at every size](images/text_and_fonts.png)

Glyphs are distance fields, so one atlas per face serves 13dp and 96dp alike. Small body text is drawn from hinted bitmaps instead, and Hebrew, Arabic and mixed-direction paragraphs lay out in the right order.

## Getting a face

`font-family` accepts **one** family only, with no fallback stack. The host registers faces, or a stylesheet declares them with `@font-face`.

Folio bundles Inter and Roboto Mono, so `font-family: Inter` works in a new project with no setup. A game adds its own by dropping files in `UI/fonts/`; the preview takes `--font <path>`.

```css
body { font-family: Inter; font-size: 16dp; }
.code { font-family: Roboto Mono; }
```

A family name is one Folio registered, not a filename. The faces come from the first of these that has any: `--font`, the game's `UI/fonts/`, the plugin's bundled faces, the engine's Roboto. They are alternatives, not a stack.

**The bundled two are a floor, not the palette.** [fonts.google.com](https://fonts.google.com) is an open-licensed library: fetch the `.ttf`, put it in `UI/fonts/`, ship the licence beside it.

### `@font-face`

```css
@font-face { font-family: "Hand"; src: url(fonts/hand.ttf); }
@font-face { font-family: "Hand"; src: url(fonts/hand-bold.ttf); font-weight: bold; }
@font-face { font-family: "Display"; src: url(fonts/display-variable.ttf); font-weight: 100 900; }
```

`src` resolves against the stylesheet. `font-weight` takes `normal`, `bold`, 1 to 1000, or a range for a variable file. `font-style` takes `normal` or `italic`.

Faces are global, not per document: the first declaration of a family, style and weight is the one every document gets, for as long as the game runs.

## Weight

```css
.light  { font-weight: 300; }
.body   { font-weight: normal; }   /* 400 */
.strong { font-weight: 600; }
.heavy  { font-weight: bold; }     /* 700 */
```

On a variable face any value in 1-1000 drives the `wght` axis directly rather than snapping to the nearest cut. Values are quantised in steps of 50, so `375` and `425` are distinct instances and `375` and `380` are not.

`bolder` and `lighter` do not exist.

`opsz`, where a face has it, is driven automatically from the size in dp. Other axes (`wdth` and anything custom) are pinned at registration and reached by family name:

```cpp
// On the font engine, which the module owns. Style and the pinned axes are both explicit, because a
// family is what RCSS can name and everything else has to be baked into one.
FFolioModule::Get().GetFontEngine()->RegisterVariableFace(
    "<path>", "Inter Condensed", Rml::Style::FontStyle::Normal, {{"wdth", 75.0f}});
```

```css
.narrow { font-family: Inter Condensed; }
```

## Small text

Text set at 18 physical pixels or less is drawn from FreeType's hinted bitmaps, so 12-14dp body text has even stems and crisp x-heights on a 1080p or 1440p display. Larger text uses distance fields. Nothing reflows when a size crosses the line, because both kinds lay out with the same advances.

Hinted text is only used where it is drawn one pixel to one pixel. These stay on distance fields at every size:

- text under a `transform`, including one that is animating;
- text with an `outline`, `glow`, `blur` or `fill-image` effect (a plain `shadow` stays hinted, as a second copy of the bitmap);
- a revealing `<text>` with a `reveal-rise`, while it types;
- text in a world document drawn in the scene or after the tonemapper (a `Surface` document is hinted);
- text with `text-rendering: geometricPrecision`, which you can set on anything you are about to scale.

The size limit is `folio.Font.HintBelow` in the engine and `--hint-below` in the preview. `0` turns hinting off.

Advances come from the unhinted outlines and add up in fractional pixels, so a paragraph breaks into the same lines at dp ratio 1 and 2. `opsz` follows the size in dp, not on the screen, for the same reason. `--a11y` still treats 12dp as a hard floor; see **[accessibility](accessibility.md)**.

## Font effects

Four, and the only way to get a text shadow.

```css
.title  { font-effect: outline(2dp #000000); }
.glow   { font-effect: glow(3dp #f0c674); }
.drop   { font-effect: shadow(2dp 2dp #000000a0); }
.soft   { font-effect: blur(4dp #ffffff40); }
```

All four read the field's true-distance channel, so each costs one more quad per glyph and no atlas.

Widths and offsets take `dp`, `px` or `em`. `dp` keeps its proportion to the text at every UI scale; `px` stays the same number of pixels.

**Their reach is bounded in em, not pixels**: 0.104em at the default atlas settings. `outline(2px)` is a twentieth of an em on 40dp text and well inside it; on 13dp text it is a sixth of an em and gets clamped. Size an effect against the text it decorates.

## Textured text

`fill-image` fills the glyphs with a pattern instead of a flat colour:

```css
.crt { font-effect: fill-image("/UI/art/scanlines.png" 4dp); }
```

A path, a tile size, and an optional colour the pattern is multiplied by. Where the pattern is transparent the flat `color` shows through, so the two compose.

## Shaping

Text is shaped with HarfBuzz: ligatures, contextual forms, attached combining marks, and the GPOS kerning a modern face ships, which a reader of the old `kern` table misses.

Shaping is always on. The one control is `font-kerning: none`, which switches off the `kern` feature and leaves everything else.

A string is cut into runs of one direction, one script and one face, and each run is shaped with the characters around it as context. Punctuation, digits and combining marks go with the text around them, brackets take the script of what they enclose, and an Arabic word split between two elements still joins across the split.

`folio.Font.Shaping 0` (or `uipreview --simple-shaping`) drops back to one glyph per codepoint with legacy kerning, which is what a build without HarfBuzz does. It exists for metrics diffs; text reflows when it changes.

## Text properties

`font` `font-family` `font-size` `font-style` `font-weight` `font-kerning` · `font-effect` · `text-align` `text-decoration` `text-transform` `text-overflow` · `letter-spacing` `line-height` · `white-space` `word-break`.

- **`line-height` has no `normal`.** Always give a number, length or percentage.
- **`font-style` has no `oblique`.**
- **`text-overflow` takes `clip`, `ellipsis`, or a string** to use in place of the ellipsis.
- `white-space`: `normal`, `pre`, `nowrap`, `pre-wrap`, `pre-line`. `word-break`: `normal`, `break-all`, `break-word`.
- **`text-align`** takes `start` and `end` as well as `left`, `right` and `center`. `start` is the default, so a right-to-left paragraph lines up on the right.
- **`text-rendering`**: `auto` or `geometricPrecision`. The second keeps text on distance fields at every size.

## Right-to-left and mixed text

![A hacking HUD switching from English to Arabic, its panels and dialogue choices laid out right to left](images/rtl_switch.gif)

Set the direction on the element that holds the paragraph:

```html
<p dir="rtl">שלום עולם! יש לי 3 תפוחים.</p>
<p dir="auto">مرحبا, this starts in Arabic.</p>
```

```css
.hebrew { direction: rtl; }
```

`dir` takes `ltr`, `rtl` or `auto`, and the `direction` property takes the same. A right-to-left line too long for its box overflows on the left, and `text-overflow: ellipsis` puts the ellipsis there. `auto` reads the first letter that has a direction, so a translated string lines up the way its language reads. Inside a paragraph the Unicode bidirectional algorithm orders the runs: a number or an English name in a Hebrew sentence reads left to right in its place, and brackets mirror.

An inline element with its own `dir` keeps its contents apart from the text around it, as in a browser. Use it for a player name or any value of unknown direction:

```html
<p dir="rtl">המשתמש <span dir="auto">{{ player_name }}</span> התחבר.</p>
```

A text input or textarea with `dir="rtl"` types right to left. The arrow keys move the caret the way they point, and backspace deletes the character before the caret in reading order.

Folio ships no Hebrew or Arabic face. Put one in `UI/fonts/` or declare it with `@font-face`; a character the paragraph's face lacks is drawn by any registered face that has it.

## Furigana and other ruby

![Japanese with furigana over the kanji, and Chinese with pinyin over the hanzi](images/ruby.png)

A reading above its base, such as furigana over kanji or pinyin over hanzi, is a `<ruby>` with the reading in an `<rt>`:

```html
<p><ruby>東京<rt>とうきょう</rt></ruby>の<ruby>空<rt>そら</rt></ruby>は<ruby>雨<rt>あめ</rt></ruby>が<ruby>降<rt>ふ</rt></ruby>っている。</p>
```

In a `<text>`, write it as `{ruby:とうきょう}東京{/}`, which a translator can add, move or leave out in the string. See [rich text](rich_text.md#the-grammar).

The reading is half the size of its base and centred over it. Style it with `rt`:

```css
rt { font-size: 0.45em; color: #8fcfe0; }
```

- A reading wider than its base widens the base's box, so the characters either side move apart.
- A line holding ruby grows to fit the reading. Give the paragraph a `line-height` of about 1.8 so every line is the same height.
- A screen reader reads the base and skips the reading.
- `<rb>` around the base is optional.

Folio ships no Japanese or Chinese face. Add one the same way as for Hebrew or Arabic.


## Baking and caching

Glyphs are generated on demand and cached to disk, so only the first run of a face pays for them. A glyph costs about 3 ms for each weight, and the glyphs of one string are spread over every core. 1,258 glyphs at one weight take about 0.25 s on 16 cores. `Tools/msdfbake font` pre-bakes a face for a packaged build.

Each weight, and each of the four optical-size steps of a face with an `opsz` axis, is a face of its own with its own fields, about 25 KB a glyph. Inter's Latin, Greek and Cyrillic at nine weights and every size is over a gigabyte, so keep the weights a game uses to the few it needs.

`folio.Font.Report` (or `uipreview --font-report`) prints which faces are loaded, their variation tuples, and what they cost in pages and glyphs.

## If it looks wrong

**A document shows no text at all.** RCSS's initial `font-family` is empty, so nothing renders until a family is named. Set `font-family` on `body`.

**Text set in `Inter` or `Roboto Mono` disappears after you add a font.** Once `UI/fonts/` has a face in it, the bundled two are not loaded. Put Inter in `UI/fonts/` too, or name your own family.

**An `@font-face` has no effect.** The first declaration of a family, style and weight wins for as long as the game runs; a later one naming a different file is ignored with a warning, which `--strict` fails on. A face the host registered first also wins. Give the new face its own family name.

**Small body text looks uneven.** It is on distance fields: it is bigger than `folio.Font.HintBelow`, or it is under a `transform` or an outline or glow. Run `folio.Font.Report`: `hinted=0` means nothing has been drawn hinted.

**Text goes soft or blocky while it scales.** It is hinted and something is scaling it outside a `transform`, such as a render target drawn larger. Give it `text-rendering: geometricPrecision`.

**Words wrap differently at another resolution.** At a ratio that is not a whole number, `font-size` rounds to a whole pixel, so a line can break elsewhere. Never size a container to fit its content exactly at one ratio; check two with `--dp-ratio`.

**Hebrew or Arabic shows as boxes.** No registered face has those letters. Add one; see [right-to-left and mixed text](#right-to-left-and-mixed-text).

**A right-to-left paragraph lines up on the left.** Something sets `text-align: left`. Use `start`.

**A number or name jumps to the wrong end of a right-to-left line.** It is a separate run, and the paragraph decides where it goes. Wrap a value of unknown direction in an element with `dir="auto"`.

**`text-shadow` does nothing.** It does not exist. Use `font-effect: shadow(...)`.

**An outline or glow is thinner than asked on small text, and widening it changes nothing.** Effects are capped at 0.104em, and an effect at three times the cap looks identical to one at the cap. The log says `a font effect reaches further than the field describes and was clamped to 0.104 em`. Size the effect to the text, use `filter: glow(...)` on the element for a wide halo (see [shader filters](shader_filters.md)), or raise `pxrange` when baking, at a quadratic cost in atlas area.

**`fill-image` cannot find a sprite.** It names a file, not a sprite: a font effect is built while the stylesheet is parsed and has no route to a spritesheet. Give it a path.

**The `fill-image` pattern stays still while the text scrolls.** The pattern is anchored to the screen, not to the text, so it is the wrong tool for anything meant to travel with the words.

**An outline, glow or shadow stays flat under `fill-image`.** It only textures the fill, as a front layer over the glyph.

**`fill-image` disappears inside a `filter`, a `mask-image` or an `opacity` on an ancestor.** Those paths bind one texture and the pattern is skipped.

**`text-align: justify` leaves the text at its start.** Justification is not implemented; the value parses and lays out as `start`.

**A screen holds more font pages than expected.** Run `folio.Font.Report` to catch one that instantiated nine weights.

## Where to go next

- **[Rich text and the typewriter](rich_text.md)**: emphasis inside a translatable line, names shared across the game, and text that types itself out.
- **[Vector art](vectors.md)**: the same distance fields, for icons.
- **[Localisation](localization.md)**: translated strings run about 40% longer; check with `--culture pseudo` before it matters.
- **[Accessibility](accessibility.md)**: the size floor and the contrast check.
- **[UI_CONVENTIONS.md](../UI_CONVENTIONS.md)** §6: the full reference.
