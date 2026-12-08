# State machines

A state machine gives an element named states, inputs and the transitions between them. Entering a state writes `folio-state="<state>"` and the state's classes on the element, and your stylesheet animates the change with `transition` and `@keyframes`. You can write the machine as a small text file or draw it in Folio Studio.

![An RTS build panel whose unit buttons unlock, become affordable, build and finish, each one a state machine](images/state_machine_buttons.gif)

![A door machine in Studio's State Machine panel, its open state highlighted](images/studio_machine.png)

## Get it working

Save this as `UI/machines/door.fsm`:

```css
input open: trigger;
input close: trigger;
input locked: bool false;

state closed {
	on open -> opening if !locked;
	when locked -> jammed;
}

state jammed {
	class: jammed;
	when !locked -> closed;
}

state opening {
	on end -> open;
}

state open {
	after 4s -> closed;
	on close -> closed;
}
```

Attach it to an element, give the button a trigger to fire, and style the states:

```html
<div id="door" class="door" folio-machine="../machines/door.fsm"></div>
<button folio-fire="#door open">Open</button>
```

```css
.door { transition: transform 0.3s cubic-out; }
.door[folio-state=opening], .door[folio-state=open] { transform: translateX(200dp); }
.door.jammed { background-color: #d9534f; }
```

The path in `folio-machine` is relative to the document, as a `<link href>` is. Click the button and the door slides open, waits for its transition to finish, and slides back after four seconds.

To see it in Studio, open the document, then **View > Show State Machine**. The state it is in is outlined, **Fire** beside a trigger fires it, and a bool or number input can be changed there.

## If something is wrong

| What you see | What to do |
|---|---|
| A warning such as `door.fsm:7: there is no state 'opne' to go to` | Each mistake is reported at its file and line, in **Problems** in Studio and in the log in Unreal. The rest of the machine still runs. |
| `folio-fire` does nothing | It acts on the nearest element with `folio-machine` around it, or the one `#id` names. The warning says which it could not find. A state that has no `on` for that trigger ignores it, as a button pressed at the wrong moment is. |
| The state changes but the element does not move | The stylesheet has no rule for it. Write `[folio-state=name]` or the state's `class:` in a selector. |
| `on end` never leaves | It waits as long as the element's animations and transitions take, measured from the styles the state applies. An `on end` waits for the element itself unless it names a selector, so put the animation on that element, or write `on end .lid -> open;`. |
| An input bound from data is ignored | The attribute must be `folio-input-<name>`, so `data-attr-folio-input-locked="locked"`, and the name has to match an `input` in the machine. |
| An inline `<machine>` fails to parse | Inside markup, `<` must be written `&lt;` and `&&` must be written `and`. |

## Writing a machine

A machine is a file of `input` lines, `state` blocks and an optional `initial: <state>;`. Without `initial`, the first state is where it starts. Comments are `/* */`.

### Inputs

| Line | Starts as |
|---|---|
| `input locked: bool;` | `false`, or `input locked: bool true;` |
| `input speed: number 1;` | the number given, or 0 |
| `input mood: enum(calm, angry);` | the first value, or `enum(calm, angry) angry` |
| `input open: trigger;` | a trigger has no value: it is fired, and the state waiting for it reacts |

### Inside a state

| Line | Does |
|---|---|
| `on open -> opening;` | Goes to `opening` when `open` is fired. |
| `on end -> open;` | Goes once the element's animations and transitions have run. `on end .lid -> open;` waits for elements inside it that match the selector. |
| `after 1.5s -> idle;` | Goes after that long in the state. |
| `when locked -> jammed;` | Goes as soon as the condition is true. |
| `... if !locked` | Any of the first three can end in a condition. |
| `class: moving fast;` | Classes on the element while in the state. |
| `class .lid: raised;` | Classes on elements inside it that match the selector. |
| `announce: "Door locked";` | The screen reader says this on entering the state. Add `assertive` to cut in. A state without it is not announced. |
| `at: 320 40;` | Where Studio draws the state. The runtime ignores it. |

A `state * { }` block has transitions that any state can take, after its own.

Conditions compare inputs with `==`, `!=`, `<`, `<=`, `>` and `>=`. You can combine them with `!`, `&&` and `||` (or `not`, `and` and `or`) and brackets. A word that is not an input is a value, so `mood == angry` compares the enum.

Transitions are tried in the order they are written, and the first that applies is taken.

## Driving it from markup

| Attribute | On | Does |
|---|---|---|
| `folio-machine="path.fsm"` | the element | Runs the machine in that file on this element. |
| `folio-machine="door"` | the element | Runs the `<machine name="door">` written in the document. |
| `folio-machine=""` | the element | Runs the `<machine>` written inside the element. |
| `folio-input-<name>="value"` | the machine's element | Sets an input. Bind it with `data-attr-folio-input-<name>="expression"`. A trigger fires whenever its attribute's value changes. |
| `folio-fire="open"` | anything | Fires a trigger on click. Start with `#id` to name another element's machine, as in `folio-fire="#door open"`. |
| `folio-fire-mouseover`, `-mouseout`, `-focus`, `-blur` | anything | Fires a trigger on that event of this element. |
| `folio-set="locked=true"` | anything | Sets inputs on click. `locked=toggle` flips a bool. |

A small machine can be written in the document instead of a file:

```html
<div class="lamp" folio-machine="">
	<machine>
		state off { after 1s -> on; }
		state on { after 1s -> off; }
	</machine>
</div>
```

## Driving it from game code

A machine is named by the id of its element, or by its file's name when the element has no id.

```cpp
Widget->FireMachineTrigger(TEXT("door"), TEXT("open"));
Widget->SetMachineBool(TEXT("door"), TEXT("locked"), true);
FString State = Widget->GetMachineState(TEXT("door"));
```

`OnMachineStateChanged` is broadcast with the machine's name and the states it left and entered. `SetMachineNumber` and `SetMachineEnum` set the other input types. All of these are Blueprint nodes under **Folio | State Machine**. A `UFolioWorldDocument` runs machines through the same host, and C++ that has an `FFolioDocumentHost` can call the same functions on it.

## How it runs

- A machine steps after each document update. One with nothing to wait for asks for no update, so a settled screen idles. One waiting on `after` or `on end` asks for an update when that is due.
- Under reduced motion the theme switches transitions and animations off, so `on end` is taken at once.
- Saving the `.fsm` reloads it in the editor, in `uipreview` and in Studio, and each machine carries on from the state it was in. So does a document rebuilt from changed markup.
- `uipreview` steps machines on its fixed clock. `--filmstrip` writes the state of each machine for each frame into `filmstrip.json`, and `--keys` takes `fire:[#id ]<trigger>` and `set:[#id ]<input>=<value>` and prints `machines=` after each step.

## Editing in Studio

**View > Show State Machine** shows the machine chosen in **Machine**: any `.fsm` in the project, or a `<machine>` in the open document. **New** creates one in `UI/machines`, and so does **New State Machine** on a folder in **Files**. **Delete** moves a machine's file to the trash and names the documents whose `folio-machine` still points at it.

- Drag a state to move it. Double-click empty space, or click **Add State**, to add one.
- Drag with the middle or right mouse button to pan the graph.
- Right-click a state, a transition or empty space without moving the mouse for what you can do with it, such as setting the initial state or adding a state where you clicked.
- Drag from the dot on a state's right edge to another state to add a transition.
- Click a state to edit it, and its transitions, on the right. Click a transition to select it. Delete removes the selection.
- **Inputs** lists the inputs, and adds or changes them.
- **Preview** shows the state the machine on the canvas is in, the attribute and classes it has put on, and a control for each input.

An edit in the graph is written to the machine's text as an unsaved change, as other edits in Studio are, and **Edit Text** opens the text in **Code**. When the file changes on disk, the graph shows the change.
