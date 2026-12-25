/*
 * The files and sprites a document, stylesheet or pack names, and the edits that follow a rename.
 *
 * Plain text in, spans out. The VS Code extension runs a bundle of this file, built by `npm run build:vscode`.
 */

import { classify, Span } from '../lang/context';
import { dirname, extension, isUnder, join, relativeTo, stem } from '../paths';
import { findDeclarations, Range, TextEdit } from './rcss';
import { parseRml, RmlElement } from './rml';

export { applyEdits } from './rcss';

export interface SpriteSpan extends Span {
	name: string;
	/** Whether this is the sprite's entry in a `@spritesheet` rather than a use of it. */
	definition: boolean;
	/** For a definition, its sheet and its rectangle as written. */
	sheet?: string;
	rect?: string;
}

/** A file or folder that moved, as absolute paths. */
export interface Move {
	from: string;
	to: string;
}

export const IMAGE_FILES = ['.png', '.jpg', '.tga'];
const FONT_FILES = ['.ttf', '.otf'];
const PACK_SUFFIX = '.spritepack.json';
/** Files whose text can name another file. */
const NAMING_FILES = ['.rml', '.rcss', '.json', '.fsm'];

export function namesFiles(path: string): boolean {
	return NAMING_FILES.includes(extension(path));
}

function flatten(elements: RmlElement[]): RmlElement[] {
	return elements.flatMap((element) => [element, ...flatten(element.children)]);
}

/** Comments as spaces, so offsets hold and nothing in one is matched. */
function blankComments(text: string): string {
	return text.replace(/\/\*[\s\S]*?(?:\*\/|$)/g, (comment) => ' '.repeat(comment.length));
}

/* ---------------------------------------------------------------- Sprites */

