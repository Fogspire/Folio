# Animation

Hover states, pulses, entries and exits, written in the stylesheet with no animation code.
![A header cutting in with a keyframe animation](https://github.com/user-attachments/assets/1a730508-cbdb-4a50-b6aa-4a2e3fa4ed5d)

`transition` reacts to a state change; `@keyframes` with `animation` drives itself.

```css
.btn        { transition: background-color 0.12s cubic-out, transform 0.12s cubic-out; }
.btn:hover  { background-color: #2b2b36; }
.btn:active { transform: scale(0.97); }
```

`transition` fires **only when a class or pseudo-class changes**, unless its timing is a [spring](#springs). For continuous motion use keyframes.

```css
@keyframes pulse {
	from { opacity: 0.4; }
	50%  { opacity: 1.0; }
	to   { opacity: 0.4; }
}

.alert { animation: 1.2s cubic-in-out infinite pulse; }
```

## Traps

Each parses cleanly and then misbehaves, mostly with no warning.

**Times are seconds, and `ms` does not exist.** `transition: opacity 120ms` reads `120` as a *reverse adjustment factor* and the transition ends up with no duration. Write `0.12s`.

**The easing names are RmlUi's, not CSS's.** No `ease`, `ease-in`, `ease-out`, `ease-in-out`, `linear`, `step-*` or `cubic-bezier()`. A misspelled easing name is read as a property name, which silently produces a transition that never fires.

The set is `<family>-in`, `<family>-out` or `<family>-in-out` for each of:

`back` `bounce` `circular` `cubic` `elastic` `exponential` `linear` `quadratic` `quartic` `quintic` `sine`

The everyday ones: **`cubic-out`** for something arriving, **`cubic-in`** for something leaving, and `cubic-in-out` for something moving between two places. `spring(stiffness, damping)` takes arguments. See [springs](#springs).

**3D transforms work.** `perspective()` (or the `perspective` property on the parent) with `rotateX`, `rotateY` and `translateZ` tilts an element like a card in space: `transform: perspective(400dp) rotateY(-30deg)`. The renderer projects a tilted element point by point on the CPU, so a large one tilted steeply costs more; a panel or a card is cheap.

**To animate a tilt, put the perspective on the parent.** A `perspective()` inside a transform that a `transition` or `@keyframes` interpolates makes RmlUi interpolate the whole matrix decomposed, which flings the element across the screen mid-animation or leaves it invisible. Give the parent `perspective: 1800dp` (and `perspective-origin` if the vanishing point should not be its centre) and animate only `rotateY(...)` and friends on the child. A static `perspective()` that never animates is fine. The parent's perspective reaches its direct children only.

**`opacity` on an element with overlapping children fades wrong, and the middle of the fade is the only place it shows.** RCSS inherits `opacity`, unlike CSS, and every descendant draws with it on its own rather than the subtree being composited as one image. Overlapping quads accumulate instead of blending, and a light panel over a dark shadow blows out to white halfway through. Both ends look right: the symptom is a flash partway through an entry animation.

**A child's own `opacity` replaces its parent's.** The two are not multiplied. A parent at `opacity: 0` hides only the children that set no opacity of their own, and one that animates its own keeps drawing after the parent has faded out. Hide a group with `visibility` or `display`.

```css
/* A card that is a plate over a shadow. This flashes white as it arrives. */
@keyframes card-in {
	from { transform: translateY(28dp) scale(0.94); opacity: 0; }
	to   { transform: translateY(0dp) scale(1); opacity: 1; }
}

/* Move it instead, and let the elements keep their own alpha. */
@keyframes card-in {
	from { transform: translateY(28dp) scale(0.94); }
	to   { transform: translateY(0dp) scale(1); }
}
```

Put opacity on a single leaf element, or animate `transform` alone. Fading a group *as one image* means compositing it with a `filter`, which costs a render target.

A property carrying both a transition and an animation is a related trap: a transition is an animation here, so one of the two is dropped. The log says `Could not animate property 'opacity' on element` and names neither rule.

**A percentage inside an animated `transform` resolves once, when the animation starts, and on a document's initial style that is before the first layout.** The element has no box yet, so `translateY(100%)` resolves against a height of zero, both ends of the keyframe become `translateY(0px)`, and the animation runs forever without moving anything. Nothing is logged, so it reads as the animation not being applied.

```css
/* Never moves. */
@keyframes scroll { from { transform: translateY(0%); } to { transform: translateY(100%); } }

/* Moves. */
@keyframes scroll { from { transform: translateY(0dp); } to { transform: translateY(1200dp); } }
```

Write the distance in `dp`. A percentage is only safe on an animation that starts after the first layout (one driven by a class the game adds), and it is not worth the distinction. `transition` is unaffected: it starts from a state change, by which point the element has a box.

## Cheap to animate

**Animate `transform`, `opacity`, `color`, `background-color`, `border-color` and `filter`.** None of them triggers reflow.

**Never animate `width`, `height`, `margin`, `padding`, `top`/`right`/`bottom`/`left`, `font-size` or `line-height`.** Each triggers layout, every frame, for every animating element. A HUD doing this is measurably slower than the UMG it replaced.

Substitutions:

| Instead of | Use |
|---|---|
| animating `width` | `transform: scaleX()` on an element with a fixed box |
| animating `left` | `transform: translateX()` |
| animating `height` to reveal | `transform: scaleY()`, or `max-height` on a fixed box, or opacity |

A health bar's fill is the exception: it wants `width`, because the bar has to end where the value says rather than being squashed. One bar is fine. Thirty animating nameplates is thirty layouts a frame; see **[markers](markers.md)**.

**`transition: all 0.12s` is legal and wrong.** It transitions the layout properties too. Name the properties.

## Driving animation from game state

A curve transition fires on a class change, and `data-class-*` changes a class from a bound value:

```html
<div class="bar-fill" data-class-critical="Health &lt; 20"></div>
```

```css
.bar-fill          { transition: background-color 0.3s cubic-out; }
.bar-fill.critical { background-color: #e06c75; }
```

A value bound with `data-style-*` changes no class, so only a [spring](#springs) animates it. See **[data binding](data_binding.md)**.

## Springs

A spring follows a value that keeps changing, such as a bar tracking health or a HUD trailing the camera, and keeps its speed when the value changes again before it settles.

```html
<div class="fill" data-style-width="Health + '%'"></div>
```

```css
.fill { transition: width spring(300, 26); }
```

`spring(stiffness, damping)` takes an optional third number, the mass, which defaults to 1. The spring decides how long it runs. A duration you write squeezes or stretches the same motion to fit.

A spring transition also follows values set by `data-style-*` or by `SetProperty` from code, which a curve transition ignores. Set a new target each frame and the element chases it.

Tuning:

| | |
|---|---|
| `spring(300, 26)` | Quick and firm. Bars and readouts. |
| `spring(170, 12)` | Overshoots a little and settles. Things with weight. |
| `spring(120, 10)` | Loose and slow. A HUD trailing a turn. |

More stiffness is faster. Less damping overshoots more. With mass 1, damping of `2 * sqrt(stiffness)` is the fastest motion that does not overshoot.

A spring works as an easing in `animation` too: `animation: spring(260, 14) pop;` plays the spring's motion over each keyframe step, for as long as the spring takes. With a duration, `animation: 0.25s spring(260, 14) pop;`, it plays the same curve in that time.

## Sequencing

`animation-stagger` delays each element's animation by its place among the siblings that start with it:

```css
.row { animation: 0.3s cubic-out enter; animation-stagger: 0.06s; }
```

The first row starts at once, the second after `0.06s` and the third after `0.12s`. It works on `data-for` rows and on transitions too.

- **Only siblings starting together count.** A row added to a list later starts at once, and so does a hover.
- **Siblings without `animation-stagger`, or hidden, are skipped.** A heading above the list does not take a slot.
- **A second time caps the delay**: `animation-stagger: 0.06s 0.4s` means no row waits more than `0.4s`, however long the list.
- **A row waiting its turn shows its first keyframe.**
- **Exits run last to first.** A list leaves the way it arrived, backwards.

For a sequence that reacts (open, wait for the animation, hold, close, but not while locked), use a **[state machine](state_machines.md)**. It puts `folio-state` and classes on the element at each step, and the stylesheet animates them as above.

## Animating something out

`exit-animation` plays when an element goes away, and the element goes once it ends:

```css
@keyframes leave { to { transform: translateY(40dp) scale(0.6); opacity: 0; } }
.toast { exit-animation: 0.3s cubic-in leave; }
```

It plays when:

- the element gets `display: none`, from `data-if`, a class or code
- a `data-for` list gets shorter, on the rows past its new end
- code removes it with `Element::RemoveChildAfterExit` (`RemoveChild` removes it at once)
- its document is hidden or closed with `ElementDocument::Hide` or `Close`. The elements in it with an `exit-animation` play theirs, and the document goes when the last one ends.

To take a whole screen away with its exits, call **Hide Document** on the Folio widget instead of Remove from Parent. Tick *Remove When Hidden* to remove the widget once the last exit ends, or bind **On Document Hidden**. **Show Document** brings it back and cancels any exit still playing.

Meanwhile the element keeps its place in the layout, and the elements around it close up when it has gone. It takes no clicks, and its `animationend` fires before it goes. It ends on its last keyframe, then goes back to its normal style once it is hidden.

**Bring it back before the end and the exit stops.** `data-if` turning true or the class coming off shows the element again straight away, in its normal style. A `data-for` list growing again drops the rows still leaving.

**`data-for` has no keys.** Removing the third of five items shifts the data up a row and removes the last row. The last row animates out. An exit on a `data-for` row reads right for lists that grow and shrink at the end.

`folio-close` and `folio-drop` animate with the `folio-closing` class. See **[drag, drop and resize](drag_and_resize.md)**. A `folio-close` on an element with an `exit-animation` and no `folio-closing` animation plays the exit, because the close sets `display: none`.

**[Reduced motion](presentation_settings.md#reduced-motion) turns springs, staggers and exits off** along with other transitions and animations: values jump to their targets, and elements leave at once.

## Checking it

`uipreview` renders live and re-runs on save. `--frames` controls how many frames settle before a capture, so the middle of an entry animation screenshots reproducibly.

**In [Folio Studio](studio.md), open the Timeline** (`Ctrl+Shift+T`). Play it from the first frame, or drag to any moment, to see an entry animation that otherwise finishes before you look.

Under the timeline, each animation and transition on the document's elements has a row. Drag a key to change its percentage, drag a bar to change the delay or its right edge to change the length, pick an easing from the row's menu, or click a key to edit its values. Each change is written to the `@keyframes`, `animation` or `transition` it came from, and only that part of the line changes.

On the command line, for a diff or a bug report:

```bash
./bin/win64/uipreview.exe UI/screens/menu.rml --root . --filmstrip out/ --filmstrip-frames 30 --dt 33.3
```

One PNG per frame, plus a `filmstrip.json` naming them and the step between them. Time is simulated and fixed-step, so the same command always produces the same frames: `--dt` is the sampling interval, not the game's frame rate.

To check an exit or a spring changing course, script the state changes. `data:<file>` assigns the data model from a JSON file next to the document, and `hide` and `show` hide and show the document:

```bash
./bin/win64/uipreview.exe UI/screens/hud.rml --root . --data UI/mock/hud.json --keys "data:hud_hurt.json,wait:3,wait:3,wait:3" --shot-each out/
```

Each step also prints `next=`, the time until the document next needs an update. It reads `never` once the motion has settled.

A document that never idles is usually one element still transitioning something invisible. Find it with `folio.Invalidation.Trace`; see **[performance](performance_profiling.md)**.

## Where to go next

- **[A HUD that responds to the camera](hud_motion.md)**: a component that drives a spring from the camera and the player's movement.
- **[Flipbooks](flipbook.md)**: frame-by-frame animation from a sheet.
- **[Drag, drop and resize](drag_and_resize.md)**: `folio-closing` and animated removal.
- **[Data binding](data_binding.md)**: driving classes from gameplay.
- **[Performance and profiling](performance_profiling.md)**: when the animation is the cost.
- **[UI_CONVENTIONS.md](../UI_CONVENTIONS.md)** §4: the full reference.
