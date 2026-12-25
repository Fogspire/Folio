/*
 * Colour ramps: the `ramp(...)` in a data expression, and the `.ramp` files it can name.
 *
 * A ramp file holds one stop to a line, each written as in a gradient: a colour, then optionally a percentage.
 */

import { formatHex } from '../colour';
import { GradientStop, parseStops } from './gradient';

export interface RampCall {
	/** Where `ramp(...)` sits in the expression. */
	from: number;
	to: number;
	/** The ramp file it names, or null when its stops are written in the call. */
	name: string | null;
	/** Its own stops, or null when it names a file or is written in a form the editor cannot change. */
	stops: GradientStop[] | null;
}

export const RAMP_NAME = /^[A-Za-z0-9_-]+$/;

/** The stops a new ramp starts from: low, middle and high. */
export function defaultStops(): GradientStop[] {
	return parseStops(['#d9534f', '#f0c832', '#63c98a'])!;
}

/** Positions as the renderer reads them: none before the stop ahead of it. */
function inOrder(stops: GradientStop[]): GradientStop[] {
	let furthest = -Infinity;
	return stops.map((stop) => {
		furthest = Math.max(furthest, stop.position);
		return { ...stop, position: furthest };
	});
}

/** The first `ramp(...)` in a data expression, or null when it has none. */
export function findRamp(expression: string): RampCall | null {
	const blanked = expression.replace(/'[^']*'|"[^"]*"/g, (literal) => literal[0] + ' '.repeat(literal.length - 2) + literal[0]);
	const match = /\|\s*(ramp\s*\(([^()]*)\))/.exec(blanked);
	if (!match) return null;
	const to = match.index + match[0].length;
	const from = to - match[1].length;
	const inside = expression.slice(to - 1 - match[2].length, to - 1);
	const literals = [...inside.matchAll(/'([^']*)'|"([^"]*)"/g)].map((literal) => (literal[1] ?? literal[2]).trim());
	if (inside.replace(/'[^']*'|"[^"]*"/g, '').replace(/[\s,]/g, '')) return { from, to, name: null, stops: null };

	const stops = literals.length ? parseStops(literals, 1) : null;
	if (stops) return { from, to, name: null, stops: inOrder(stops) };
	return { from, to, name: literals.length === 1 && RAMP_NAME.test(literals[0]) ? literals[0] : null, stops: null };
}

const sorted = (stops: GradientStop[]) => [...stops].sort((a, b) => a.position - b.position);
const percent = (value: number) => `${Math.round(value * 100) / 100}%`;

/** The stops as written text, without positions when they are spread evenly, which is what leaving them out means. */
function written(stops: GradientStop[]): string[] {
	const ordered = sorted(stops);
	const even = ordered.every((stop, index) => Math.abs(stop.position - (ordered.length > 1 ? (index * 100) / (ordered.length - 1) : 0)) < 0.01);
	return ordered.map((stop) => (even ? formatHex(stop.colour) : `${formatHex(stop.colour)} ${percent(stop.position)}`));
}

export function formatRampCall(stops: GradientStop[]): string {
	return `ramp(${written(stops).map((stop) => `'${stop}'`).join(', ')})`;
}

export const nameRampCall = (name: string) => `ramp('${name}')`;

/** An expression with its ramp replaced, or with one added to the end. */
export function withRamp(expression: string, call: string): string {
	const found = findRamp(expression);
	if (found) return expression.slice(0, found.from) + call + expression.slice(found.to);
	const value = expression.trim();
	return `${/^[\w.[\]]+$/.test(value) ? value : `(${value})`} | ${call}`;
}

/** Whether an attribute can take a ramp from the editor: it has one, or it sets a colour from a plain value. */
export function takesRamp(attribute: string, expression: string): boolean {
	if (!attribute.startsWith('data-')) return false;
	if (findRamp(expression)) return true;
	return /^data-style-(?:[a-z-]+-)?color$/.test(attribute) && !!expression.trim() && !/['"|]/.test(expression);
}

/** Null when a line is not a stop, so the file stays text. */
export function parseRampFile(text: string): GradientStop[] | null {
	const lines = text.split('\n').map((line) => line.trim()).filter(Boolean);
	const stops = lines.length ? parseStops(lines, 1) : null;
	return stops && inOrder(stops);
}

export function formatRampFile(stops: GradientStop[]): string {
	return written(stops).join('\n') + '\n';
}
