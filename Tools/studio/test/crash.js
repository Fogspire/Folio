// The renderer across document opens, and what Studio says when it traps.
const { store, session, engine, log, wait, capture } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };

await wait(2000);
const folio = store.get().project.folioRoot;
const grid = folio + '/examples/grid_theme.rml';
const menu = folio + '/rcss/recipes/main_menu.rml';

// Each open starts RmlUi afresh, so anything a grid layout kept from the last one is dangling by the second.
for (const path of [grid, menu, grid, grid]) {
	await session.openDocument(path);
	await wait(600);
	engine.hitTest(100, 100);
}
expect(engine.crashed === null && store.get().documentOpen, 'a grid document opens again and again');

const trap = () => { throw new WebAssembly.RuntimeError('memory access out of bounds'); };
engine.native = engine.guarded(Object.fromEntries(['isOpen', 'open', 'close', 'frame', 'hitTest', 'tree', 'activity', 'diagnostics', 'checks'].map((name) => [name, trap])));
expect(engine.hitTest(10, 10).length === 0, 'a trap inside the renderer does not reach the caller');
await wait(300);

const crash = store.get().engineCrash;
expect(crash && crash.message === 'memory access out of bounds' && crash.document === grid, 'the crash is recorded with its document');
expect(store.get().document === null && store.get().tree === null, 'the document comes off the canvas and out of Outline');
expect(document.querySelector('.crash-banner')?.textContent.includes('The renderer crashed on grid_theme.rml'), 'and the canvas says so');
expect(store.get().messages.some((entry) => entry.text.includes('The renderer crashed')), 'as does Messages');

await session.openDocument(menu);
await wait(300);
expect(!store.get().documentOpen && engine.crashed !== null, 'nothing opens until Studio restarts');
await capture(studio.shots + '/studio-crash.png');
