// Ctrl+F in Properties opens a find bar that narrows the rows to the matching properties.
const { store, session, commands, log, wait, capture } = studio;
const expect = (condition, message) => { if (!condition) throw new Error(message); log('ok   ' + message); };
const type = (input, value) => {
	Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(input, value);
	input.dispatchEvent(new Event('input', { bubbles: true }));
};
const key = (target, init) => target.dispatchEvent(new KeyboardEvent('keydown', { bubbles: true, cancelable: true, ...init }));
const labels = () => [...document.querySelectorAll('.inspector .prop > label')].map((label) => label.textContent);

await wait(2500);
const tree = store.get().tree;
session.select((tree.children[0] ?? tree).id);
commands.runCommand('panel:inspector');
await wait(500);

const panel = document.querySelector('.inspector');
panel.focus();
key(panel, { key: 'f', code: 'KeyF', ctrlKey: true });
await wait(200);
const input = document.querySelector('.inspector .panel-search input');
expect(input && document.activeElement === input, 'Ctrl+F opens the find bar and focuses it');

type(input, 'z-ind');
await wait(200);
expect(labels().length === 1 && labels()[0] === 'z-index', 'typing narrows the rows to the match');
expect([...document.querySelectorAll('.inspector h3')].map((h) => h.textContent).join() === 'Layout', 'and hides the groups with none');

type(input, 'justify');
await wait(200);
expect(labels().join() === 'justify', 'a label matches as well as the property name');
await capture(studio.shots + '/studio-inspector-find.png');

type(input, 'qqqq');
await wait(200);
expect(/No properties match/.test(panel.textContent), 'no match says so');

key(input, { key: 'Escape' });
await wait(200);
expect(!document.querySelector('.inspector .panel-search') && labels().includes('display') && labels().includes('id'), 'Escape closes it and shows every row again');
expect(document.activeElement === panel, 'and gives focus back to the panel');
