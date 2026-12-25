// The ramp editor: a ramp added to a binding, saved under a name, used by a second element, and edited for both at once.
const { store, session, edit, commands, engine, host, log, wait, capture } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };

await wait(2000);
const path = store.get().document;
const model = session.peekModel(path);
const original = model.getValue();
const text = () => model.getValue();
const file = path.replace('screens/bar.rml', 'ramps/health.ramp');

const byAttribute = (name, value, node = store.get().tree) => {
	if (node.attributes[name] === value) return node;
	for (const child of node.children) {
		const found = byAttribute(name, value, child);
		if (found) return found;
	}
	return null;
};
const pick = async (id) => {
	session.select(byAttribute('id', id).id);
	commands.runCommand('panel:inspector');
	await wait(400);
};
const colour = (id) => session.engine.inspect(byAttribute('id', id).id, ['background-color']).computed['background-color'];
const well = () => [...document.querySelectorAll('.inspector .prop')].find((row) => row.querySelector('.attribute-name')?.value === 'data-style-background-color')?.querySelector('.well');
const editor = () => document.querySelector('.ramp-editor');
const button = (label) => [...editor().querySelectorAll('button')].find((entry) => entry.textContent === label);
const setValue = (input, value, event) => {
	Object.getOwnPropertyDescriptor(input.constructor.prototype, 'value').set.call(input, value);
	input.dispatchEvent(new Event(event, { bubbles: true }));
};
const type = (input, value) => {
	setValue(input, value, 'input');
	input.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
};
const open = async () => {
	well().scrollIntoView({ block: 'center' });
	well().click();
	await wait(400);
};
const outside = async () => {
	document.body.dispatchEvent(new MouseEvent('mousedown', { bubbles: true }));
	await wait(700);
};

await pick('inline');
expect(well(), 'a ramp has a well');
const before = colour('inline');
await open();
expect(editor().querySelectorAll('.mk-stop').length === 3, 'which opens on its three stops');
await capture(studio.shots + '/studio-ramp.png');
await outside();
expect(text() === original, 'closing it unchanged writes nothing');

await open();
editor().querySelectorAll('.mk-stop')[1].dispatchEvent(new PointerEvent('pointerdown', { bubbles: true, pointerId: 1 }));
await wait(100);
type([...editor().querySelectorAll('.mk-number')].find((entry) => entry.textContent.startsWith('Position')).querySelector('input'), '80');
await wait(500);
expect(text() === original, 'an edit is previewed without writing');
expect(colour('inline') !== before, 'and the canvas shows it');
editor().dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }));
await wait(500);
expect(!editor() && text() === original && colour('inline') === before, 'Escape takes it back');

await open();
editor().querySelector('.well').click();
await wait(300);
type(document.querySelector('.colour-picker .cp-hex-field'), '#102030');
await wait(200);
document.body.dispatchEvent(new MouseEvent('mousedown', { bubbles: true }));
await wait(300);
expect(editor() && !document.querySelector('.colour-picker'), 'the stop\'s colour picker closes on its own');
await outside();
expect(text().includes("ramp('#102030', '#f0c832', '#63c98a')"), 'the stop\'s new colour is written');
edit.undo();
await wait(400);
expect(text() === original, 'one undo takes it back');

await open();
button('Save as Ramp…').click();
await wait(200);
type(editor().querySelector('.ramp-name'), 'health');
await wait(500);
expect(editor().querySelector('select').value === 'health', 'saving the stops under a name switches to it');
await outside();
expect(text().includes("(Health / 1) | ramp('health')"), 'and the binding names it');
expect(new TextDecoder().decode(await host.readFile(file)).split('\n').length === 4, 'with one stop to a line in UI/ramps');
expect(colour('inline') === before, 'the colour is unchanged');

await pick('plain');
await open();
setValue(editor().querySelector('select'), 'health', 'change');
await wait(400);
await outside();
expect(text().includes('"Health | ramp(\'health\')"'), 'a plain value can take the same ramp');
expect(colour('plain') === before, 'and draws it');

await open();
button('Reverse').click();
await wait(200);
button('Space Evenly').click();
await wait(200);
editor().querySelectorAll('.mk-stop')[1].dispatchEvent(new PointerEvent('pointerdown', { bubbles: true, pointerId: 1 }));
await wait(100);
type([...editor().querySelectorAll('.mk-number')].find((entry) => entry.textContent.startsWith('Position')).querySelector('input'), '80');
await wait(200);
await capture(studio.shots + '/studio-ramp-named.png');
await outside();
expect(session.peekModel(file).getValue() === '#63c98a 0%\n#f0c832 80%\n#d9534f 100%\n', 'editing a named ramp writes its file');
expect(colour('plain') !== before && colour('plain') === colour('inline'), 'and both elements follow');

await session.openFile(file);
commands.runCommand('panel:code');
await wait(600);
expect(document.querySelectorAll('.ramp-file .mk-stop').length === 3, 'the file opens with its stops');
await capture(studio.shots + '/studio-ramp-file.png');
