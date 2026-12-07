# A controls screen

The actions the player can rebind, the keys on each, and a press-any-key panel that catches the next key they press, including keys the game itself has bound. The screen is markup against a model Folio ships.

![The controls screen: each action with its category, its primary and secondary keys, and a reset on the row the player changed](images/keybinding.png)

The finished thing is `rcss/recipes/bindings.rml`. Copy it and change how it looks.

---

## 1. Where the bindings come from

**Enhanced Input's own user settings, and nowhere else.** `UEnhancedInputUserSettings` holds the player's key profile, saves it, and is what other systems already read. `UFolioInputBindings` is a view of that profile. There is no second table to reconcile on load, reset or patch:

```cpp
Bindings = NewObject<UFolioInputBindings>(this);
Bindings->Initialise(GetOwningLocalPlayer());

Document->BindViewModel(TEXT("bindings"), Bindings);
Document->LoadDocument(TEXT("UI/screens/controls.rml"));
```

`Bindings` is an array of rows. Each row has:

- the mapping name, and the action's display name and category
- the primary and secondary keys as text, and the engine slot for each
- whether the player has customised it

**An action only appears if it is player mappable.** That is a checkbox on the Input Action asset, or an override in the mapping context. A profile with nothing mappable produces an empty screen and a warning in the log saying so.

## 2. The list

```html
<div class="bindings-bind" data-for="row : Bindings">
    <div class="bindings-col-action">
        <div class="t-body c-text">{{ row.Action }}</div>
        <div class="t-small c-muted">{{ row.Category }}</div>
    </div>

    <div class="bindings-col-key bindings-slot c-sunken focusable"
        data-attr-folio-label="row.Action + ', primary'"
        data-event-click="Rebind(row.Mapping, row.PrimarySlot)">
        <span class="pg pg-key" data-if="row.PrimaryKey != ''">{{ row.PrimaryKey }}</span>
        <span class="pg pg-unbound" data-if="row.PrimaryKey == ''">&#8212;</span>
    </div>
    <!-- the secondary slot is the same with SecondaryKey and SecondarySlot -->

    <div class="bindings-col-reset">
        <button class="bindings-reset btn btn-ghost btn-small focusable" data-if="row.bCustomised"
            data-event-click="ResetBinding(row.Mapping)">Reset</button>
    </div>
</div>
```

**The slot is the control, and the keycap inside it is not.** The target is large, and the key columns have fixed widths so pressing down moves straight down a column.

**The keycap is the library's `pg-key`**, the same component a prompt uses. A rebind row and an in-game prompt for the same key then look identical. See **[input prompts](../input_prompts.md)**.

**An unbound slot is still a control.** `pg-unbound` draws an empty cap, because a row with a blank space in it gives the player nowhere to click to *add* a binding.

**Reset appears only on a customised row.** `bCustomised` comes from Enhanced Input. It moves only sideways, because down from it would skip to the next row that has one. **Reset all** at the bottom calls `ResetAll`.

## 3. Catching the key

`Rebind(mapping, slot)` starts listening. Pass the row's `PrimarySlot` or `SecondarySlot`, not 0 and 1. A row has the keyboard and the pad keys together, which means the column is not the engine slot, and writing to the wrong one replaces the other device's key.

While it waits, `bListening` is true and `Listening` names the action:

```html
<div class="bindings-over modal-scrim" data-class-bindings-on="bListening">
    <div class="modal modal-narrow bindings-listen">
        <div class="t-caption c-muted">Press a key for</div>
        <div class="t-title c-text">{{ Listening }}</div>
    </div>
</div>
```

The list behind gets `.is-inert` while either panel is up (`data-class-is-inert="bListening || bConflict"`), which takes it out of navigation.

**The capture is an input pre-processor, not a focused widget.** A focused widget never sees a gamepad face button, a mouse thumb button or a key the game has bound to crouch, or sees them after the game has acted. A pre-processor runs before any of it and takes the event.

Escape or the pad's view button cancels, because a player who has changed their mind needs one key that is never a binding. A key from the other device is swallowed and ignored, and a keyboard page never takes a pad button.

## 4. When the key is already taken

A key already on another action is not taken silently. The player confirms with `ConfirmConflict`:

```html
<div class="bindings-over modal-scrim" data-class-bindings-on="bConflict">
    <div class="modal modal-narrow">
        <div class="modal-title">{{ ConflictKey }} is already in use</div>
        <div class="modal-body">Bound to {{ ConflictWith }}</div>
        <div class="modal-actions">
            <button class="btn focusable" data-event-click="CancelRebind">Cancel</button>
            <button class="btn btn-primary focusable" data-event-click="ConfirmConflict">Rebind anyway</button>
        </div>
    </div>
</div>
```

`ConflictWith` is the *display names* of the actions already on that key. Confirming binds the key here as well, and the other action still has it. Cancel comes first in the document, and the first direction press after the panel opens focuses it.

## 5. The rest of the commands

| | |
|---|---|
| `Rebind(mapping, slot)` | Listen, then apply. |
| `CancelRebind()` | Stop listening, or dismiss the conflict warning. |
| `ConfirmConflict()` | Apply the key that was already taken. |
| `ClearBinding(mapping)` | This device's keys to nothing. |
| `ResetBinding(mapping)` | This device's keys back to the action's default. |
| `ResetAll()` | All actions, on this device. |

Each command applies and saves through Enhanced Input, then re-reads the profile, and the list shows what was stored. A mapping the engine refuses shows up as the row not changing, with the reason in the log.

## 6. What to check before shipping it

**Rebind something to a key the game uses.** The capture takes the event, and the game must not also act on it while the panel is up. If your pawn moves while you are choosing a key, something is registered ahead of Folio's pre-processor.

**Rebind with a gamepad.** The face buttons have to reach the panel. With CommonUI, an input config can take them first. See **[hosting a document](../hosting.md)**.

**Clear a binding, then look at the game's prompts.** A prompt for an unbound action should say it is unbound. `bBound` on a prompt is false, and the row can hide itself.

**Reset to default, and restart.** Reset writes through to the saved profile. If a restart brings the old binding back, the save did not happen, and the UI does not tell you.

## Where to go next

- **[Input prompts](../input_prompts.md)**: showing those bindings everywhere else in the game.
- **[Hosting a document](../hosting.md)**: focus, and what CommonUI does to it.
- **[Data binding](../data_binding.md)**: the model side, and why the commands take strings.