function sheetSprites(text: string, range: Range, out: SpriteSpan[]) {
	const sheet = blankComments(text.slice(range.from, range.to));
	for (const block of sheet.matchAll(/@spritesheet\s+([-\w]+)\s*\{([^{}]*)\}/g)) {
		const bodyStart = range.from + block.index + block[0].length - 1 - block[2].length;
		for (const declaration of findDeclarations(text, bodyStart, bodyStart + block[2].length)) {
			if (declaration.name === 'src' || declaration.name === 'resolution') continue;
			const from = text.indexOf(declaration.name, declaration.start);
			out.push({ name: declaration.name, from, to: from + declaration.name.length, definition: true, sheet: block[1], rect: declaration.value });
		}
	}
	for (const call of sheet.matchAll(/(?<![-\w])(image|ninepatch|tiled-[a-z]+)\(([^()]*)\)/g)) {
		const argumentsStart = range.from + call.index + call[1].length + 1;
		for (const word of call[2].matchAll(/[^\s,"']+/g)) {
			if (!/^[A-Za-z_][-\w]*$/.test(word[0])) continue;
			const from = argumentsStart + word.index;
			out.push({ name: word[0], from, to: from + word[0].length, definition: false });
		}
	}
}

/** Every place a text defines a sprite or may draw one. A decorator's keywords, such as `cover`, are among the uses. */
export function spriteSpans(text: string, language: 'rml' | 'rcss', ranges?: Range[]): SpriteSpan[] {
	const out: SpriteSpan[] = [];
	if (language === 'rcss') {
		for (const range of ranges ?? [{ from: 0, to: text.length }]) sheetSprites(text, range, out);
		return out;
	}
	const document = parseRml(text);
	for (const range of document.styles) sheetSprites(text, range, out);
	for (const element of flatten(document.roots)) {
		for (const attribute of element.attributes) {
			if (attribute.name === 'style') sheetSprites(text, { from: attribute.valueStart, to: attribute.valueEnd }, out);
			else if (attribute.name === 'sprite') out.push({ name: attribute.value, from: attribute.valueStart, to: attribute.valueEnd, definition: false });
			else if (attribute.name === 'data-attr-sprite') {
				for (const literal of text.slice(attribute.valueStart, attribute.valueEnd).matchAll(/'([-\w]+)'/g)) {
					const from = attribute.valueStart + literal.index + 1;
					out.push({ name: literal[1], from, to: from + literal[1].length, definition: false });
				}
			}
		}
	}
	return out;
}

/** The edits that give sprites new names. `names` maps old to new, so two can swap. */
export function renameSprites(text: string, language: 'rml' | 'rcss', names: Map<string, string>, definitions = true): TextEdit[] {
	return spriteSpans(text, language)
		.filter((span) => names.has(span.name) && (definitions || !span.definition))
		.map((span) => ({ from: span.from, to: span.to, text: names.get(span.name)! }));
}

/* ---------------------------------------------------------------- Files */

function same(a: string, b: string): boolean {
	return a.toLowerCase() === b.toLowerCase();
}

/** Resolves `.` and `..`. Null when the path climbs past its start. */
function tidy(path: string): string | null {
	const parts: string[] = [];
	for (const part of path.split('/')) {
		if (part === '.') continue;
		if (part !== '..') parts.push(part);
		else if (parts.length < 2) return null;
		else parts.pop();
	}
	return parts.join('/');
}

function relativeFrom(directory: string, path: string): string {
	const from = directory.split('/');
	const to = path.split('/');
	let shared = 0;
	while (shared < from.length && shared < to.length - 1 && same(from[shared], to[shared])) shared++;
	return [...from.slice(shared).map(() => '..'), ...to.slice(shared)].join('/');
}

/** Where a path is after the moves, or null when none of them moved it. */
function movedTo(path: string, moves: Move[]): string | null {
	const move = moves.find((entry) => isUnder(entry.from, path));
	return move ? move.to + path.slice(move.from.length) : null;
}

const PATH = /[^"'(),;<>{}\r\n:=]{1,260}?\.(?:rml|rcss|fsm|ramp|json|terms|png|jpg|tga|svg|ttf|otf)(?![-\w.])/gi;

/** Every path written in a text, shortest reading last: one with a space in it may be a word and then a path. */
function pathsIn(text: string, rml: boolean): Span[][] {
	let ranges: Range[] = [{ from: 0, to: text.length }];
	if (rml) {
		const document = parseRml(text);
		ranges = [...document.styles, ...flatten(document.roots).flatMap((element) => element.attributes.map((attribute) => ({ from: attribute.valueStart, to: attribute.valueEnd })))];
	}
	const out: Span[][] = [];
	for (const range of ranges) {
		for (const match of text.slice(range.from, range.to).matchAll(PATH)) {
			const to = range.from + match.index + match[0].length;
			const whole = to - match[0].trimStart().length;
			// `folio://name.png` names a texture the game registered.
			if (text.startsWith('//', whole)) continue;
			const word = to - /\S+$/.exec(match[0])![0].length;
			out.push(word === whole ? [{ from: whole, to }] : [{ from: whole, to }, { from: word, to }]);
		}
	}
	return out;
}

/**
 * The edits one file needs after files moved, whether it names a moved file or moved itself and names
 * others relative to where it was.
 *
 * `path` is where the file was before the moves, and `exists` answers for that time too. `root` is the
 * folder holding `UI/`.
 */
export function followMoves(text: string, path: string, root: string, moves: Move[], exists: (path: string) => boolean): TextEdit[] {
	const here = movedTo(path, moves) ?? path;
	const pack = path.toLowerCase().endsWith(PACK_SUFFIX);
	// A mock's strings resolve against whichever document shows them, so only root-relative ones are certain.
	const relative = pack || extension(path) !== '.json';
	const edits: TextEdit[] = [];

	for (const readings of pathsIn(text, extension(path) === '.rml')) {
		for (const span of readings) {
			const written = text.slice(span.from, span.to);
			const rooted = written.startsWith('/');
			if (!rooted && !relative) continue;
			const target = tidy(rooted ? join(root, written) : dirname(path) + '/' + written);
			if (!target) continue;
			const moved = movedTo(target, moves);
			if (!moved && (rooted || same(dirname(here), dirname(path)) || !exists(target))) continue;
			const now = moved ?? target;
			if (rooted && !isUnder(root, now)) break;
			const next = rooted ? '/' + relativeTo(root, now) : relativeFrom(dirname(here), now);
			if (next !== written) edits.push({ from: span.from, to: span.to, text: next });
			break;
		}
	}
	if (pack) edits.push(...followFrames(text, path, here, moves));
	return edits;
}

/** A pack names its folder of frames, and each frame by file name with no extension. */
function followFrames(text: string, path: string, here: string, moves: Move[]): TextEdit[] {
	const frames = /"frames"\s*:\s*"([^"]*)"/.exec(text);
	const folder = frames && tidy(/^([A-Za-z]:)?\//.test(frames[1]) ? frames[1] : dirname(path) + '/' + frames[1]);
	if (!frames || !folder) return [];
	const edits: TextEdit[] = [];
	const movedFolder = movedTo(folder, moves) ?? folder;
	if (!same(movedFolder, folder) || !same(dirname(here), dirname(path))) {
		const from = frames.index + frames[0].length - 1 - frames[1].length;
		if (!/^([A-Za-z]:)?\//.test(frames[1])) edits.push({ from, to: from + frames[1].length, text: relativeFrom(dirname(here), movedFolder + '/x').replace(/\/?x$/, '') || '.' });
	}
	for (const match of text.matchAll(/"file"\s*:\s*"([^"]*)"/g)) {
		const moved = moves.find((move) => same(move.from, folder + '/' + match[1] + '.png'));
		if (!moved || !same(dirname(moved.to), folder)) continue;
		const from = match.index + match[0].length - 1 - match[1].length;
		edits.push({ from, to: from + match[1].length, text: stem(moved.to) });
	}
	return edits;
}

/** The field file that goes with a baked vector atlas, which the renderer finds by the atlas's name. */
export function sidecarOf(path: string): string | null {
	return /\.msdf\.png$/i.test(path) ? path.slice(0, -'.png'.length) : null;
}

/** The stylesheets and templates a document links. */
export function linksIn(text: string): { href: string; template: boolean }[] {
	return flatten(parseRml(text).roots).filter((element) => element.tag === 'link').flatMap((element) => {
		const value = (name: string) => element.attributes.find((attribute) => attribute.name === name)?.value;
		const href = value('href');
		return href ? [{ href, template: value('type') === 'text/template' }] : [];
	});
}

/* ---------------------------------------------------------------- Completion */

export interface AssetSource {
	/** The project's files as documents name them: `/UI/art/hud.png`. */
	files: string[];
	/** Sprites from outside the text being edited. */
	sprites: { name: string; from: string; rect?: string }[];
}

export interface AssetItem {
	label: string;
	kind: 'sprite' | 'file';
	range: Span;
	detail?: string;
	preferred: boolean;
}

/** The sprites a text defines, as completion offers them. */
export function definedSprites(text: string, language: 'rml' | 'rcss', from: string, ranges?: Range[]): AssetSource['sprites'] {
	return spriteSpans(text, language, ranges).filter((span) => span.definition).map((span) => ({ name: span.name, from, rect: span.rect }));
}

const SHIPPED = ['/folio/folio.rcss', '/folio/lib/lib.rml'];

/** The sprites and files that can be named at an offset. Empty wherever neither goes. */
export function assetItems(text: string, offset: number, language: 'rml' | 'rcss', source: AssetSource): AssetItem[] {
	const context = classify(text, offset, language);
	let range: Span;
	let wanted: string[] = [];
	let sprites = false;

	if (context.kind === 'value') {
		range = { from: context.valueStart, to: context.valueEnd };
		if (context.attribute === 'sprite') sprites = true;
		else if (context.attribute === 'src') wanted = IMAGE_FILES;
		else if (context.attribute === 'href') wanted = ['.rcss', '.rml'];
		else if (context.attribute === 'folio-machine') wanted = ['.fsm'];
	} else if (context.kind === 'rcss' && context.context.kind === 'value') {
		const { atRule, property, fn, valueStart } = context.context;
		let from = offset;
		while (from > valueStart && !/[\s"'(),;]/.test(text[from - 1])) from--;
		let to = offset;
		while (to < text.length && !/[\s"'(),;{}<>]/.test(text[to])) to++;
		range = { from, to };
		if (atRule === '@spritesheet') wanted = property === 'src' ? IMAGE_FILES : [];
		else if (atRule === '@font-face') wanted = property === 'src' && fn === 'url' ? FONT_FILES : [];
		else if (fn === 'ninepatch') sprites = true;
		else if (fn === 'image' || fn?.startsWith('tiled-')) {
			sprites = true;
			wanted = IMAGE_FILES;
		} else if (fn === 'fill-image') wanted = IMAGE_FILES;
	} else {
		return [];
	}

	const items = new Map<string, AssetItem>();
	if (sprites) {
		const own = definedSprites(text, language, 'this file');
		for (const [list, preferred] of [[own, true], [source.sprites, language === 'rml']] as const) {
			for (const sprite of list) {
				if (!items.has(sprite.name)) items.set(sprite.name, { label: sprite.name, kind: 'sprite', range, detail: [sprite.from, sprite.rect].filter(Boolean).join('  '), preferred });
			}
		}
	}
	const files = wanted.includes('.rcss') ? [...SHIPPED, ...source.files] : source.files;
	for (const file of files) if (wanted.includes(extension(file)) && !items.has(file)) items.set(file, { label: file, kind: 'file', range, preferred: false });
	return [...items.values()];
}
