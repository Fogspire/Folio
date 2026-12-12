// Image paths and sprite names: completion, renaming a file from Files, F2 on a sprite, and a pack that renames one.
const { store, session, commands, monaco, host, log, wait, capture, sprites } = studio;
const expect = (condition, message) => { if (!condition) throw new Error(message); log('ok   ' + message); };
const text = async (path) => { const bytes = await host.readFile(path); return bytes ? new TextDecoder().decode(bytes) : null; };

await wait(2000);
const root = store.get().project.root;
const png = await sprites.encodePng({ width: 4, height: 4, data: new Uint8Array(64).fill(255) });
await host.writeFile(root + '/UI/art/hud.png', png);
await host.writeFile(root + '/UI/hud.rcss', '@spritesheet hud\n{\n\tsrc: art/hud.png;\n\tsword: 0px 0px 2px 2px;\n}\n.icon { decorator: image(sword); }\n');
await host.writeFile(root + '/UI/screens/icons.rml', '<rml>\n<head>\n\t<link type="text/rcss" href="/UI/hud.rcss"/>\n\t<style>body { width: 100%; }</style>\n</head>\n<body>\n\t<img id="a" sprite="sword"/>\n\t<img id="b" src="/UI/art/hud.png"/>\n</body>\n</rml>\n');
await wait(1500);
const page = root + '/UI/screens/icons.rml';
await session.openDocument(page);
commands.runCommand('panel:code');
await wait(800);

const suggest = async (path, marker) => {
	const model = session.peekModel(path);
	const editor = monaco.editor.getEditors().find((entry) => entry.getModel() === model);
	editor.focus();
	editor.setPosition(model.getPositionAt(model.getValue().indexOf(marker) + marker.length));
	editor.trigger('test', 'editor.action.triggerSuggest', {});
	await wait(800);
	const labels = [...document.querySelectorAll('.suggest-widget .monaco-list-row .label-name')].map((node) => node.textContent);
	await capture(studio.shots + '/studio-assets-' + marker.length + '.png');
	editor.trigger('test', 'hideSuggestWidget', {});
	return labels;
};
let labels = await suggest(page, 'sprite="');
expect(labels.join() === 'sword', 'sprite="" offers the linked sheet\'s sprites: ' + labels.join(', '));
labels = await suggest(page, 'src="');
expect(labels.join() === '/UI/art/hud.png', 'src="" offers the project\'s images: ' + labels.join(', '));

// The form, from the context menu.
commands.runCommand('panel:files');
await wait(300);
const row = [...document.querySelectorAll('.tree-row.file')].find((entry) => entry.textContent === 'hud.png');
host.testContextMenu('rename');
row.dispatchEvent(new MouseEvent('contextmenu', { bubbles: true, cancelable: true }));
await wait(500);
const input = document.querySelector('.tree .library-use input');
expect(input?.value === 'UI/art/hud.png' && input.value.slice(input.selectionStart, input.selectionEnd) === 'hud', 'Rename or Move shows the path with its name selected');
await capture(studio.shots + '/studio-rename.png');
Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(input, 'UI/art/icons/main.png');
input.dispatchEvent(new Event('input', { bubbles: true }));
await wait(50);
input.form.requestSubmit();
await wait(1200);
expect(await host.exists(root + '/UI/art/icons/main.png') && !(await host.exists(root + '/UI/art/hud.png')), 'the file moved');
expect((await text(root + '/UI/hud.rcss')).includes('src: art/icons/main.png;'), 'the stylesheet follows it on disk, still relative');
expect((await text(page)).includes('src="/UI/art/icons/main.png"'), 'and so does the document');
expect(!document.querySelector('.tree .library-use') && Object.keys(store.get().dirty).length === 0, 'the form closes and nothing is left unsaved');
expect(!store.get().diagnostics.some((entry) => /ASSET/.test(entry.code ?? '')), 'the canvas finds the image: ' + store.get().status);

// The open document moves with unsaved edits.
const model = session.peekModel(page);
model.setValue(model.getValue().replace('</body>', '\t<p>unsaved</p>\n</body>'));
await wait(300);
const moved = root + '/UI/menus/main/icons.rml';
expect(await session.renameFile(page, moved), 'a document with unsaved edits moves');
await wait(800);
expect(store.get().document === moved && store.get().documentOpen && !store.get().openFiles.includes(page), 'and stays on the canvas');
expect(session.peekModel(moved).getValue().includes('unsaved') && store.get().dirty[moved] && !(await text(moved)).includes('unsaved'), 'with its edits still unsaved');
expect(!(await session.renameFile(moved, root + '/UI/hud.rcss')), 'a name with another ending is refused');
await host.writeFile(root + '/UI/menus/taken.rml', '<rml/>');
expect(!(await session.renameFile(moved, root + '/UI/menus/taken.rml')) && (await text(root + '/UI/menus/taken.rml')) === '<rml/>', 'and so is one that is taken');
await session.saveAll();

// F2 on a sprite.
await session.openFile(root + '/UI/hud.rcss');
commands.runCommand('panel:code');
await wait(500);
const sheet = session.peekModel(root + '/UI/hud.rcss');
const editor = monaco.editor.getEditors().find((entry) => entry.getModel() === sheet);
editor.focus();
editor.setPosition(sheet.getPositionAt(sheet.getValue().indexOf('image(sword') + 8));
editor.trigger('test', 'editor.action.rename', {});
await wait(800);
const box = document.querySelector('.rename-box input');
expect(box?.value === 'sword', 'F2 on a sprite offers to rename it');
box.value = 'blade';
editor.trigger('test', 'acceptRenameInput', {});
await wait(1000);
expect(sheet.getValue().includes('\tblade: 0px') && sheet.getValue().includes('image(blade)') && session.peekModel(moved).getValue().includes('sprite="blade"'), 'and renames it in the sheet and the document');
await session.saveAll();

// A pack that gives a frame a new name.
await host.writeFile(root + '/UI/frames/idle.png', png);
await wait(800);
await sprites.openFolder(root + '/UI/frames');
await sprites.pack();
await wait(800);
const user = session.peekModel(moved);
user.setValue(user.getValue().replace('sprite="blade"', 'sprite="idle"'));
await session.saveAll();
sprites.updateFrame(0, { name: 'hero_idle' });
await sprites.pack();
await wait(500);
expect((await text(moved)).includes('sprite="hero_idle"'), 'packing under a new name updates the document: ' + store.get().status);
