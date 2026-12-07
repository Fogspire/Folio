# Recipes

Complete documents to copy, not components to link.

Copy one into your own `UI/screens/`, change the strings and the ids, and delete what you do not need. Nothing links them at runtime.

### Menus and screens

| | |
|---|---|
| `main_menu.rml` | A large title, an angled column of menu items over drifting motes, a select prompt and a build stamp |
| `pause.rml` | An angled panel at the side of a dimmed game, Resume first and Quit set apart |
| `confirm.rml` | A destructive confirmation over a blurred screen, with the safe action focused |
| `settings.rml` | Tabs of sliders, toggles, a dropdown and a segmented choice, with Apply, Revert and an unsaved-changes prompt. See [the tutorial](../../docs/tutorials/settings.md) |
| `bindings.rml` | A rebinding list over `UFolioInputBindings`, with press-a-key and key-in-use panels. See [the tutorial](../../docs/tutorials/keybinding.md) |
| `save_slots.rml` | Save and load slots with thumbnails and empty slots, confirming overwrite and delete with Keep focused. See [the tutorial](../../docs/tutorials/save_slots.md) |
| `shop.rml` | A vendor screen with Buy and Sell tabs, prices, coin, quantity, a can't-afford state and a confirmation. See [the tutorial](../../docs/tutorials/shop.md) |
| `toasts.rml` | Stacked notification toasts that slide in and out, each on its own clock, from a fixed pool. See [the tutorial](../../docs/tutorials/toasts.md) |
| `interact_prompt.rml` | A marker document showing the bound key and a verb, with a filling ring for hold interactions. See [the tutorial](../../docs/tutorials/interact_prompt.md) |
| `results_screen.rml` | An end-of-level results card: staggered stats, stamped stars, a new-best badge, skippable, with Continue focused. See [the tutorial](../../docs/tutorials/results_screen.md) |

### Shooters

| | |
|---|---|
| `crosshair.rml` | A shooter crosshair: lines that open with movement and firing error, a dot, weapon reticles, reload ticks, enemy and teammate cues, and hit, headshot and kill markers. See [the tutorial](../../docs/tutorials/crosshair.md) |
| `crosshair_settings.rml` | Crosshair customisation: hip and aiming profiles, per-weapon reticle choices, presets and a share code, over a live preview. See [the tutorial](../../docs/tutorials/crosshair_settings.md) |
| `weapon_wheel.rml` | A radial weapon picker drawn with paths: the picked segment pushed out, name and ammo in the hub. See [the tutorial](../../docs/tutorials/weapon_wheel.md) |
| `kill_feed.rml` | Eliminations newest on top, with weapon icon and headshot mark, on a fixed pool of slots. See [the tutorial](../../docs/tutorials/kill_feed.md) |
| `compass.rml` | A heading strip with objective pips that park at the ends with an arrow, wrapping past north |

### RPG and MMO

| | |
|---|---|
| `dialogue.rml` | A speaker, a line that types itself out, and replies with seen and locked states, or a continue prompt. See [the tutorial](../../docs/tutorials/dialogue.md) |
| `damage_numbers.rml` | Floating combat text: hits, crits, heals, damage taken and misses that pop, rise and fade. See [the tutorial](../../docs/tutorials/damage_numbers.md) |
| `action_bar.rml` | An ability bar: cooldown sweeps, charges, resource and range states, bound keys and a ready flash. See [the tutorial](../../docs/tutorials/action_bar.md) |
| `buffs.rml` | Buffs and debuffs told apart by shape, with duration sweeps, stacks and an expiry pulse. See [the tutorial](../../docs/tutorials/buffs.md) |
| `quest_tracker.rml` | Tracked quests and objectives with counts that pop, ticks, and quests that slide away. See [the tutorial](../../docs/tutorials/quest_tracker.md) |
| `item_tooltip.rml` | An inventory grid with an item card comparing against the equipped item. See [the tutorial](../../docs/tutorials/item_tooltip.md) |
| `party_frames.rml` | Party and raid frames: health, resource, role, incoming heals, dead, offline and out-of-range states, targeted by click or focus. See [the tutorial](../../docs/tutorials/party_frames.md) |
| `character_creator.rml` | Category tabs, sliders, colour swatches and presets beside a character preview. See [the tutorial](../../docs/tutorials/character_creator.md) |
| `skill_tree.rml` | Skills on a grid joined by lines, a points total and a pane for the focused skill. See [the tutorial](../../docs/tutorials/skill_tree.md) |
| `nameplate.rml` | A marker document: a name and health bar over a head, with hurt, critical and defeated states |

