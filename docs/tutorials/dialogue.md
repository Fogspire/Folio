# A dialogue system

A speaker, a line that types itself out, and replies. The line is game data with a writer's markup in it, and the names in it come from a table the game shares.

![A line of dialogue typing itself out under the speaker's name, then four replies with one locked](images/dialogue.gif)

Working version: [`rcss/recipes/dialogue.rml`](../../rcss/recipes/dialogue.rml). Open it in Studio from **Library > Recipes**.

---

## 1. The split

Two kinds of thing reach the box by different routes:

| | |
|---|---|
| The **line** | `<text>` + `SetElementMarkup`. It has markup in it, and a binding renders a string. |
| Everything else | A view model with the speaker, the replies and whether the box is up. |

Getting it backwards is the one mistake to avoid: `{{ Line }}` in a binding prints the braces.

## 2. The document

```html
<text id="line" class="dialogue-line" data-noloc>Placeholder, for Studio.</text>
```

```css
.dialogue-line { reveal: typewriter; reveal-rate: 50; reveal-punctuation: 0.16; }
```

In a game the line is `data-noloc`, because it is game text, translated with the asset it came from. Author a placeholder anyway. The game overwrites it, and without it the screen cannot be previewed. The recipe's line has a `data-loc` key instead, because it is an authored sample.

Each reply has an id so focus can name one. A locked reply is `disabled`, so navigation skips it.

```html
<div class="dialogue-reply" autofocus data-for="r : Replies" data-attr-id="'reply-' + it_index"
	data-attrif-disabled="r.bLocked" data-event-click="Select(it_index)">{{ r.Text }}</div>
```

The recipe's model is `Speaker` and `Replies`, each reply with `Text`, `bSeen`, `bLocked` and `Hint`. A reply the player has asked before is drawn quieter, and a locked one shows its `Hint`. Leave `Replies` empty while the line only needs a press to continue.

A continue prompt needs no code, because `<text>` sets a class on itself when the line has finished.

```css
.dialogue-line.is-revealed ~ .dialogue-foot .dialogue-continue { opacity: 1; }
```

## 3. The terms

One file per group of names. Markup reaches them as `{tag:Place.MountainTemple}`.

```
# UI/terms/places.terms
@class term

Place.MountainTemple = Mountain Temple
```

A name is written once and translated once, and the lines that use it agree. `@class` makes a place read as a place without restating it at each use.

**A game that already holds its names** (a data asset, a table of `FText`) mirrors them into the file and marks it `@external`. The gather skips those strings, and the game pushes the real text in.

```cpp
Folio::SetTermText(TEXT("Place.MountainTemple"), Name);
```

Do that on `Folio::OnTermsLoaded()`, not once at startup. A reload re-reads the files and drops what was pushed.

## 4. The widget

Write each line as it arrives, and report the reveal:

```cpp
Document->SetElementMarkup(TEXT("line"), Line.ToString());
```

```cpp
Document->OnTextRevealed.AddDynamic(this, &UMyDialogue::HandleLineRevealed);
```

`SkipElementReveal` is the skip button. `OnTextRevealed` fires for a skipped line too, so a conversation that waits on it has one path out.

**A line written before the document exists is dropped.** The widget is usually pushed and asked for its first line in the same breath, before the canvas has built the document. `SetElementMarkup` returns false, so hold the line and try again next tick.

## 5. What it costs

A revealing line rebuilds its glyph mesh each frame until it lands. That's fine for a box, but not for a screen of them.

## See also

- **[Rich text, terms and the typewriter](../rich_text.md)** - the grammar, the properties and the limits.
- **[Localisation](../localization.md)** - the gather, the translator brief, `--check-po`.
