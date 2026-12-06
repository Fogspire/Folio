/*
 * Keyframes, animations and transitions as spans of RCSS, and the edits the Timeline makes to them.
 *
 * Moving a key rewrites its percentage, changing a value rewrites that declaration, and a new duration,
 * delay or easing replaces one token of the shorthand. Each is the smallest span that says it, so the
 * stylesheet reads as if it had been typed.
 */

import { applyEdits, Declaration, findDeclarations, Range, Rule, setDeclaration } from './rcss';

/** RmlUi's easing names. CSS's `ease` and `cubic-bezier()` do not exist here. */
export const TWEENS = ['back', 'bounce', 'circular', 'cubic', 'elastic', 'exponential', 'linear', 'quadratic', 'quartic', 'quintic', 'sine']
	.flatMap((family) => ['in', 'out', 'in-out'].map((direction) => `${family}-${direction}`));

export interface KeyframeStop {
	/** Each offset the selector names, 0 to 1: `0%, 100%` is two. */
	offsets: number[];
	selectorStart: number;
	selectorEnd: number;
	bodyStart: number;
	bodyEnd: number;
	declarations: Declaration[];
}

export interface KeyframesBlock {
	name: string;
	start: number;
	end: number;
	line: number;
	stops: KeyframeStop[];
}

function skip(text: string, at: number): number {
	if (text.startsWith('/*', at)) {
		const end = text.indexOf('*/', at + 2);
		return end === -1 ? text.length : end + 2;
	}
	return at;
}

/** Where the brace that closes the block opened at `open` is. */
function closing(text: string, open: number, limit: number): number {
	let depth = 1;
	let at = open + 1;
	while (at < limit && depth > 0) {
		const skipped = skip(text, at);
		if (skipped !== at) {
			at = skipped;
			continue;
		}
		if (text[at] === '{') depth += 1;
		else if (text[at] === '}') depth -= 1;
		at += 1;
	}
	return depth === 0 ? at - 1 : limit;
}

function offsetOf(token: string): number | null {
	const word = token.trim().toLowerCase();
	if (word === 'from') return 0;
	if (word === 'to') return 1;
	const match = /^(-?[\d.]+)%$/.exec(word);
	return match ? Number(match[1]) / 100 : null;
}

