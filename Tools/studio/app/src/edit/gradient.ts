/*
 * The gradients a mask-image can be written with, read into stops and settings the mask editor moves, and written back.
 *
 * Only what the editor can write back without loss is read: positions in percent or keywords, stops in percent. Anything
 * else (lengths, colour hints, several layers) reads as null, and the value stays text.
 */

import { cssColour, formatHex, parseColour, Rgba } from '../colour';

export type GradientKind = 'linear' | 'radial' | 'conic';

export const RADIAL_SIZES = ['farthest-corner', 'closest-side', 'farthest-side', 'closest-corner'] as const;
export type RadialSize = (typeof RADIAL_SIZES)[number];

export interface GradientStop {
	colour: Rgba;
	/** Percent along the gradient, 0-100. */
	position: number;
}

export interface Gradient {
	kind: GradientKind;
	repeating: boolean;
	/** Degrees: a linear gradient's direction, or where a conic one starts. */
	angle: number;
	shape: 'circle' | 'ellipse';
	size: RadialSize;
	/** The centre of a radial or conic gradient, in percent of the box. */
	x: number;
	y: number;
	stops: GradientStop[];
}

const SIDES: Record<string, number> = {
	'top': 0, 'top right': 45, 'right top': 45, 'right': 90, 'bottom right': 135, 'right bottom': 135,
	'bottom': 180, 'bottom left': 225, 'left bottom': 225, 'left': 270, 'top left': 315, 'left top': 315,
};

const X_KEYWORDS: Record<string, number> = { left: 0, center: 50, right: 100 };
const Y_KEYWORDS: Record<string, number> = { top: 0, center: 50, bottom: 100 };

/** Splits on commas that are not inside parentheses. */
function topLevel(text: string): string[] {
	const parts: string[] = [];
	let depth = 0;
	let start = 0;
	for (let index = 0; index < text.length; index++) {
		const char = text[index];
		if (char === '(') depth++;
		else if (char === ')') depth--;
		else if (char === ',' && depth === 0) {
			parts.push(text.slice(start, index).trim());
			start = index + 1;
		}
	}
	parts.push(text.slice(start).trim());
	return parts;
}

function parseAngle(text: string): number | null {
	const match = /^(-?[\d.]+)(deg|turn|rad|grad)?$/.exec(text);
	if (!match) return null;
	const value = parseFloat(match[1]);
	if (Number.isNaN(value) || (!match[2] && value !== 0)) return null;
	switch (match[2]) {
		case 'turn': return value * 360;
		case 'rad': return (value * 180) / Math.PI;
		case 'grad': return value * 0.9;
		default: return value;
	}
}

function parsePercent(text: string): number | null {
	const match = /^(-?[\d.]+)%$/.exec(text);
	if (match) return parseFloat(match[1]);
	return text === '0' ? 0 : null;
}

/** `at <x> <y>`, as percentages or keywords, or null when it is written another way. */
function parsePosition(tokens: string[]): [number, number] | null {
	if (tokens.length === 1) {
		const word = tokens[0];
		if (word in Y_KEYWORDS && !(word in X_KEYWORDS)) return [50, Y_KEYWORDS[word]];
		const x = X_KEYWORDS[word] ?? parsePercent(word);
		return x === null ? null : [x, 50];
	}
	if (tokens.length !== 2) return null;
	let [first, second] = tokens;
	// Keywords can come in either order: `top left` is `left top`.
	if ((first in Y_KEYWORDS && first !== 'center') || (second in X_KEYWORDS && second !== 'center')) [first, second] = [second, first];
	const x = X_KEYWORDS[first] ?? parsePercent(first);
	const y = Y_KEYWORDS[second] ?? parsePercent(second);
	return x === null || y === null ? null : [x, y];
}

/** The colour at the front of a stop, which can hold spaces inside a function, and what follows it. */
function splitStop(text: string): { colour: string; rest: string[] } {
	const call = /^[a-z]+\([^)]*\)/i.exec(text);
	const colour = call ? call[0] : text.split(/\s+/)[0];
	return { colour, rest: text.slice(colour.length).trim().split(/\s+/).filter(Boolean) };
}

/** Reads stops, filling in the positions left out. Null for fewer than `least`, or for one that is not a colour and percentages. */
export function parseStops(parts: string[], least = 2): GradientStop[] | null {
	const raw: { colour: Rgba; position: number | null }[] = [];
	for (const part of parts) {
		const { colour: colourText, rest } = splitStop(part);
		const colour = parseColour(colourText);
		if (!colour || rest.length > 2) return null;
		if (!rest.length) raw.push({ colour, position: null });
		for (const token of rest) {
			const position = parsePercent(token);
			if (position === null) return null;
			raw.push({ colour, position });
		}
	}
	if (raw.length < least) return null;

	// Missing positions as CSS fills them in: the ends at 0% and 100%, the rest spread evenly between known ones.
	if (raw[0].position === null) raw[0].position = 0;
	if (raw[raw.length - 1].position === null) raw[raw.length - 1].position = 100;
	for (let index = 1; index < raw.length; index++) {
		if (raw[index].position !== null) continue;
		let end = index;
		while (raw[end].position === null) end++;
		const from = raw[index - 1].position!;
		const to = raw[end].position!;
		for (let fill = index; fill < end; fill++) raw[fill].position = from + ((to - from) * (fill - index + 1)) / (end - index + 1);
	}
	return raw.map(({ colour, position }) => ({ colour, position: position! }));
}

