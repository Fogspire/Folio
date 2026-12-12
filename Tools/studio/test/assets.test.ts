import { build } from 'esbuild';
import fs from 'node:fs';
import { describe, expect, it } from 'vitest';
import { applyEdits, AssetSource, assetItems, followMoves, linksIn, Move, renameSprites, sidecarOf, spriteSpans } from '../app/src/edit/assets';

const root = 'C:/Game';
const move = (text: string, file: string, moves: Move[], existing: string[] = []) =>
	applyEdits(text, followMoves(text, root + file, root, moves.map(({ from, to }) => ({ from: root + from, to: root + to })), (path) => existing.some((entry) => root + entry === path)));
const hud = [{ from: '/UI/art/hud.png', to: '/UI/art/icons/main.png' }];

describe('following a moved file', () => {
	it('rewrites root-relative and relative paths, each in its own form', () => {
		expect(move('@spritesheet a { src: /UI/art/hud.png; }', '/UI/hud.rcss', hud)).toBe('@spritesheet a { src: /UI/art/icons/main.png; }');
		expect(move('@spritesheet a { src: hud.png; }', '/UI/art/hud.rcss', hud)).toBe('@spritesheet a { src: icons/main.png; }');
		expect(move('.a { decorator: image(../art/hud.png cover), image("/UI/art/hud.png"); }', '/UI/css/a.rcss', hud)).toBe('.a { decorator: image(../art/icons/main.png cover), image("/UI/art/icons/main.png"); }');
		expect(move('<img src="/ui/Art/HUD.png"/>', '/UI/a.rml', hud)).toBe('<img src="/UI/art/icons/main.png"/>');
		expect(move("<img data-attr-src=\"b ? '/UI/art/hud.png' : '/UI/art/b.png'\"/>", '/UI/a.rml', hud)).toBe("<img data-attr-src=\"b ? '/UI/art/icons/main.png' : '/UI/art/b.png'\"/>");
	});

	it('leaves other files, prose and game textures alone', () => {
		for (const text of ['<img src="/UI/art/myhud.png"/>', '<img src="/UI/hud.png"/>', '<p>/UI/art/hud.png</p>', '<img src="folio://UI/art/hud.png"/>', '<img src="/UI/art/hud.png.bak"/>']) expect(move(text, '/UI/a.rml', hud)).toBe(text);
		expect(move('{ "Icon": "hud.png", "Big": "/UI/art/hud.png" }', '/UI/art/a.json', hud)).toBe('{ "Icon": "hud.png", "Big": "/UI/art/icons/main.png" }');
	});

	it('reads a path with spaces in it', () => {
		const spaced = [{ from: '/UI/art/my hud.png', to: '/UI/art/hud.png' }];
		expect(move('<img src="/UI/art/my hud.png"/>', '/UI/a.rml', spaced)).toBe('<img src="/UI/art/hud.png"/>');
		expect(move('@spritesheet a { src: /UI/art/my hud.png; }', '/UI/a.rcss', spaced)).toBe('@spritesheet a { src: /UI/art/hud.png; }');
	});

	it('follows a folder', () => {
		expect(move('<link href="/UI/css/a.rcss"/><img src="art/hud.png"/>', '/UI/a.rml', [{ from: '/UI/css', to: '/UI/styles' }, { from: '/UI/art', to: '/UI/images' }])).toBe('<link href="/UI/styles/a.rcss"/><img src="images/hud.png"/>');
	});

	it('keeps a moved file naming what it named', () => {
		const text = '<link href="a.rcss"/><img src="../art/hud.png"/><img src="/UI/art/hud.png"/><img src="gone.png"/>';
		expect(move(text, '/UI/screens/a.rml', [{ from: '/UI/screens/a.rml', to: '/UI/menus/main/a.rml' }], ['/UI/screens/a.rcss', '/UI/art/hud.png']))
			.toBe('<link href="../../screens/a.rcss"/><img src="../../art/hud.png"/><img src="/UI/art/hud.png"/><img src="gone.png"/>');
		expect(move(text, '/UI/screens/a.rml', [{ from: '/UI/screens/a.rml', to: '/UI/screens/b.rml' }], ['/UI/screens/a.rcss'])).toBe(text);
	});

	it('keeps a pack working', () => {
		const pack = '{ "frames": "frames", "atlas": "hud.png", "src": "/UI/art/hud.png", "sprites": [{ "file": "idle", "name": "hero" }] }';
		expect(move(pack, '/UI/art/hud.spritepack.json', hud)).toContain('"atlas": "icons/main.png", "src": "/UI/art/icons/main.png"');
		expect(move(pack, '/UI/art/hud.spritepack.json', [{ from: '/UI/art/frames/idle.png', to: '/UI/art/frames/rest.png' }])).toContain('"file": "rest", "name": "hero"');
		expect(move(pack, '/UI/art/hud.spritepack.json', [{ from: '/UI/art/frames', to: '/UI/art/src' }])).toContain('"frames": "src"');
	});

	it('knows a vector atlas has a sidecar', () => {
		expect(sidecarOf('/UI/art/v.msdf.png')).toBe('/UI/art/v.msdf');
		expect(sidecarOf('/UI/art/v.png')).toBeNull();
	});
});

