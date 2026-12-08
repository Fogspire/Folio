// The State Machine panel: the graph, editing that writes the .fsm, and poking the machine running on the canvas.
const { store, session, commands, engine, host, log, wait, capture } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };
const click = (element) => element.dispatchEvent(new MouseEvent('click', { bubbles: true }));

await wait(2000);
const root = store.get().project.root;
const machinePath = root + '/UI/machines/door.fsm';
const documentPath = root + '/UI/screens/door.rml';

await host.writeFile(machinePath, `/* A door. */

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
	class: moving;
	on end -> open;
}

state open {
	on close -> closed;
}
`);
await host.writeFile(documentPath, `<rml>
<head>
	<link type="text/rcss" href="/folio/folio.rcss"/>
	<style>
		body { width: 100%; height: 100%; background-color: #16161c; padding: 40dp; }
		.door { width: 200dp; height: 300dp; background-color: #6b8afd; transition: transform 0.2s cubic-out; }
		.door[folio-state=opening], .door[folio-state=open] { transform: translateX(300dp); }
		.door.jammed { background-color: #d9534f; }
	</style>
</head>
<body>
	<div id="door" class="door" folio-machine="../machines/door.fsm"></div>
	<div class="lamp" folio-machine="">
		<machine name="lamp">
			state off { after 1s -> on; }
			state on { after 1s -> off; }
		</machine>
	</div>
</body>
</rml>
`);
await wait(1000);

await session.openDocument(documentPath);
commands.runCommand('panel:machine');
await wait(1000);

let running = engine.machines();
expect(running.length === 2 && running[0].key === 'door' && running[0].state === 'closed', 'both machines run on the canvas, the door closed');
expect(document.querySelectorAll('.machine-node').length === 4, 'the graph draws the door\'s four states');
expect(document.querySelector('.machine-node.current')?.textContent.includes('closed'), 'and marks the state it is in');

const fire = [...document.querySelectorAll('.machine-preview .button')].find((button) => button.textContent === 'Fire');
click(fire);
await wait(600);
running = engine.machines();
expect(running[0].state === 'open', 'Fire in Preview opens the door, through opening once its transition ends (' + running[0].state + ')');
expect(document.querySelector('.machine-node.current')?.textContent.includes('open'), 'and the graph follows it');
await capture(studio.shots + '/studio-machine.png');

// Middle-drag moves the graph in the view, and nothing scrolls.
const graph = document.querySelector('.machine-graph');
const nodeBefore = document.querySelector('.machine-node').getBoundingClientRect();
const mouse = (x, y, button) => ({ clientX: x, clientY: y, button, buttons: button === 1 ? 4 : 0, bubbles: true });
graph.dispatchEvent(new MouseEvent('mousedown', mouse(300, 200, 1)));
await wait(50);
window.dispatchEvent(new MouseEvent('mousemove', mouse(340, 230, 1)));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', mouse(340, 230, 1)));
await wait(50);
const nodeAfter = document.querySelector('.machine-node').getBoundingClientRect();
expect(Math.round(nodeAfter.left - nodeBefore.left) === 40 && Math.round(nodeAfter.top - nodeBefore.top) === 30,
	'middle-drag pans the graph with the cursor (' + Math.round(nodeAfter.left - nodeBefore.left) + ', ' + Math.round(nodeAfter.top - nodeBefore.top) + ')');
expect(document.querySelector('.machine-canvas').scrollLeft === 0, 'without scrolling the panel');

// The middle button pans even when it starts on a state, and never moves the state.
const textBeforeMiddle = (await session.getModel(machinePath)).getValue();
const firstNode = () => document.querySelector('.machine-node').getBoundingClientRect();
let stateBox = firstNode();
document.querySelector('.machine-node rect').dispatchEvent(new MouseEvent('mousedown', mouse(stateBox.left + 20, stateBox.top + 10, 1)));
await wait(50);
window.dispatchEvent(new MouseEvent('mousemove', mouse(stateBox.left + 60, stateBox.top + 10, 1)));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', mouse(stateBox.left + 60, stateBox.top + 10, 1)));
await wait(100);
expect((await session.getModel(machinePath)).getValue() === textBeforeMiddle, 'a middle-drag on a state pans instead of moving it');

// Dragging a state is one edit, and Undo and Redo take it back and forth.
stateBox = firstNode();
document.querySelector('.machine-node rect').dispatchEvent(new MouseEvent('mousedown', mouse(stateBox.left + 20, stateBox.top + 10, 0)));
await wait(50);
window.dispatchEvent(new MouseEvent('mousemove', mouse(stateBox.left + 20, stateBox.top + 70, 0)));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', mouse(stateBox.left + 20, stateBox.top + 70, 0)));
await wait(300);
const moved = (await session.getModel(machinePath)).getValue();
expect(moved !== textBeforeMiddle, 'dragging a state writes its position');
commands.runCommand('undo');
await wait(300);
expect((await session.getModel(machinePath)).getValue() === textBeforeMiddle, 'Undo puts it back');
commands.runCommand('redo');
await wait(300);
expect((await session.getModel(machinePath)).getValue() === moved, 'and Redo moves it again');
commands.runCommand('undo');
await wait(300);