### Action and arcade

| | |
|---|---|
| `style_rank.rml` | A style meter: a letter grade with a draining bar, a slam on rank up and a knock-off on rank down. See [the tutorial](../../docs/tutorials/style_rank.md) |
| `score_combo.rml` | An arcade score that counts up, with a combo count, multiplier, timer bar and combo break. See [the tutorial](../../docs/tutorials/score_combo.md) |
| `boss_health.rml` | A boss bar with name, phase notches, a draining damage chunk and a phase-change flourish. See [the tutorial](../../docs/tutorials/boss_health.md) |
| `stamina_wheel.rml` | Stamina represented on a wheel, with partial, extra and temporary wheels. See [the tutorial](../../docs/tutorials/stamina_wheel.md) |

### Strategy and racing

| | |
|---|---|
| `minimap.rml` | A round minimap: a turning or north-up map under a mask, unit and objective icons, objectives clamped to the rim. See [the tutorial](../../docs/tutorials/minimap.md) |
| `resource_bar.rml` | A strategy resource bar: amounts, income per minute, floating deltas and a short-resource warning. See [the tutorial](../../docs/tutorials/resource_bar.md) |
| `build_menu.rml` | A build menu: categories, a cost and hotkey grid with locked items and their reasons, and a production queue. See [the tutorial](../../docs/tutorials/build_menu.md) |
| `unit_selection.rml` | A selection panel: one unit's details, or portraits with health grouped by type. See [the tutorial](../../docs/tutorials/unit_selection.md) |
| `speedometer.rml` | A racing speedometer and tachometer with a redline band, revs arc and shift flash. See [the tutorial](../../docs/tutorials/speedometer.md) |
| `race_hud.rml` | A race HUD: position, laps, lap times, a flashing split delta and a wrong-way warning. See [the tutorial](../../docs/tutorials/race_hud.md) |

### Survival

| | |
|---|---|
| `survival_vitals.rml` | Icon ring meters that show on change or when low and fade when steady. See [the tutorial](../../docs/tutorials/survival_vitals.md) |
| `crafting.rml` | A recipe list, have-and-need ingredients, a quantity slider and a hold-to-craft ring. See [the tutorial](../../docs/tutorials/crafting.md) |

### Building blocks

| | |
|---|---|
| `subtitles.rml` | Close captions: a stack of spoken lines, newest bright, each on its own clock |
| `prompts.rml` | Every drawn glyph the library ships |
| `circle.rml` | Circles, rings, capsules - and why a bordered box is not one |

Each one is rendered under `--strict` before it is committed, so a copied recipe starts clean.

What they demonstrate, worth keeping when everything visible changes:

- **One navigation axis per screen.** A `.btn-stack` navigates vertically and drops left and right, so a pad cannot get stuck against a neighbour that happens to sit beside the menu.
- **Something is focused on arrival.** A fresh document focuses nothing, and the first direction press then finds the first tabbable element in document order, which for a dialog is the content behind it. `autofocus` is what makes a screen reachable on a controller.
- **The safe action is the focused one.** A player mashing confirm should cancel, not delete.
- **`data-loc` on every string**, so a screen can be translated.
- **Its own classes start with its file name.** `stamina_wheel.rml` owns `.stamina-wheel` and `.stamina-wheel-*`, so a copied recipe never shares a class with the component library and neither restyles the other. A library class is restyled only inside one of the recipe's own elements, as in `.bindings-bind .pg`. Keep the prefix when you copy a recipe, or swap it for your screen's. `scripts/check_recipes.sh` fails a recipe that breaks either rule.
- **No literal colours.** Everything comes from the theme, so a recipe follows `folio.Theme` like the rest of the library.
