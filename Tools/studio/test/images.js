// Large images: an edit reloads without decoding them again, Problems says when one is far larger than it is drawn, and Resize shrinks it.
const { store, session, commands, host, log, wait, sprites } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };

await wait(2000);
const root = store.get().project.root;
const image = root + '/UI/art/big.png';

// Noise, so the file compresses badly and decodes slowly, the way a photo does.
const side = 4096;
const pixels = new Uint8Array(side * side * 4);
let seed = 1;
for (let i = 0; i < pixels.length; i++) {
	seed = (seed * 1103515245 + 12345) >>> 0;
	pixels[i] = i % 4 === 3 ? 255 : seed >>> 24;
}
await host.writeFile(image, await sprites.encodePng({ width: side, height: side, data: pixels }));

const path = root + '/UI/screens/images.rml';
const markup = (title) => `<rml><head><title>${title}</title><link type="text/rcss" href="/folio/folio.rcss"/><style>body { width: 100%; height: 100%; } #bg { width: 200dp; height: 200dp; decorator: image(/UI/art/big.png); }</style></head><body><div id="bg"></div></body></rml>`;
await host.writeFile(path, markup('one'));
await wait(1000);

const opened = performance.now();
await session.openDocument(path);
const openTime = performance.now() - opened;
await wait(500);

const model = await session.getModel(path);
model.setValue(markup('two'));
const edited = performance.now();
session.flushPush();
const editTime = performance.now() - edited;
log(`     open ${Math.round(openTime)} ms, edit ${Math.round(editTime)} ms`);
expect(editTime < openTime / 3, 'an edit does not decode the image again');

const warning = store.get().checks.find((entry) => entry.code === 'W-PERF-OVERSIZEDIMAGE');
expect(warning && warning.data.path === 'UI/art/big.png' && warning.data.width === side, 'Problems warns about an image far larger than it is drawn');
expect(warning.data.suggestedWidth < side / 2 && warning.data.suggestedWidth === warning.data.suggestedHeight, 'and suggests a smaller size of the same shape');
commands.runCommand('panel:problems');
await wait(400);
expect(document.querySelector('.problem .button'), 'with a Resize button on the row');

await session.resizeImage(warning);
const shrunk = await createImageBitmap(new Blob([await host.readFile(image)], { type: 'image/png' }));
expect(shrunk.width === warning.data.suggestedWidth && shrunk.height === warning.data.suggestedHeight, 'Resize writes the image at the suggested size');

await wait(1500);
expect(!store.get().checks.some((entry) => entry.code === 'W-PERF-OVERSIZEDIMAGE'), 'and the warning goes once the renderer reloads it');

const sheet = root + '/UI/art/sheet.rcss';
await host.writeFile(image, await sprites.encodePng({ width: side, height: side, data: pixels }));
await host.writeFile(sheet, '@spritesheet sheet { src: /UI/art/big.png; tile: 0px 0px 4096px 4096px; }');
await wait(1500);
await session.resizeImage(warning);
const kept = await createImageBitmap(new Blob([await host.readFile(image)], { type: 'image/png' }));
expect(kept.width === side, 'an image a @spritesheet cuts sprites from is not resized');