/** Every `@keyframes` block in a range, with each stop's selector and declarations. */
export function findKeyframes(text: string, range: Range = { from: 0, to: text.length }): KeyframesBlock[] {
	const out: KeyframesBlock[] = [];
	const pattern = /@keyframes\s+([A-Za-z_][\w-]*)\s*\{/g;
	pattern.lastIndex = range.from;
	let match: RegExpExecArray | null;
	while ((match = pattern.exec(text)) && match.index < range.to) {
		const open = match.index + match[0].length - 1;
		const close = closing(text, open, range.to);
		const block: KeyframesBlock = {
			name: match[1], start: match.index, end: Math.min(close + 1, range.to), stops: [],
			line: text.slice(0, match.index).split('\n').length,
		};
		let at = open + 1;
		let selectorStart = at;
		while (at < close) {
			const skipped = skip(text, at);
			if (skipped !== at) {
				if (!text.slice(selectorStart, at).trim()) selectorStart = skipped;
				at = skipped;
				continue;
			}
			if (text[at] === '{') {
				const bodyEnd = closing(text, at, close);
				const raw = text.slice(selectorStart, at);
				const lead = raw.length - raw.trimStart().length;
				const selector = raw.trim();
				const offsets = selector.split(',').map(offsetOf);
				if (offsets.every((offset) => offset !== null)) {
					block.stops.push({
						offsets: offsets as number[],
						selectorStart: selectorStart + lead,
						selectorEnd: selectorStart + lead + selector.length,
						bodyStart: at + 1,
						bodyEnd,
						declarations: findDeclarations(text, at + 1, bodyEnd),
					});
				}
				at = bodyEnd + 1;
				selectorStart = at;
				continue;
			}
			at += 1;
		}
		out.push(block);
		pattern.lastIndex = Math.max(close, match.index + 1);
	}
	return out;
}

interface Token {
	text: string;
	start: number;
	end: number;
}

/** Splits a value on commas, then on whitespace, keeping where each token sits. */
function tokenise(value: string, base: number): { start: number; end: number; tokens: Token[] }[] {
	const parts: { start: number; end: number; tokens: Token[] }[] = [];
	let start = 0;
	for (const piece of value.split(',')) {
		const tokens: Token[] = [];
		const pattern = /\S+/g;
		let match: RegExpExecArray | null;
		while ((match = pattern.exec(piece))) tokens.push({ text: match[0], start: base + start + match.index, end: base + start + match.index + match[0].length });
		parts.push({ start: base + start, end: base + start + piece.length, tokens });
		start += piece.length + 1;
	}
	return parts;
}

function seconds(token: string): number | null {
	const match = /^(-?[\d.]+)(s|ms)$/.exec(token);
	if (!match) return null;
	return Number(match[1]) / (match[2] === 'ms' ? 1000 : 1);
}

export interface Timing {
	duration: number;
	delay: number;
	easing: string;
	/** Where each token is in the whole text, null when it is not written. */
	durationAt: Token | null;
	delayAt: Token | null;
	easingAt: Token | null;
	/** The end of the whole part, where a missing token is appended. */
	end: number;
}

export interface AnimationPart extends Timing {
	name: string;
	/** Infinity for `infinite`. */
	iterations: number;
	alternate: boolean;
}

export interface TransitionPart extends Timing {
	properties: string[];
}

function timing(tokens: Token[], end: number): Timing {
	const times = tokens.filter((token) => seconds(token.text) !== null);
	const easing = tokens.find((token) => TWEENS.includes(token.text)) ?? null;
	return {
		duration: times[0] ? seconds(times[0].text)! : 0,
		delay: times[1] ? seconds(times[1].text)! : 0,
		easing: easing?.text ?? 'linear-in-out',
		durationAt: times[0] ?? null,
		delayAt: times[1] ?? null,
		easingAt: easing,
		end,
	};
}

/** The `animation` shorthand: `<duration> <tween> <delay> <iterations | infinite> alternate paused <name>`, any order. */
export function parseAnimation(value: string, base = 0): AnimationPart[] {
	return tokenise(value, base).filter((part) => part.tokens.length).map((part) => {
		const rest = part.tokens.filter((token) => seconds(token.text) === null && !TWEENS.includes(token.text));
		const count = rest.find((token) => token.text === 'infinite' || /^\d+$/.test(token.text));
		const name = rest.filter((token) => token !== count && token.text !== 'alternate' && token.text !== 'paused').pop();
		return {
			...timing(part.tokens, part.tokens[part.tokens.length - 1].end),
			name: name?.text ?? '',
			iterations: !count ? 1 : count.text === 'infinite' ? Infinity : Number(count.text),
			alternate: rest.some((token) => token.text === 'alternate'),
		};
	});
}

/** The `transition` shorthand: `<property>... <duration> <tween> <delay>`. */
export function parseTransition(value: string, base = 0): TransitionPart[] {
	return tokenise(value, base).filter((part) => part.tokens.length).map((part) => ({
		...timing(part.tokens, part.tokens[part.tokens.length - 1].end),
		properties: part.tokens.filter((token) => seconds(token.text) === null && !TWEENS.includes(token.text) && !/^[\d.]+$/.test(token.text)).map((token) => token.text),
	}));
}

/** Seconds written the way RCSS wants them: always `s`, never `ms`, which RmlUi reads as something else. */
export function formatSeconds(value: number): string {
	return `${Number(Math.max(0, value).toFixed(3))}s`;
}

function formatOffset(offset: number): string {
	const clamped = Math.min(1, Math.max(0, offset));
	return `${Number((clamped * 100).toFixed(2))}%`;
}

export const timelineEdits = {
	/**
	 * Moves one offset of a stop. A `from` or `to` that moves becomes a percentage, and one moved back to
	 * either end is written as a percentage too, which reads the same to RmlUi and keeps the edit one span.
	 */
	moveStop(text: string, block: KeyframesBlock, stopIndex: number, offsetIndex: number, offset: number): string {
		const stop = block.stops[stopIndex];
		const selector = text.slice(stop.selectorStart, stop.selectorEnd);
		const pieces = selector.split(',');
		let at = stop.selectorStart;
		for (let index = 0; index < offsetIndex; index++) at += pieces[index].length + 1;
		const piece = pieces[offsetIndex];
		const lead = piece.length - piece.trimStart().length;
		const word = piece.trim();
		return applyEdits(text, [{ from: at + lead, to: at + lead + word.length, text: formatOffset(offset) }]);
	},

	/** Sets one property at one stop, in place when it is there and on a new line when it is not. */
	setStopValue(text: string, stop: KeyframeStop, property: string, value: string): string {
		const rule: Rule = { selector: '', bareSelector: '', selectorStart: stop.selectorStart, bodyStart: stop.bodyStart, bodyEnd: stop.bodyEnd, line: 0 };
		return applyEdits(text, [setDeclaration(text, rule, property, value)]);
	},

	/** Replaces one timing of one part of an `animation` or `transition` value, adding the token when it is missing. */
	setTiming(text: string, part: Timing, field: 'duration' | 'delay' | 'easing', value: number | string): string {
		const written = field === 'easing' ? String(value) : formatSeconds(Number(value));
		const existing = field === 'duration' ? part.durationAt : field === 'delay' ? part.delayAt : part.easingAt;
		if (existing) return applyEdits(text, [{ from: existing.start, to: existing.end, text: written }]);

		// A delay needs a duration before it, or RmlUi reads it as the duration.
		if (field === 'delay' && !part.durationAt) {
			return applyEdits(text, [{ from: part.end, to: part.end, text: ` ${formatSeconds(part.duration)} ${written}` }]);
		}
		const after = field === 'delay' ? (part.easingAt && part.easingAt.start > part.durationAt!.start ? part.easingAt : part.durationAt) : part.durationAt;
		const at = after ? after.end : part.end;
		return applyEdits(text, [{ from: at, to: at, text: ' ' + written }]);
	},
};

/** The parts of a declaration's value, with spans in the whole text. */
export function partsOf(text: string, declaration: Declaration): (AnimationPart | TransitionPart)[] {
	const value = text.slice(declaration.valueStart, declaration.valueEnd);
	return declaration.name === 'animation' ? parseAnimation(value, declaration.valueStart) : parseTransition(value, declaration.valueStart);
}
