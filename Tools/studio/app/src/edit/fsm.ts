/*
 * Reading a state machine's text and changing it in place.
 *
 * The same rules as the RCSS edits beside it: each change replaces the smallest span it can, keeps
 * comments, indentation and order, and refuses rather than guesses. A machine is meant to be written
 * by hand as often as by the graph, so the graph must never reformat it.
 *
 * The runtime's parser is FolioCore/FolioMachine.h. This one reads the same syntax and keeps where each
 * piece sits, which the runtime has no need for.
 */

import { applyEdits, newlineOf, Range, TextEdit } from './rcss';

export type InputType = 'bool' | 'number' | 'trigger' | 'enum';
export type TransitionKind = 'trigger' | 'end' | 'after' | 'when';

/** A statement, `head;`, or a block, `head { body }`, with where each part sits. */
interface Item {
	head: string;
	/** From the first character of the head to just past its `;` or `}`. */
	start: number;
	end: number;
	block: { start: number; end: number } | null;
	line: number;
}

export interface MachineInput {
	name: string;
	type: InputType;
	/** As written: `true`, `0.5`, an enum value, or empty. */
	initial: string;
	options: string[];
	start: number;
	end: number;
	line: number;
}

export interface MachineTransition {
	kind: TransitionKind;
	/** The trigger for `on`, the selector for `on end`, the time for `after`, the condition for `when`. */
	event: string;
	target: string;
	/** The `if` condition; for `when` this is empty and the condition is `event`. */
	condition: string;
	start: number;
	end: number;
	line: number;
}

export interface MachineState {
	name: string;
	classes: string;
	announce: string;
	at: { x: number; y: number } | null;
	transitions: MachineTransition[];
	start: number;
	end: number;
	bodyStart: number;
	bodyEnd: number;
	line: number;
}

export interface Machine {
	/** As written, or empty when the first state is the initial one. */
	initial: string;
	inputs: MachineInput[];
	states: MachineState[];
	/** `state * { }`, whose transitions every state takes. */
	any: MachineState | null;
}

function lineOf(text: string, offset: number): number {
	let line = 1;
	for (let index = text.indexOf('\n'); index !== -1 && index < offset; index = text.indexOf('\n', index + 1)) line += 1;
	return line;
}

/** Steps over a comment or a string so neither can end a statement. */
function skip(text: string, at: number): number {
	if (text.startsWith('/*', at)) {
		const end = text.indexOf('*/', at + 2);
		return end === -1 ? text.length : end + 2;
	}
	const quote = text[at];
	if (quote === '"' || quote === "'") {
		let end = at + 1;
		while (end < text.length && text[end] !== quote && text[end] !== '\n') end += text[end] === '\\' ? 2 : 1;
		return Math.min(end + 1, text.length);
	}
	return at;
}

function items(text: string, range: Range): Item[] {
	const out: Item[] = [];
	let at = range.from;
	let start = -1;

	while (at < range.to) {
		const skipped = skip(text, at);
		if (skipped !== at) {
			// A comment before a statement is not part of it; a string inside one is.
			if (start === -1 && !text.startsWith('/*', at)) start = at;
			at = skipped;
			continue;
		}
		const character = text[at];
		if (character === ';') {
			if (start !== -1) out.push({ head: text.slice(start, at).trim(), start, end: at + 1, block: null, line: lineOf(text, start) });
			start = -1;
			at += 1;
			continue;
		}
		if (character === '{') {
			let depth = 1;
			let end = at + 1;
			while (end < range.to && depth > 0) {
				const inner = skip(text, end);
				if (inner !== end) {
					end = inner;
					continue;
				}
				if (text[end] === '{') depth += 1;
				else if (text[end] === '}') depth -= 1;
				end += 1;
			}
			const from = start === -1 ? at : start;
			out.push({
				head: text.slice(from, at).trim(),
				start: from,
				end,
				block: { start: at + 1, end: depth === 0 ? end - 1 : end },
				line: lineOf(text, from),
			});
			start = -1;
			at = end;
			continue;
		}
		if (start === -1 && !/\s/.test(character)) start = at;
		at += 1;
	}
	if (start !== -1 && text.slice(start, range.to).trim()) {
		out.push({ head: text.slice(start, range.to).trim(), start, end: range.to, block: null, line: lineOf(text, start) });
	}
	return out;
}

