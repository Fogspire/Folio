// The Timeline's tracks: keys, lengths and easing edited on the timeline are written back to the RCSS they came from.
const { store, session, commands, host, log, wait, capture } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };

await wait(2000);
const root = store.get().project.root;
const sheetPath = root + '/UI/screens/cards.rcss';
const documentPath = root + '/UI/screens/cards.rml';

const sheet = `/* Cards come in, and the button eases. */
@keyframes card-in {
	from { transform: translateY(40dp); }
	50%  { transform: translateY(-6dp); }   /* overshoot */
	to   { transform: translateY(0dp); }
}

.card { width: 300dp; height: 160dp; background-color: #6b8afd; animation: 0.8s cubic-out 0.2s card-in; }
.button { width: 120dp; height: 40dp; background-color: #33333d; transition: background-color 0.2s cubic-out; }
`;
await host.writeFile(sheetPath, sheet);
await host.writeFile(documentPath, `<rml>
<head>
	<link type="text/rcss" href="/folio/folio.rcss"/>
	<link type="text/rcss" href="cards.rcss"/>
	<style>body { width: 100%; height: 100%; background-color: #16161c; padding: 40dp; }</style>
</head>
<body>
	<div class="card"></div>
	<div class="button"></div>
</body>
</rml>
`);
await wait(1000);
await session.openDocument(documentPath);
await wait(500);
commands.runCommand('toggle-timeline');
await wait(1200);

const rows = () => [...document.querySelectorAll('.timeline-track')];
expect(rows().length === 2, 'the timeline shows the card\'s animation and the button\'s transition');
const keys = rows()[0].querySelectorAll('.timeline-key');
expect(keys.length === 3, 'with a key for each stop of card-in');

// Drag the middle key to the right.
const lane = rows()[0].querySelector('.timeline-lane').getBoundingClientRect();
const key = keys[1].getBoundingClientRect();
keys[1].dispatchEvent(new MouseEvent('mousedown', { bubbles: true, clientX: key.x + 5, clientY: key.y + 5 }));
await wait(50);
window.dispatchEvent(new MouseEvent('mousemove', { bubbles: true, clientX: key.x + 5 + lane.width * 0.1, clientY: key.y + 5 }));
await wait(50);
window.dispatchEvent(new MouseEvent('mouseup', { bubbles: true }));
await wait(800);
let text = (await session.getModel(sheetPath)).getValue();
const moved = /\n\t([\d.]+%)  \{ transform: translateY\(-6dp\); \}   \/\* overshoot \*\//.exec(text);
expect(moved && moved[1] !== '50%', 'dragging a key rewrites its percentage, and only that (' + (moved && moved[1]) + ')');
expect(text.replace(moved[1] + '  {', '50%  {') === sheet, 'nothing else in the stylesheet moved');
await capture(studio.shots + '/studio-timeline.png');

// Easing, from the row's menu.
const easing = rows()[1].querySelector('select');
const setter = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, 'value').set;
setter.call(easing, 'back-out');
easing.dispatchEvent(new Event('change', { bubbles: true }));
await wait(800);
text = (await session.getModel(sheetPath)).getValue();
expect(text.includes('transition: background-color 0.2s back-out;'), 'choosing an easing replaces that one word');

// A value at a key, from the editor under the tracks.
const value = document.querySelector('.timeline-key-values input');
expect(value && value.value === 'translateY(-6dp)', 'clicking a key shows its values');
const inputSetter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set;
value.focus();
inputSetter.call(value, 'translateY(-12dp)');
value.dispatchEvent(new Event('input', { bubbles: true }));
value.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
await wait(800);
text = (await session.getModel(sheetPath)).getValue();
expect(text.includes('{ transform: translateY(-12dp); }   /* overshoot */'), 'editing a value at a key writes it in place');
await capture(studio.shots + '/studio-timeline-key.png');

// A change made on disk shows on the timeline.
await session.save(sheetPath);
await host.writeFile(sheetPath, text.replace('0.8s cubic-out 0.2s card-in', '1.5s cubic-out 0.2s card-in'));
await wait(1500);
const span = rows()[0].querySelector('.timeline-span');
expect(span && span.title.startsWith('1.5s'), 'an edit made outside Studio reaches the timeline');
