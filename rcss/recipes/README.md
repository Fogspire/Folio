# Recipes

Complete documents to copy, not components to link.

Copy one into your own `UI/screens/`, change the strings and the ids, and delete what you do not need. Nothing links them at runtime.

| | |
|---|---|
| `main_menu.rml` | Title, one navigable stack, a build stamp |
| `pause.rml` | A card over a scrim, Resume first |
| `confirm.rml` | A destructive confirmation, with the safe action focused |
| `dialogue.rml` | A line that types itself out, with emphasis, a shared place name and a continue prompt |
| `nameplate.rml` | A marker document: a plate above a head, laid out at the component's Size |
| `compass.rml` | A heading strip with objective pips and a readout, wrapping past north |
| `subtitles.rml` | Close captions: a stack of spoken lines, newest bright, each on its own clock |
| `prompts.rml` | Every drawn glyph the library ships |
| `bindings.rml` | A rebinding list over `UFolioInputBindings` |
| `circle.rml` | Circles, rings, capsules - and why a bordered box is not one |
| `stamina_wheel.rml` | Stamina represented on a wheel, with partial, extra and temporary wheels. See [the tutorial](../../docs/tutorials/stamina_wheel.md) |
| `skill_tree.rml` | Skills on a grid joined by lines, a points total and a pane for the focused skill. See [the tutorial](../../docs/tutorials/skill_tree.md) |

Each one is rendered under `--strict` before it is committed, so a copied recipe starts clean.

What they demonstrate, worth keeping when everything visible changes:

- **One navigation axis per screen.** A `.btn-stack` navigates vertically and drops left and right, so a pad cannot get stuck against a neighbour that happens to sit beside the menu.
- **Something is focused on arrival.** A fresh document focuses nothing, and the first direction press then finds the first tabbable element in document order, which for a dialog is the content behind it. `autofocus` is what makes a screen reachable on a controller.
- **The safe action is the focused one.** A player mashing confirm should cancel, not delete.
- **`data-loc` on every string**, so a screen can be translated.
- **Its own classes start with its file name.** `stamina_wheel.rml` owns `.stamina-wheel` and `.stamina-wheel-*`, so a copied recipe never shares a class with the component library and neither restyles the other. A library class is restyled only inside one of the recipe's own elements, as in `.bindings-bind .pg`. Keep the prefix when you copy a recipe, or swap it for your screen's. `scripts/check_recipes.sh` fails a recipe that breaks either rule.
- **No literal colours.** Everything comes from the theme, so a recipe follows `folio.Theme` like the rest of the library.