function unquote(value: string): string {
	const match = /^(["'])(.*)\1/.exec(value.trim());
	return match ? match[2].replace(/\\(.)/g, '$1') : value.trim();
}

export function parseTransition(head: string): Omit<MachineTransition, 'start' | 'end' | 'line'> | null {
	const arrow = head.indexOf('->');
	if (arrow === -1) return null;
	const left = head.slice(0, arrow).trim();
	const right = head.slice(arrow + 2).trim();
	const tail = /^([A-Za-z_][\w-]*)(?:\s+if\s+([\s\S]+))?$/.exec(right);
	if (!tail) return null;
	const target = tail[1];
	const condition = (tail[2] ?? '').trim();

	let match: RegExpExecArray | null;
	if ((match = /^when\s+([\s\S]+)$/.exec(left))) return { kind: 'when', event: match[1].trim(), target, condition: '' };
	if ((match = /^after\s+(\S+)$/.exec(left))) return { kind: 'after', event: match[1], target, condition };
	if ((match = /^on\s+end(?:\s+([\s\S]+))?$/.exec(left))) return { kind: 'end', event: (match[1] ?? '').trim(), target, condition };
	if ((match = /^on\s+([A-Za-z_][\w-]*)$/.exec(left))) return { kind: 'trigger', event: match[1], target, condition };
	return null;
}

function parseState(text: string, item: Item, name: string): MachineState {
	const state: MachineState = {
		name, classes: '', announce: '', at: null, transitions: [],
		start: item.start, end: item.end, bodyStart: item.block!.start, bodyEnd: item.block!.end, line: item.line,
	};
	for (const inner of items(text, { from: item.block!.start, to: item.block!.end })) {
		if (inner.block) continue;
		const transition = parseTransition(inner.head);
		if (transition) {
			state.transitions.push({ ...transition, start: inner.start, end: inner.end, line: inner.line });
			continue;
		}
		const colon = inner.head.lastIndexOf(':');
		if (colon === -1) continue;
		const key = inner.head.slice(0, colon).trim();
		const value = inner.head.slice(colon + 1).trim();
		if (key === 'class') state.classes = state.classes ? state.classes + ' ' + value : value;
		else if (key === 'announce') state.announce = unquote(value);
		else if (key === 'at') {
			const [x, y] = value.split(/\s+/).map(Number);
			if (Number.isFinite(x) && Number.isFinite(y)) state.at = { x, y };
		}
	}
	return state;
}

function parseInput(item: Item): MachineInput | null {
	const match = /^input\s+([A-Za-z_][\w-]*)\s*:\s*([\s\S]*)$/.exec(item.head);
	if (!match) return null;
	const rest = match[2].trim();
	const base = { name: match[1], start: item.start, end: item.end, line: item.line };
	const enumeration = /^enum\s*\(([^)]*)\)\s*(\S*)$/.exec(rest);
	if (enumeration) {
		return { ...base, type: 'enum', options: enumeration[1].split(/[\s,]+/).filter(Boolean), initial: enumeration[2] };
	}
	const [type, initial = ''] = rest.split(/\s+/);
	if (type !== 'bool' && type !== 'number' && type !== 'trigger') return null;
	return { ...base, type, options: [], initial };
}

/** Reads a machine from a file, or from the text of a `<machine>` element inside a document. */
export function parseMachine(text: string, range: Range = { from: 0, to: text.length }): Machine {
	const machine: Machine = { initial: '', inputs: [], states: [], any: null };
	for (const item of items(text, range)) {
		if (item.block) {
			const head = /^state\s+(\*|[A-Za-z_][\w-]*)$/.exec(item.head);
			if (!head) continue;
			if (head[1] === '*') machine.any = parseState(text, item, '*');
			else if (!machine.states.some((state) => state.name === head[1])) machine.states.push(parseState(text, item, head[1]));
			continue;
		}
		const initial = /^initial\s*:\s*(\S+)$/.exec(item.head);
		if (initial) machine.initial = initial[1];
		const input = parseInput(item);
		if (input) machine.inputs.push(input);
	}
	return machine;
}

/** The state a machine starts in: the one `initial:` names, or else the first. */
export function initialState(machine: Machine): string {
	return machine.states.some((state) => state.name === machine.initial) ? machine.initial : machine.states[0]?.name ?? '';
}

/** Every `<machine>` element's text in a document, in order, as ranges. */
export function inlineMachines(text: string): (Range & { name: string })[] {
	const out: (Range & { name: string })[] = [];
	const pattern = /<machine\b([^>]*)>([\s\S]*?)<\/machine>/g;
	let match: RegExpExecArray | null;
	while ((match = pattern.exec(text))) {
		const from = match.index + match[0].indexOf('>') + 1;
		out.push({ from, to: from + match[2].length, name: /\bname\s*=\s*"([^"]*)"/.exec(match[1])?.[1] ?? '' });
	}
	return out;
}

// Writing.

export function transitionText(transition: Pick<MachineTransition, 'kind' | 'event' | 'target' | 'condition'>): string {
	const guard = transition.condition.trim() ? ' if ' + transition.condition.trim() : '';
	switch (transition.kind) {
		case 'when': return `when ${transition.event.trim()} -> ${transition.target}`;
		case 'after': return `after ${transition.event.trim()} -> ${transition.target}${guard}`;
		case 'end': return `on end${transition.event.trim() ? ' ' + transition.event.trim() : ''} -> ${transition.target}${guard}`;
		default: return `on ${transition.event.trim()} -> ${transition.target}${guard}`;
	}
}

export function inputText(input: Pick<MachineInput, 'name' | 'type' | 'initial' | 'options'>): string {
	const initial = input.initial.trim() ? ' ' + input.initial.trim() : '';
	if (input.type === 'enum') return `input ${input.name}: enum(${input.options.join(', ')})${initial}`;
	if (input.type === 'trigger') return `input ${input.name}: trigger`;
	return `input ${input.name}: ${input.type}${initial}`;
}

/** The indent of the line an offset is on. */
function indentAt(text: string, offset: number): string {
	return /^[ \t]*/.exec(text.slice(text.lastIndexOf('\n', offset - 1) + 1))![0];
}

/** The indent statements inside a block use, from the first one there, or one step past the block's own. */
function innerIndent(text: string, state: MachineState): string {
	const match = /\n([ \t]+)\S/.exec(text.slice(state.bodyStart, state.bodyEnd));
	if (match) return match[1];
	const outer = indentAt(text, state.start);
	return outer + (outer.includes(' ') && !outer.includes('\t') ? '    ' : '\t');
}

/** Past a comment trailing a statement on its line, so a statement inserted after it does not take the comment. */
function afterTrailingComment(text: string, end: number): number {
	const lineEnd = text.indexOf('\n', end);
	const rest = text.slice(end, lineEnd === -1 ? text.length : lineEnd).replace(/\r$/, '');
	return /^\s*(\/\*.*?\*\/\s*)*$/.test(rest) ? end + rest.length : end;
}

/** Removes a statement, and the line it had to itself. */
function removeSpan(text: string, start: number, end: number): TextEdit {
	const lineStart = text.lastIndexOf('\n', start - 1) + 1;
	let lineEnd = text.indexOf('\n', end);
	if (lineEnd === -1) lineEnd = text.length;
	if (text.slice(lineStart, start).trim() === '' && text.slice(end, lineEnd).trim() === '') {
		return { from: lineStart, to: Math.min(lineEnd + 1, text.length), text: '' };
	}
	const trailing = /^[ \t]*/.exec(text.slice(end))![0].length;
	return { from: start, to: end + trailing, text: '' };
}

/** Puts a statement at the end of a state's body, after the last statement, matching how the block is written. */
function appendToState(text: string, state: MachineState, statement: string): TextEdit {
	const body = text.slice(state.bodyStart, state.bodyEnd);
	const inner = items(text, { from: state.bodyStart, to: state.bodyEnd });
	if (!body.includes('\n')) {
		const last = inner[inner.length - 1];
		if (!last) return { from: state.bodyStart, to: state.bodyEnd, text: ` ${statement}; ` };
		return { from: last.end, to: last.end, text: ` ${statement};` };
	}
	const newline = newlineOf(text);
	const indent = innerIndent(text, state);
	const last = inner[inner.length - 1];
	if (!last) {
		// An empty multi-line block: the statement goes on its own line before the closing brace's.
		const closing = text.lastIndexOf('\n', state.bodyEnd - 1);
		return { from: closing, to: closing, text: `${newline}${indent}${statement};` };
	}
	const at = afterTrailingComment(text, last.end);
	return { from: at, to: at, text: `${newline}${indent}${statement};` };
}

function findState(machine: Machine, name: string): MachineState | null {
	return name === '*' ? machine.any : machine.states.find((state) => state.name === name) ?? null;
}

/** Sets or removes a `key: value;` statement in a state. */
function setStateValue(text: string, machine: Machine, name: string, key: string, value: string | null): TextEdit | null {
	const state = findState(machine, name);
	if (!state) return null;
	const existing = items(text, { from: state.bodyStart, to: state.bodyEnd })
		.filter((item) => !item.block && !parseTransition(item.head) && item.head.slice(0, item.head.lastIndexOf(':')).trim() === key)
		.pop();
	if (value === null) return existing ? removeSpan(text, existing.start, existing.end) : null;
	if (existing) return { from: existing.start, to: existing.end, text: `${key}: ${value};` };
	return appendToState(text, state, `${key}: ${value}`);
}

const NAME = /^[A-Za-z_][\w-]*$/;

/**
 * The edits that do one thing to a machine. Each returns the new text, or null when the change cannot
 * be made as asked (a name that is taken, a state that is not there), so a caller never writes a guess.
 */
export const machineEdits = {
	addState(text: string, range: Range, name: string, at?: { x: number; y: number }): string | null {
		const machine = parseMachine(text, range);
		if (!NAME.test(name) || findState(machine, name)) return null;
		const newline = newlineOf(text);
		const last = machine.states[machine.states.length - 1] ?? machine.any;
		const indent = last ? indentAt(text, last.start) : range.from > 0 ? indentAt(text, range.to) + '\t' : '';
		const inner = last ? innerIndent(text, last) : indent + '\t';
		const body = at ? `${newline}${inner}at: ${Math.round(at.x)} ${Math.round(at.y)};${newline}${indent}` : ' ';
		const block = `state ${name} {${body}}`;
		if (last) return applyEdits(text, [{ from: last.end, to: last.end, text: `${newline}${newline}${indent}${block}` }]);
		const tail = /\s*$/.exec(text.slice(range.from, range.to))![0].length;
		const insertAt = range.to - tail;
		const before = text.slice(range.from, insertAt).trim() ? newline + newline : range.from > 0 ? newline : '';
		return applyEdits(text, [{ from: insertAt, to: insertAt, text: `${before}${indent}${block}${range.from > 0 ? '' : newline}` }]);
	},

	/** Renames a state and every transition into it, and `initial:` when it names it. */
	renameState(text: string, range: Range, from: string, to: string): string | null {
		const machine = parseMachine(text, range);
		const state = findState(machine, from);
		if (!state || from === '*' || !NAME.test(to) || findState(machine, to)) return null;
		const edits: TextEdit[] = [];
		const head = text.slice(state.start, state.bodyStart);
		const nameAt = state.start + head.search(new RegExp(`\\b${from}\\b`));
		edits.push({ from: nameAt, to: nameAt + from.length, text: to });
		for (const each of [...machine.states, ...(machine.any ? [machine.any] : [])]) {
			for (const transition of each.transitions) {
				if (transition.target !== from) continue;
				const statement = text.slice(transition.start, transition.end);
				const arrow = statement.indexOf('->');
				const offset = statement.slice(arrow).search(new RegExp(`\\b${from}\\b`));
				const at = transition.start + arrow + offset;
				edits.push({ from: at, to: at + from.length, text: to });
			}
		}
		for (const item of items(text, range)) {
			if (!item.block && /^initial\s*:/.test(item.head) && item.head.endsWith(from)) {
				const at = item.start + text.slice(item.start, item.end).lastIndexOf(from);
				edits.push({ from: at, to: at + from.length, text: to });
			}
		}
		return applyEdits(text, edits);
	},

	/** Removes a state, every transition into it, and `initial:` when it named it. */
	removeState(text: string, range: Range, name: string): string | null {
		const machine = parseMachine(text, range);
		const state = findState(machine, name);
		if (!state) return null;
		const edits: TextEdit[] = [];
		// The blank line that separated it from the block above goes with it.
		const removal = removeSpan(text, state.start, state.end);
		const before = text.slice(0, removal.from);
		const blank = /\r?\n[ \t]*\r?\n[ \t]*$/.exec(before);
		edits.push(blank && removal.text === '' ? { ...removal, from: removal.from - blank[0].length + blank[0].indexOf('\n') + 1 } : removal);
		for (const each of [...machine.states, ...(machine.any ? [machine.any] : [])]) {
			if (each === state) continue;
			for (const transition of each.transitions) if (transition.target === name) edits.push(removeSpan(text, transition.start, transition.end));
		}
		for (const item of items(text, range)) {
			if (!item.block && /^initial\s*:/.test(item.head) && item.head.split(':')[1].trim() === name) edits.push(removeSpan(text, item.start, item.end));
		}
		return applyEdits(text, edits);
	},

	setInitial(text: string, range: Range, name: string): string | null {
		const machine = parseMachine(text, range);
		if (!findState(machine, name)) return null;
		const existing = items(text, range).find((item) => !item.block && /^initial\s*:/.test(item.head));
		if (existing) return applyEdits(text, [{ from: existing.start, to: existing.end, text: `initial: ${name};` }]);
		const first = items(text, range)[0];
		const newline = newlineOf(text);
		const at = first ? first.start : range.from;
		const indent = first ? indentAt(text, first.start) : '';
		return applyEdits(text, [{ from: at, to: at, text: `initial: ${name};${newline}${newline}${indent}` }]);
	},

	/** Where Studio draws a state. Written only once someone moves it. */
	setPosition(text: string, range: Range, name: string, x: number, y: number): string | null {
		const edit = setStateValue(text, parseMachine(text, range), name, 'at', `${Math.round(x)} ${Math.round(y)}`);
		return edit ? applyEdits(text, [edit]) : null;
	},

	setClasses(text: string, range: Range, name: string, classes: string): string | null {
		const value = classes.trim().split(/\s+/).filter(Boolean).join(' ');
		const edit = setStateValue(text, parseMachine(text, range), name, 'class', value || null);
		return edit ? applyEdits(text, [edit]) : text;
	},

	setAnnounce(text: string, range: Range, name: string, line: string): string | null {
		const value = line.trim() ? `"${line.trim().replace(/(["\\])/g, '\\$1')}"` : null;
		const edit = setStateValue(text, parseMachine(text, range), name, 'announce', value);
		return edit ? applyEdits(text, [edit]) : text;
	},

	addTransition(text: string, range: Range, state: string, transition: Pick<MachineTransition, 'kind' | 'event' | 'target' | 'condition'>): string | null {
		const found = findState(parseMachine(text, range), state);
		return found ? applyEdits(text, [appendToState(text, found, transitionText(transition))]) : null;
	},

	/** Rewrites one transition, keeping the rest of its line as it was. */
	setTransition(text: string, range: Range, state: string, index: number, transition: Pick<MachineTransition, 'kind' | 'event' | 'target' | 'condition'>): string | null {
		const existing = findState(parseMachine(text, range), state)?.transitions[index];
		if (!existing) return null;
		return applyEdits(text, [{ from: existing.start, to: existing.end, text: transitionText(transition) + ';' }]);
	},

	removeTransition(text: string, range: Range, state: string, index: number): string | null {
		const existing = findState(parseMachine(text, range), state)?.transitions[index];
		return existing ? applyEdits(text, [removeSpan(text, existing.start, existing.end)]) : null;
	},

	addInput(text: string, range: Range, input: Pick<MachineInput, 'name' | 'type' | 'initial' | 'options'>): string | null {
		const machine = parseMachine(text, range);
		if (!NAME.test(input.name) || machine.inputs.some((each) => each.name === input.name)) return null;
		const newline = newlineOf(text);
		const last = machine.inputs[machine.inputs.length - 1];
		if (last) {
			const at = afterTrailingComment(text, last.end);
			return applyEdits(text, [{ from: at, to: at, text: `${newline}${indentAt(text, last.start)}${inputText(input)};` }]);
		}
		// The first input goes above the first state, after `initial:` when there is one.
		const all = items(text, range);
		const initial = all.find((item) => !item.block && /^initial\s*:/.test(item.head));
		if (initial) return applyEdits(text, [{ from: initial.end, to: initial.end, text: `${newline}${newline}${indentAt(text, initial.start)}${inputText(input)};` }]);
		const first = all[0];
		const at = first ? first.start : range.from;
		const indent = first ? indentAt(text, first.start) : '';
		return applyEdits(text, [{ from: at, to: at, text: `${inputText(input)};${newline}${newline}${indent}` }]);
	},

	setInput(text: string, range: Range, name: string, input: Pick<MachineInput, 'name' | 'type' | 'initial' | 'options'>): string | null {
		const machine = parseMachine(text, range);
		const existing = machine.inputs.find((each) => each.name === name);
		if (!existing || !NAME.test(input.name) || (input.name !== name && machine.inputs.some((each) => each.name === input.name))) return null;
		return applyEdits(text, [{ from: existing.start, to: existing.end, text: inputText(input) + ';' }]);
	},

	removeInput(text: string, range: Range, name: string): string | null {
		const existing = parseMachine(text, range).inputs.find((each) => each.name === name);
		return existing ? applyEdits(text, [removeSpan(text, existing.start, existing.end)]) : null;
	},
};

/** A new machine file: one state, ready to be drawn on. */
export function blankMachine(): string {
	return `/* States, inputs and transitions. Each state sets folio-state on its element; the stylesheet animates it. */

input toggle: trigger;

state idle {
	on toggle -> active;
}

state active {
	on toggle -> idle;
}
`;
}