export function parseGradient(text: string): Gradient | null {
	const match = /^\s*(repeating-)?(linear|radial|conic)-gradient\(([\s\S]*)\)\s*$/i.exec(text);
	if (!match || topLevel(text.trim()).length > 1) return null;

	const gradient: Gradient = { kind: match[2].toLowerCase() as GradientKind, repeating: !!match[1], angle: 180, shape: 'ellipse', size: 'farthest-corner', x: 50, y: 50, stops: [] };
	if (gradient.kind === 'conic') gradient.angle = 0;

	const parts = topLevel(match[3]);
	const firstColour = parseColour(splitStop(parts[0]).colour);
	if (!firstColour) {
		const tokens = parts.shift()!.toLowerCase().split(/\s+/).filter(Boolean);
		if (!readPrelude(gradient, tokens)) return null;
	}

	const stops = parseStops(parts);
	if (!stops) return null;
	gradient.stops = stops;
	return gradient;
}

function readPrelude(gradient: Gradient, tokens: string[]): boolean {
	if (gradient.kind === 'linear') {
		if (tokens[0] === 'to') {
			const angle = SIDES[tokens.slice(1).join(' ')];
			if (angle === undefined) return false;
			gradient.angle = angle;
			return true;
		}
		const angle = tokens.length === 1 ? parseAngle(tokens[0]) : null;
		if (angle === null) return false;
		gradient.angle = angle;
		return true;
	}

	const at = tokens.indexOf('at');
	const before = at < 0 ? tokens : tokens.slice(0, at);
	if (at >= 0) {
		const position = parsePosition(tokens.slice(at + 1));
		if (!position) return false;
		[gradient.x, gradient.y] = position;
	}

	if (gradient.kind === 'conic') {
		if (!before.length) return true;
		if (before[0] !== 'from' || before.length !== 2) return false;
		const angle = parseAngle(before[1]);
		if (angle === null) return false;
		gradient.angle = angle;
		return true;
	}

	for (const token of before) {
		if (token === 'circle' || token === 'ellipse') gradient.shape = token;
		else if ((RADIAL_SIZES as readonly string[]).includes(token)) gradient.size = token as RadialSize;
		else return false;
	}
	return true;
}

const number = (value: number) => String(Math.round(value * 100) / 100);

export function formatGradient(gradient: Gradient): string {
	const prelude: string[] = [];
	const centre = gradient.x === 50 && gradient.y === 50 ? '' : `at ${number(gradient.x)}% ${number(gradient.y)}%`;
	if (gradient.kind === 'linear') {
		if (gradient.angle !== 180) prelude.push(`${number(gradient.angle)}deg`);
	}
	else if (gradient.kind === 'radial') {
		const words = [gradient.shape === 'circle' ? 'circle' : '', gradient.size === 'farthest-corner' ? '' : gradient.size, centre].filter(Boolean);
		if (words.length) prelude.push(words.join(' '));
	}
	else {
		const words = [gradient.angle ? `from ${number(gradient.angle)}deg` : '', centre].filter(Boolean);
		if (words.length) prelude.push(words.join(' '));
	}
	const stops = [...gradient.stops].sort((a, b) => a.position - b.position).map((stop) => `${formatHex(stop.colour)} ${number(stop.position)}%`);
	return `${gradient.repeating ? 'repeating-' : ''}${gradient.kind}-gradient(${[...prelude, ...stops].join(', ')})`;
}

/** The colour a gradient has at a point along it, blended premultiplied as the renderer does. */
export function colourAt(stops: GradientStop[], position: number): Rgba {
	const sorted = [...stops].sort((a, b) => a.position - b.position);
	if (position <= sorted[0].position) return sorted[0].colour;
	const next = sorted.findIndex((stop) => stop.position > position);
	if (next === -1) return sorted[sorted.length - 1].colour;
	const from = sorted[next - 1];
	const to = sorted[next];
	const t = (position - from.position) / (to.position - from.position);
	const a = from.colour.a * (1 - t) + to.colour.a * t;
	const mix = (channel: 'r' | 'g' | 'b') => (a > 0 ? (from.colour[channel] * from.colour.a * (1 - t) + to.colour[channel] * to.colour.a * t) / a : 0);
	return { r: mix('r'), g: mix('g'), b: mix('b'), a };
}

/** Stops as a left to right CSS gradient, for drawing in the editor itself. */
export function stripCss(stops: GradientStop[]): string {
	const sorted = [...stops].sort((a, b) => a.position - b.position);
	const parts = sorted.map((stop) => `${cssColour(stop.colour)} ${stop.position}%`);
	return `linear-gradient(to right, ${(parts.length > 1 ? parts : [parts[0], parts[0]]).join(', ')})`;
}

/** What a mask-image value names when it is one image: a file path or a sprite, as written. */
export function maskImageSource(text: string): string | null {
	const match = /^\s*image\(\s*(['"]?)([^'"()\s]+)\1(?:\s+[^()]*)?\)\s*$/i.exec(text);
	return match ? match[2] : null;
}

/** A soft-edged oval filling the box: the starting point when a mask is made from nothing. */
export function defaultGradient(): Gradient {
	const white = (a: number): Rgba => ({ r: 1, g: 1, b: 1, a });
	return { kind: 'radial', repeating: false, angle: 180, shape: 'ellipse', size: 'farthest-side', x: 50, y: 50, stops: [{ colour: white(1), position: 80 }, { colour: white(0), position: 100 }] };
}