const sheet = '@spritesheet hud { src: /UI/art/hud.png; resolution: 2x; /* old: 0 0 1 1; */ sword: 0px 0px 48px 48px; frame: 0px 48px 9px 9px; }';

describe('sprites', () => {
	it('finds definitions and uses', () => {
		expect(spriteSpans(sheet, 'rcss').map((span) => sheet.slice(span.from, span.to))).toEqual(['sword', 'frame']);
		const rename = (text: string, language: 'rml' | 'rcss') => applyEdits(text, renameSprites(text, language, new Map([['sword', 'blade']])));
		expect(rename(sheet, 'rcss')).toContain(' blade: 0px 0px');
		expect(rename('.sword { decorator: ninepatch(sword, sword_inner), image( sword cover ); }', 'rcss')).toBe('.sword { decorator: ninepatch(blade, sword_inner), image( blade cover ); }');
		expect(rename('<p id="sword" style="decorator: image(sword)">sword</p><img sprite="sword"/><img data-attr-sprite="b ? \'sword\' : sword"/>', 'rml'))
			.toBe('<p id="sword" style="decorator: image(blade)">sword</p><img sprite="blade"/><img data-attr-sprite="b ? \'blade\' : sword"/>');
	});

	it('swaps two names', () => {
		const text = '<img sprite="a"/><img sprite="b"/>';
		expect(applyEdits(text, renameSprites(text, 'rml', new Map([['a', 'b'], ['b', 'a']])))).toBe('<img sprite="b"/><img sprite="a"/>');
	});
});

describe('asset completion', () => {
	const source: AssetSource = { files: ['/UI/a.rml', '/UI/a.rcss', '/UI/art/hud.png', '/UI/f.ttf', '/UI/m.fsm'], sprites: [{ name: 'linked', from: 'hud.rcss' }] };
	const offer = (marked: string, language: 'rml' | 'rcss') => {
		const offset = marked.lastIndexOf('|');
		return assetItems(marked.slice(0, offset) + marked.slice(offset + 1), offset, language, source);
	};
	const labels = (marked: string, language: 'rml' | 'rcss' = 'rcss') => offer(marked, language).map((item) => item.label);

	it('offers what can go there and nothing elsewhere', () => {
		expect(labels('<img sprite="|"/>', 'rml')).toEqual(['linked']);
		expect(labels('<img src="|"/>', 'rml')).toEqual(['/UI/art/hud.png']);
		expect(labels('<link href="|"/>', 'rml')).toContain('/UI/a.rcss');
		expect(labels('<div folio-machine="|"/>', 'rml')).toEqual(['/UI/m.fsm']);
		expect(labels(sheet + ' .a { decorator: image(|); }')).toEqual(['sword', 'frame', 'linked', '/UI/art/hud.png']);
		expect(labels(sheet + ' .a { decorator: ninepatch(sword, |); }')).toEqual(['sword', 'frame', 'linked']);
		expect(labels('@spritesheet a { src: |; }')).toEqual(['/UI/art/hud.png']);
		expect(labels('@font-face { src: url(|); }')).toEqual(['/UI/f.ttf']);
		expect(labels('.a { color: |; }')).toEqual([]);
		expect(labels('<div class="|"/>', 'rml')).toEqual([]);
	});

	it('replaces the whole path being typed', () => {
		const [item] = offer('@spritesheet a { src: /UI/ar|t/x.png; }', 'rcss');
		expect(item.range).toEqual({ from: 22, to: 35 });
	});

	it('reads what a document links', () => {
		expect(linksIn('<head><link type="text/template" href="/a.rml"/><link type="text/rcss" href="b.rcss"/></head>')).toEqual([{ href: '/a.rml', template: true }, { href: 'b.rcss', template: false }]);
	});
});

it('the VS Code extension has this build of assets.ts', async () => {
	const { outputFiles } = await build({ entryPoints: ['app/src/edit/assets.ts'], bundle: true, platform: 'node', format: 'cjs', target: 'node16', write: false });
	const built = fs.readFileSync('../vscode-folio/assets.js', 'utf8').replace(/\r\n/g, '\n');
	expect(built.slice(built.indexOf('\n') + 1), 'run npm run build:vscode').toBe(outputFiles[0].text);
});