// The right button pans when it moves, and opens the menu for what it was on when it does not.
let menus = [];
commands.interceptMenus(async (items) => { menus.push(items.filter((item) => item.label).map((item) => item.label)); return null; });
stateBox = firstNode();
document.querySelector('.machine-node rect').dispatchEvent(new MouseEvent('mousedown', mouse(stateBox.left + 20, stateBox.top + 10, 2)));
await wait(50);
window.dispatchEvent(new MouseEvent('mousemove', mouse(stateBox.left + 80, stateBox.top + 10, 2)));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', mouse(stateBox.left + 80, stateBox.top + 10, 2)));
await wait(100);
expect(Math.round(firstNode().left - stateBox.left) === 60 && menus.length === 0, 'a right-drag pans and opens no menu');
stateBox = firstNode();
document.querySelector('.machine-node rect').dispatchEvent(new MouseEvent('mousedown', mouse(stateBox.left + 20, stateBox.top + 10, 2)));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', mouse(stateBox.left + 20, stateBox.top + 10, 2)));
await wait(100);
expect(menus.length === 1 && menus[0].includes('Remove State'), 'a right-click on a state opens its menu (' + (menus[0] ?? []).join(', ') + ')');
graph.dispatchEvent(new MouseEvent('mousedown', mouse(graph.getBoundingClientRect().right - 10, graph.getBoundingClientRect().bottom - 10, 2)));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', mouse(graph.getBoundingClientRect().right - 10, graph.getBoundingClientRect().bottom - 10, 2)));
await wait(100);
expect(menus.length === 2 && menus[1].includes('Add State Here'), 'and on empty space, the graph\'s menu');
commands.interceptMenus(null);

// Editing writes the text, and nothing else in it moves.
const before = (await session.getModel(machinePath)).getValue();
const addState = [...document.querySelectorAll('.machine-panel .toolbar .button')].find((button) => button.textContent === 'Add State');
click(addState);
await wait(300);
const after = (await session.getModel(machinePath)).getValue();
expect(after === before.replace(/\n$/, '') + '\n\nstate state {}\n'.replace('{}', '{ }'), 'Add State appends one block to the file');
expect(store.get().dirty[machinePath], 'as an unsaved edit, like every other edit in Studio');

await session.save(machinePath);
await wait(300);
const saved = new TextDecoder().decode(await host.readFile(machinePath));
expect(saved === after, 'and Save writes it to disk');

// A change made outside Studio arrives in the graph.
await host.writeFile(machinePath, saved.replace('state state { }', 'state stuck { }'));
await wait(1500);
expect([...document.querySelectorAll('.machine-node')].some((node) => node.textContent.includes('stuck')), 'an edit on disk reloads in the graph');

// The canvas machine reloads with it, keeping its state.
running = engine.machines();
expect(running[0].state === 'open', 'and the running machine keeps the state it was in');

// Select a state to edit it in the side panel.
const node = [...document.querySelectorAll('.machine-node')].find((each) => each.textContent.includes('closed'));
node.dispatchEvent(new MouseEvent('mousedown', { bubbles: true, clientX: node.getBoundingClientRect().x + 20, clientY: node.getBoundingClientRect().y + 20 }));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', { bubbles: true }));
await wait(300);
expect(document.querySelectorAll('.machine-transition').length === 2, 'selecting a state lists its transitions');
await capture(studio.shots + '/studio-machine-state.png');

// The inline machine is a source too.
const picker = document.querySelector('.machine-panel .toolbar select');
expect([...picker.options].some((option) => option.textContent.includes('lamp')), 'a <machine> in the document is listed beside the files');

// Delete moves the file to the trash and names the documents that still use it.
const fileOption = [...picker.options].findIndex((option) => !option.textContent.includes('lamp'));
picker.value = String(fileOption);
picker.dispatchEvent(new Event('change', { bubbles: true }));
await wait(300);
const remove = [...document.querySelectorAll('.machine-panel .toolbar button')].find((button) => button.textContent === 'Delete');
expect(!!remove, 'a file machine has a Delete button');
remove.click();
await wait(800);
expect((await host.readFile(machinePath)) === null, 'Delete moves the file to the trash');
expect(![...document.querySelector('.machine-panel .toolbar select').options].some((option) => option.textContent.includes(machinePath.split('/').pop())), 'and it leaves the list');
