// The Inspector's mask editor: gradients written back as text, previewed without writing, and an image made to paint on.
const { store, session, edit, commands, host, log, wait, capture } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };

await wait(2000);
const path = store.get().document;
const model = session.peekModel(path);
const original = model.getValue();
const text = () => model.getValue();

const byAttribute = (name, value, node = store.get().tree) => {
	if (node.attributes[name] === value) return node;
	for (const child of node.children) {
		const found = byAttribute(name, value, child);
		if (found) return found;
	}
	return null;
};

session.select(byAttribute('id', 'new_game').id);
commands.runCommand('panel:inspector');
await wait(500);

const well = () => [...document.querySelectorAll('.inspector .prop')].find((row) => row.querySelector('label')?.title === 'mask-image')?.querySelector('.well');
const editor = () => document.querySelector('.mask-editor');
const button = (label) => [...editor().querySelectorAll('button')].find((entry) => entry.textContent === label);
const field = (label) => [...editor().querySelectorAll('.mk-number')].find((entry) => entry.querySelector('.mk-label').textContent === label).querySelector('input');
const type = (input, value) => {
	Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(input, value);
	input.dispatchEvent(new Event('input', { bubbles: true }));
	input.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
};
const outside = () => document.body.dispatchEvent(new MouseEvent('mousedown', { bubbles: true }));
const escape = () => editor().dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }));

expect(well(), 'the mask row has a well');
well().scrollIntoView({ block: 'center' });
await wait(200);
well().click();
await wait(300);
expect(editor(), 'clicking it opens the mask editor');
expect(editor().querySelectorAll('.mk-stop').length === 2, 'starting from a soft oval with two stops');
await capture(studio.shots + '/studio-mask-radial.png');

outside();
await wait(400);
expect(text() === original, 'closing on the starting mask writes nothing');

well().click();
await wait(300);
button('Linear').click();
await wait(200);
type(field('Angle'), '90');
await wait(400);
expect(text() === original, 'an edit previews without writing');
escape();
await wait(400);
expect(!editor() && text() === original, 'Escape closes it without writing');

well().click();
await wait(300);
button('Linear').click();
await wait(200);
type(field('Angle'), '90');
await wait(200);
type(field('Opacity'), '25');
await wait(200);
outside();
await wait(600);
expect(/mask-image:\s*linear-gradient\(90deg, #ffffff40 80%, #ffffff00 100%\)/.test(text()), 'closing writes the gradient as text');
expect(!/style="[^"]*mask-image/.test(text()), 'in the element\'s rule, not its style attribute');

well().click();
await wait(300);
expect(editor().querySelector('.segmented.mk-kind .active').textContent === 'Linear' && field('Angle').value === '90', 'reopening reads the written gradient back');
button('Invert').click();
await wait(200);
outside();
await wait(600);
expect(/linear-gradient\(90deg, #ffffffbf 80%, #ffffff 100%\)/.test(text()), 'Invert swaps shown and hidden');
edit.undo();
await wait(300);

well().click();
await wait(300);
button('Radial').click();
await wait(200);
button('Paint as Image').click();
await wait(1500);
const root = store.get().project.root;
const image = root + '/UI/art/masks/new_game_mask.png';
expect(await host.exists(image), 'Paint as Image writes the gradient as a PNG under UI/art/masks');
expect(editor().querySelector('.segmented.mk-source .active').textContent === 'Image', 'and switches to the image');
await wait(500);
expect(editor().querySelector('.mk-image img'), 'which it shows');
await capture(studio.shots + '/studio-mask-image.png');
outside();
await wait(600);
expect(/mask-image:\s*image\(\/UI\/art\/masks\/new_game_mask\.png\)/.test(text()), 'closing writes the image as the mask');

const bitmap = await createImageBitmap(new Blob([await host.readFile(image)], { type: 'image/png' }));
const node = byAttribute('id', 'new_game');
expect(Math.abs(bitmap.width - store.get().inspection.boxes.border[2]) <= 1, 'the image is the element\'s size');
expect(!store.get().checks.some((entry) => /mask/i.test(entry.message ?? '')) && node, 'and the renderer loads it without complaint');
