import { useEffect, useMemo, useRef, useState } from 'react';
import type { RunningMachine } from '../engine';
import {
	inlineMachines, initialState, Machine, MachineState, MachineTransition, machineEdits, parseMachine, TransitionKind,
} from '../edit/fsm';
import type { Range } from '../edit/rcss';
import { accelerator, popup, runCommand } from '../commands';
import { noteEdit } from '../edit/commands';
import { basename, extension, relativeTo } from '../paths';
import { clockWatchers, createFile, deleteFile, documentsUsingMachine, engine, getModel, openFile, peekModel, replaceText, resolveSourcePath, select, setHover, store } from '../session';

/** How often the panel reads the running machines, often enough to watch a transition land. */
const POLL_MS = 150;
const NODE_W = 132;
const NODE_H = 40;
const COLUMN = 250;
const ROW = 96;
const MARGIN = 32;
// How many characters fit across a node, for the name and for the classes under it.
const NAME_CHARS = 16;
const CLASS_CHARS = 17;

function fit(text: string, chars: number): string {
	return text.length > chars ? text.slice(0, chars - 1) + '…' : text;
}

/** A machine Studio can edit: a `.fsm` file, or the nth `<machine>` inside a document. */
interface Source {
	path: string;
	/** Which `<machine>` in the document, or -1 for a whole file. */
	index: number;
	label: string;
}

type Selection = { state: string; transition: number | null } | null;

function sameSource(a: Source | null, b: Source | null): boolean {
	return !!a && !!b && a.path.toLowerCase() === b.path.toLowerCase() && a.index === b.index;
}

function rangeOf(text: string, source: Source): Range | null {
	if (source.index < 0) return { from: 0, to: text.length };
	return inlineMachines(text)[source.index] ?? null;
}

/** Where each state is drawn: where it was put, else in columns by how many steps it is from the initial state. */
function layout(machine: Machine): Map<string, { x: number; y: number }> {
	const out = new Map<string, { x: number; y: number }>();
	const depth = new Map<string, number>();
	const start = initialState(machine);
	const queue = start ? [start] : [];
	if (start) depth.set(start, 0);
	while (queue.length) {
		const name = queue.shift()!;
		const state = machine.states.find((each) => each.name === name);
		for (const transition of state?.transitions ?? []) {
			if (!depth.has(transition.target) && machine.states.some((each) => each.name === transition.target)) {
				depth.set(transition.target, depth.get(name)! + 1);
				queue.push(transition.target);
			}
		}
	}
	const deepest = Math.max(0, ...depth.values());
	const rows = new Map<number, number>();
	for (const state of machine.states) {
		const column = depth.get(state.name) ?? deepest + 1;
		const row = rows.get(column) ?? 0;
		rows.set(column, row + 1);
		out.set(state.name, state.at ?? { x: MARGIN + column * COLUMN, y: MARGIN + row * ROW });
	}
	return out;
}

function eventLabel(transition: MachineTransition): string {
	const guard = transition.condition ? ` if ${transition.condition}` : '';
	switch (transition.kind) {
		case 'when': return 'when ' + transition.event;
		case 'after': return transition.event + guard;
		case 'end': return 'end' + (transition.event ? ' ' + transition.event : '') + guard;
		default: return transition.event + guard;
	}
}

function uniqueName(taken: string[], base: string): string {
	if (!taken.includes(base)) return base;
	for (let index = 2; ; index++) if (!taken.includes(base + index)) return base + index;
}

/** The running machine read from this source, if the document on the canvas has one. */
function runningFor(source: Source | null, running: RunningMachine[]): RunningMachine | null {
	if (!source) return null;
	const matching = running.filter((machine) => resolveSourcePath(machine.source)?.toLowerCase() === source.path.toLowerCase());
	return matching[Math.max(0, source.index)] ?? null;
}

function Graph({ machine, running, selection, onSelect, apply }: {
	machine: Machine;
	running: RunningMachine | null;
	selection: Selection;
	onSelect: (selection: Selection) => void;
	apply: (edit: (text: string, range: Range) => string | null) => void;
}) {
	const positions = useMemo(() => layout(machine), [machine]);
	const [drag, setDrag] = useState<{ state: string; dx: number; dy: number; x: number; y: number; moved: boolean } | null>(null);
	const [link, setLink] = useState<{ from: string; x: number; y: number } | null>(null);
	const svg = useRef<SVGSVGElement>(null);
	// The graph's offset in the view, moved by dragging with the middle or right button. A right-click
	// that does not move opens the menu for what it was on, once the button comes up.
	const [pan, setPan] = useState({ x: 0, y: 0 });
	const [panning, setPanning] = useState<{ x: number; y: number; from: { x: number; y: number }; menu: (() => void) | null } | null>(null);

	const at = (name: string) => (drag?.state === name ? { x: drag.x, y: drag.y } : positions.get(name) ?? { x: 0, y: 0 });
	const initial = initialState(machine);
	const triggers = machine.inputs.filter((input) => input.type === 'trigger').map((input) => input.name);

	const point = (event: React.MouseEvent | MouseEvent) => {
		const rect = svg.current!.getBoundingClientRect();
		return { x: event.clientX - rect.left - pan.x, y: event.clientY - rect.top - pan.y };
	};
	const stateAt = (x: number, y: number) => machine.states.find((state) => {
		const p = at(state.name);
		return x >= p.x && x <= p.x + NODE_W && y >= p.y && y <= p.y + NODE_H;
	});

	useEffect(() => {
		if (!panning) return;
		let moved = false;
		const move = (event: MouseEvent) => {
			moved ||= Math.abs(event.clientX - panning.x) + Math.abs(event.clientY - panning.y) > 3;
			setPan({ x: panning.from.x + event.clientX - panning.x, y: panning.from.y + event.clientY - panning.y });
		};
		const up = () => {
			setPanning(null);
			if (!moved) panning.menu?.();
		};
		window.addEventListener('mousemove', move);
		window.addEventListener('mouseup', up);
		return () => {
			window.removeEventListener('mousemove', move);
			window.removeEventListener('mouseup', up);
		};
	}, [panning]);

	useEffect(() => {
		if (!drag && !link) return;
		const move = (event: MouseEvent) => {
			const p = point(event);
			if (drag) setDrag({ ...drag, x: Math.max(0, p.x - drag.dx), y: Math.max(0, p.y - drag.dy), moved: true });
			if (link) setLink({ ...link, x: p.x, y: p.y });
		};
		const up = (event: MouseEvent) => {
			if (drag?.moved) apply((text, range) => machineEdits.setPosition(text, range, drag.state, drag.x, drag.y));
			if (link) {
				const p = point(event);
				const target = stateAt(p.x, p.y);
				if (target) {
					const kind: TransitionKind = triggers.length ? 'trigger' : 'after';
					apply((text, range) => machineEdits.addTransition(text, range, link.from, { kind, event: triggers[0] ?? '1s', target: target.name, condition: '' }));
					const from = machine.states.find((state) => state.name === link.from);
					onSelect({ state: link.from, transition: from ? from.transitions.length : null });
				}
			}
			setDrag(null);
			setLink(null);
		};
		window.addEventListener('mousemove', move);
		window.addEventListener('mouseup', up);
		return () => {
			window.removeEventListener('mousemove', move);
			window.removeEventListener('mouseup', up);
		};
	});

	const addStateAt = (p: { x: number; y: number }) => {
		const name = uniqueName(machine.states.map((state) => state.name), 'state');
		apply((text, range) => machineEdits.addState(text, range, name, { x: Math.round(p.x - NODE_W / 2), y: Math.round(p.y - NODE_H / 2) }));
		onSelect({ state: name, transition: null });
	};
	const stateMenu = async (name: string) => {
		const chosen = await popup([
			{ id: 'initial', label: 'Set as Initial State', enabled: name !== initial },
			{ separator: true },
			{ id: 'remove', label: 'Remove State', accelerator: 'Delete' },
		]);
		if (chosen === 'initial') apply((text, range) => machineEdits.setInitial(text, range, name));
		if (chosen === 'remove') {
			apply((text, range) => machineEdits.removeState(text, range, name));
			onSelect(null);
		}
	};
	const transitionMenu = async (name: string, index: number) => {
		const chosen = await popup([{ id: 'remove', label: 'Remove Transition', accelerator: 'Delete' }]);
		if (chosen === 'remove') {
			apply((text, range) => machineEdits.removeTransition(text, range, name, index));
			onSelect(null);
		}
	};
	// The menu for whatever a right-click landed on: a transition, a state, or empty space.
	const menuFor = (event: React.MouseEvent) => {
		const hit = (event.target as Element).closest('[data-state]');
		const name = hit?.getAttribute('data-state') ?? null;
		const transition = hit?.getAttribute('data-transition');
		const at = point(event);
		if (name !== null && transition != null) return () => { onSelect({ state: name, transition: Number(transition) }); transitionMenu(name, Number(transition)); };
		if (name !== null) return () => { onSelect({ state: name, transition: null }); stateMenu(name); };
		return () => { onSelect(null); backgroundMenu(at); };
	};
	const backgroundMenu = async (at: { x: number; y: number }) => {
		const chosen = await popup([
			{ id: 'add', label: 'Add State Here' },
			{ separator: true },
			{ id: 'undo', label: 'Undo', accelerator: accelerator('undo') },
			{ id: 'redo', label: 'Redo', accelerator: accelerator('redo') },
			{ separator: true },
			{ id: 'reset', label: 'Reset View', enabled: pan.x !== 0 || pan.y !== 0 },
		]);
		if (chosen === 'add') addStateAt(at);
		if (chosen === 'undo' || chosen === 'redo') runCommand(chosen);
		if (chosen === 'reset') setPan({ x: 0, y: 0 });
	};

	// Edges between the same two states fan out so their labels do not sit on each other.
	const pairs = new Map<string, number>();
	const edges = machine.states.flatMap((state) => state.transitions.map((transition, index) => {
		const pair = [state.name, transition.target].sort().join('>');
		const order = pairs.get(pair) ?? 0;
		pairs.set(pair, order + 1);
		return { state, transition, index, order };
	}));

	return (
		<svg
			ref={svg}
			className={'machine-graph' + (panning ? ' panning' : '')}
			onMouseDown={(event) => {
				if (event.button === 1 || event.button === 2) {
					// Otherwise Chromium starts its own autoscroll.
					event.preventDefault();
					setPanning({ x: event.clientX, y: event.clientY, from: pan, menu: event.button === 2 ? menuFor(event) : null });
					return;
				}
				if (event.target === svg.current) onSelect(null);
			}}
			// The menu opens from the right-click above, so a right-drag can pan.
			onContextMenu={(event) => event.preventDefault()}
			onDoubleClick={(event) => {
				if (event.target !== svg.current) return;
				addStateAt(point(event));
			}}
		>
			<defs>
				<marker id="machine-arrow" viewBox="0 0 8 8" refX="7" refY="4" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
					<path d="M0,0 L8,4 L0,8 z" className="machine-arrowhead" />
				</marker>
				<marker id="machine-arrow-selected" viewBox="0 0 8 8" refX="7" refY="4" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
					<path d="M0,0 L8,4 L0,8 z" className="machine-arrowhead selected" />
				</marker>
			</defs>

			<g transform={`translate(${pan.x},${pan.y})`}>
			{edges.map(({ state, transition, index, order }) => {
				const a = at(state.name);
				const b = at(transition.target);
				if (!positions.has(transition.target)) return null;
				const selected = selection?.state === state.name && selection.transition === index;
				let path: string;
				let label: { x: number; y: number };
				if (state.name === transition.target) {
					const x = a.x + NODE_W - 24;
					const lift = 26 + order * 16;
					path = `M${x},${a.y} C${x - 8},${a.y - lift} ${x + 34},${a.y - lift} ${x + 22},${a.y}`;
					label = { x: x + 8, y: a.y - lift + 4 };
				} else {
					// Side to side between columns, top to bottom within one.
					const stacked = Math.abs(b.x - a.x) < NODE_W;
					const down = b.y >= a.y;
					const forward = b.x >= a.x;
					const start = stacked
						? { x: a.x + NODE_W / 2, y: down ? a.y + NODE_H : a.y }
						: { x: forward ? a.x + NODE_W : a.x, y: a.y + NODE_H / 2 };
					const end = stacked
						? { x: b.x + NODE_W / 2, y: down ? b.y : b.y + NODE_H }
						: { x: forward ? b.x : b.x + NODE_W, y: b.y + NODE_H / 2 };
					// Bowed to the left of travel, so a two-way pair takes a side each, and a long edge back
					// bows further, clear of the states it passes.
					const length = Math.hypot(end.x - start.x, end.y - start.y) || 1;
					const bow = (order + 1) * 24 + (!stacked && !forward ? length * 0.18 : 0);
					const normal = { x: -(end.y - start.y) / length, y: (end.x - start.x) / length };
					const centre = { x: (start.x + end.x) / 2, y: (start.y + end.y) / 2 };
					const mid = { x: centre.x + normal.x * bow, y: centre.y + normal.y * bow };
					path = `M${start.x},${start.y} Q${mid.x},${mid.y} ${end.x},${end.y}`;
					label = { x: centre.x + normal.x * bow / 2, y: centre.y + normal.y * bow / 2 - 4 };
				}
				return (
					<g
						key={state.name + ':' + index}
						className={'machine-edge' + (selected ? ' selected' : '')}
						onMouseDown={(event) => { if (event.button !== 0) return; event.stopPropagation(); onSelect({ state: state.name, transition: index }); }}
						data-state={state.name}
						data-transition={index}
					>
						<title>{`${state.name} → ${transition.target}: line ${transition.line}`}</title>
						<path d={path} className="hit" />
						<path d={path} className="line" markerEnd={`url(#machine-arrow${selected ? '-selected' : ''})`} />
						<text x={label.x} y={Math.max(12, label.y)} textAnchor="middle">{eventLabel(transition)}</text>
					</g>
				);
			})}

			{machine.states.map((state) => {
				const p = at(state.name);
				const current = running?.state === state.name;
				const selected = selection?.state === state.name && selection.transition === null;
				return (
					<g
						key={state.name}
						className={'machine-node' + (current ? ' current' : '') + (selected ? ' selected' : '')}
						transform={`translate(${p.x},${p.y})`}
						onMouseDown={(event) => {
							if (event.button !== 0) return;
							event.stopPropagation();
							const q = point(event);
							onSelect({ state: state.name, transition: null });
							setDrag({ state: state.name, dx: q.x - p.x, dy: q.y - p.y, x: p.x, y: p.y, moved: false });
						}}
						data-state={state.name}
					>
						<title>{(current ? `${state.name}: the state it is in now` : state.name) + (state.classes ? `
.${state.classes.split(' ').join(' .')}` : '')}</title>
						<rect width={NODE_W} height={NODE_H} rx={6} />
						{state.name === initial && <circle className="initial" cx={-10} cy={NODE_H / 2} r={4} />}
						<text x={12} y={state.classes ? 17 : NODE_H / 2 + 4} className="name">{fit(state.name, NAME_CHARS)}</text>
						{state.classes && <text x={12} y={31} className="classes">{fit('.' + state.classes.split(' ').join(' .'), CLASS_CHARS)}</text>}
						<circle
							className="connector"
							cx={NODE_W}
							cy={NODE_H / 2}
							r={5}
							onMouseDown={(event) => {
								if (event.button !== 0) return;
								event.stopPropagation();
								const q = point(event);
								setLink({ from: state.name, x: q.x, y: q.y });
							}}
						>
							<title>Drag to another state to add a transition</title>
						</circle>
					</g>
				);
			})}

			{link && (() => {
				const a = at(link.from);
				return <path className="machine-link" d={`M${a.x + NODE_W},${a.y + NODE_H / 2} L${link.x},${link.y}`} markerEnd="url(#machine-arrow-selected)" />;
			})()}
			</g>
		</svg>
	);
}

/** A text field that writes when it loses focus or on Enter, so typing a name does not rename on every key. */
function Field({ value, onCommit, placeholder, title, mono }: { value: string; onCommit: (value: string) => void; placeholder?: string; title?: string; mono?: boolean }) {
	const [draft, setDraft] = useState(value);
	useEffect(() => setDraft(value), [value]);
	return (
		<input
			className={mono ? 'mono' : undefined}
			value={draft}
			placeholder={placeholder}
			title={title}
			spellCheck={false}
			onChange={(event) => setDraft(event.target.value)}
			onBlur={() => { if (draft !== value) onCommit(draft); }}
			onKeyDown={(event) => {
				if (event.key === 'Enter' && draft !== value) onCommit(draft);
				if (event.key === 'Escape') setDraft(value);
			}}
		/>
	);
}

const KINDS: { kind: TransitionKind; label: string; title: string }[] = [
	{ kind: 'trigger', label: 'On', title: 'When a trigger fires' },
	{ kind: 'end', label: 'On End', title: 'When the element\'s animations and transitions finish, or a selector\'s' },
	{ kind: 'after', label: 'After', title: 'After a time in this state, such as 0.5s' },
	{ kind: 'when', label: 'When', title: 'As soon as a condition holds' },
];

function TransitionRow({ machine, state, transition, index, selected, apply, onSelect }: {
	machine: Machine;
	state: MachineState;
	transition: MachineTransition;
	index: number;
	selected: boolean;
	apply: (edit: (text: string, range: Range) => string | null) => void;
	onSelect: () => void;
}) {
	const set = (changes: Partial<MachineTransition>) => apply((text, range) => machineEdits.setTransition(text, range, state.name, index, { ...transition, ...changes }));
	const triggers = machine.inputs.filter((input) => input.type === 'trigger').map((input) => input.name);
	const defaults: Record<TransitionKind, string> = { trigger: triggers[0] ?? '', end: '', after: '0.5s', when: '' };

	return (
		<div className={'machine-transition' + (selected ? ' selected' : '')} onMouseDown={onSelect}>
			<div className="row">
				<select value={transition.kind} title="What starts it" onChange={(event) => {
					const kind = event.target.value as TransitionKind;
					set({ kind, event: defaults[kind], condition: kind === 'when' ? '' : transition.condition });
				}}>
					{KINDS.map((each) => <option key={each.kind} value={each.kind} title={each.title}>{each.label}</option>)}
				</select>
				{transition.kind === 'trigger' ? (
					<select value={transition.event} title="The trigger" onChange={(event) => set({ event: event.target.value })}>
						{!triggers.includes(transition.event) && <option value={transition.event}>{transition.event || 'No trigger'}</option>}
						{triggers.map((name) => <option key={name} value={name}>{name}</option>)}
					</select>
				) : (
					<Field
						value={transition.event}
						mono
						placeholder={transition.kind === 'end' ? 'this element' : transition.kind === 'after' ? '0.5s' : 'condition'}
						title={transition.kind === 'end' ? 'Wait for this element, or a selector inside it' : transition.kind === 'after' ? 'Time in this state' : 'Condition on the inputs'}
						onCommit={(value) => set({ event: value })}
					/>
				)}
				<span className="dim">→</span>
				<select value={transition.target} title="The state it goes to" onChange={(event) => set({ target: event.target.value })}>
					{!machine.states.some((each) => each.name === transition.target) && <option value={transition.target}>{transition.target}</option>}
					{machine.states.map((each) => <option key={each.name} value={each.name}>{each.name}</option>)}
				</select>
				<button className="icon-button" title="Remove transition" onClick={() => apply((text, range) => machineEdits.removeTransition(text, range, state.name, index))}>×</button>
			</div>
			{transition.kind !== 'when' && (
				<div className="row">
					<span className="dim if">If</span>
					<Field value={transition.condition} mono placeholder="always" title="Only when this holds, such as !locked or speed > 1" onCommit={(value) => set({ condition: value })} />
				</div>
			)}
		</div>
	);
}

function StateSection({ machine, state, selection, apply, onSelect }: {
	machine: Machine;
	state: MachineState;
	selection: Selection;
	apply: (edit: (text: string, range: Range) => string | null) => void;
	onSelect: (selection: Selection) => void;
}) {
	const isInitial = initialState(machine) === state.name;
	return (
		<section>
			<h3>State</h3>
			<label className="machine-field">
				<span>Name</span>
				<Field value={state.name} mono onCommit={(value) => {
					apply((text, range) => machineEdits.renameState(text, range, state.name, value.trim()));
					onSelect({ state: value.trim(), transition: null });
				}} />
			</label>
			<label className="machine-field">
				<span>Classes</span>
				<Field value={state.classes} mono placeholder="none" title="Classes put on the element while in this state, besides folio-state" onCommit={(value) => apply((text, range) => machineEdits.setClasses(text, range, state.name, value))} />
			</label>
			<label className="machine-field">
				<span>Announce</span>
				<Field value={state.announce} placeholder="nothing" title="A line the screen reader says on entering this state" onCommit={(value) => apply((text, range) => machineEdits.setAnnounce(text, range, state.name, value))} />
			</label>
			<label className="machine-check">
				<input type="checkbox" checked={isInitial} disabled={isInitial} onChange={() => apply((text, range) => machineEdits.setInitial(text, range, state.name))} />
				Initial State
			</label>

			<h3 className="subhead">Transitions</h3>
			{state.transitions.length === 0 && <div className="dim machine-none">None. Drag from the state's right edge to another state, or add one.</div>}
			{state.transitions.map((transition, index) => (
				<TransitionRow
					key={index + ':' + transition.start}
					machine={machine}
					state={state}
					transition={transition}
					index={index}
					selected={selection?.transition === index}
					apply={apply}
					onSelect={() => onSelect({ state: state.name, transition: index })}
				/>
			))}
			<div className="machine-actions">
				<button className="button" onClick={() => {
					const trigger = machine.inputs.find((input) => input.type === 'trigger')?.name;
					apply((text, range) => machineEdits.addTransition(text, range, state.name, { kind: trigger ? 'trigger' : 'after', event: trigger ?? '0.5s', target: state.name, condition: '' }));
					onSelect({ state: state.name, transition: state.transitions.length });
				}}>Add Transition</button>
				<span className="spacer" />
				<button className="button" title="Remove this state and every transition into it" onClick={() => {
					apply((text, range) => machineEdits.removeState(text, range, state.name));
					onSelect(null);
				}}>Delete State</button>
			</div>
		</section>
	);
}

const INPUT_TYPES = ['bool', 'number', 'trigger', 'enum'] as const;

function InputsSection({ machine, apply }: { machine: Machine; apply: (edit: (text: string, range: Range) => string | null) => void }) {
	return (
		<section>
			<h3>Inputs</h3>
			{machine.inputs.length === 0 && <div className="dim machine-none">None. Inputs are what markup and game code set.</div>}
			{machine.inputs.map((input) => (
				<div className="machine-input" key={input.name + input.start}>
					<Field value={input.name} mono title="Name, as folio-input-name and in conditions" onCommit={(value) => apply((text, range) => machineEdits.setInput(text, range, input.name, { ...input, name: value.trim() }))} />
					<select value={input.type} title="Type" onChange={(event) => {
						const type = event.target.value as typeof INPUT_TYPES[number];
						apply((text, range) => machineEdits.setInput(text, range, input.name, { ...input, type, initial: '', options: type === 'enum' ? (input.options.length ? input.options : ['a', 'b']) : [] }));
					}}>
						{INPUT_TYPES.map((type) => <option key={type} value={type}>{type[0].toUpperCase() + type.slice(1)}</option>)}
					</select>
					{input.type === 'enum' ? (
						<Field value={input.options.join(' ')} mono title="Values, the first is where it starts" onCommit={(value) => apply((text, range) => machineEdits.setInput(text, range, input.name, { ...input, initial: '', options: value.split(/[\s,]+/).filter(Boolean) }))} />
					) : input.type === 'trigger' ? <span /> : (
						<Field value={input.initial} mono placeholder={input.type === 'bool' ? 'false' : '0'} title="Starting value" onCommit={(value) => apply((text, range) => machineEdits.setInput(text, range, input.name, { ...input, initial: value.trim() }))} />
					)}
					<button className="icon-button" title="Remove input" onClick={() => apply((text, range) => machineEdits.removeInput(text, range, input.name))}>×</button>
				</div>
			))}
			<div className="machine-actions">
				<button className="button" onClick={() => {
					const name = uniqueName(machine.inputs.map((input) => input.name), 'input');
					apply((text, range) => machineEdits.addInput(text, range, { name, type: 'bool', initial: '', options: [] }));
				}}>Add Input</button>
			</div>
		</section>
	);
}

/** Pokes the machine running on the canvas: the same as a folio-fire or a bound input would. */
function PreviewSection({ running }: { running: RunningMachine | null }) {
	if (!running) {
		return (
			<section>
				<h3>Preview</h3>
				<div className="dim machine-none">Not running on the canvas. Open a document whose element has folio-machine naming this machine.</div>
			</section>
		);
	}
	const host = running.classes.filter((name) => !name.includes(' '));
	return (
		<section className="machine-preview">
			<h3>Preview</h3>
			<div className="machine-field">
				<span>State</span>
				<button className="link current" title="Select the element it runs on" onClick={() => select(running.element)} onMouseEnter={() => setHover(running.element)} onMouseLeave={() => setHover(null)}>
					{running.state}
				</button>
			</div>
			<div className="machine-field" title="What the element carries now: folio-state, and the state's classes">
				<span>Applies</span>
				<code className="machine-applies">[folio-state={running.state}]{host.map((name) => ' .' + name).join('')}{running.classes.filter((name) => name.includes(' ')).map((name) => '; ' + name).join('')}</code>
			</div>
			{running.inputs.map((input) => (
				<div className="machine-field" key={input.name}>
					<span className="mono">{input.name}</span>
					{input.type === 'trigger' && <button className="button" title={`Fire ${input.name}, as folio-fire="${input.name}" does`} onClick={() => engine.fireMachineTrigger(running.key, input.name)}>Fire</button>}
					{input.type === 'bool' && <input type="checkbox" checked={!!input.value} onChange={(event) => engine.setMachineInput(running.key, input.name, String(event.target.checked))} />}
					{input.type === 'number' && <Field value={String(input.value ?? 0)} mono onCommit={(value) => engine.setMachineInput(running.key, input.name, value)} />}
					{input.type === 'enum' && (
						<select value={String(input.value)} onChange={(event) => engine.setMachineInput(running.key, input.name, event.target.value)}>
							{input.options!.map((option) => <option key={option} value={option}>{option}</option>)}
						</select>
					)}
				</div>
			))}
		</section>
	);
}

export function MachinePanel() {
	const projectFiles = store.use((state) => state.projectFiles);
	const documentPath = store.use((state) => state.document);
	const activeFile = store.use((state) => state.activeFile);
	const root = store.use((state) => state.project?.root ?? '');
	const open = store.use((state) => state.documentOpen);
	const revision = store.use((state) => state.revision);
	const [running, setRunning] = useState<RunningMachine[]>([]);
	const [source, setSource] = useState<Source | null>(null);
	const [text, setText] = useState<string | null>(null);
	const [selection, setSelection] = useState<Selection>(null);
	const [creating, setCreating] = useState(false);
	const [newName, setNewName] = useState('');
	const [documentText, setDocumentText] = useState('');

	useEffect(() => {
		if (!open) {
			setRunning([]);
			return;
		}
		const read = () => setRunning(engine.isOpen ? engine.machines() : []);
		read();
		const timer = window.setInterval(read, POLL_MS);
		// The preview shows the machine stepping, so the document keeps running behind a hidden canvas tab.
		++clockWatchers.value;
		return () => {
			--clockWatchers.value;
			window.clearInterval(timer);
		};
	}, [open, revision]);

	// The document's own <machine> elements are sources too, so its text is followed like a file's.
	useEffect(() => {
		if (!documentPath) return setDocumentText('');
		let disposed = false;
		let listener: { dispose(): void } | null = null;
		getModel(documentPath).then((model) => {
			if (disposed || !model) return;
			setDocumentText(model.getValue());
			listener = model.onDidChangeContent(() => setDocumentText(model.getValue()));
		});
		return () => {
			disposed = true;
			listener?.dispose();
		};
	}, [documentPath]);

	const sources: Source[] = useMemo(() => {
		const files = projectFiles.filter((file) => extension(file) === '.fsm')
			.map((file) => ({ path: file, index: -1, label: root ? relativeTo(root, file) : basename(file) }));
		const inline = documentPath ? inlineMachines(documentText).map((range, index) => ({
			path: documentPath, index, label: `${basename(documentPath)}: ${range.name || 'machine ' + (index + 1)}`,
		})) : [];
		return [...files, ...inline];
	}, [projectFiles, documentPath, documentText, root]);

	// Follows what is being worked on: an .fsm brought to the front, else the first machine on the canvas.
	useEffect(() => {
		if (activeFile && extension(activeFile) === '.fsm') {
			const file = sources.find((each) => each.index < 0 && each.path === activeFile);
			if (file && !sameSource(file, source)) setSource(file);
			return;
		}
		if (source && sources.some((each) => sameSource(each, source))) return;
		const first = running[0] ? resolveSourcePath(running[0].source) : null;
		const match = first ? sources.find((each) => each.path.toLowerCase() === first.toLowerCase()) : null;
		setSource(match ?? sources[0] ?? null);
	}, [activeFile, sources, running.length]);

	useEffect(() => {
		if (!source) return setText(null);
		let disposed = false;
		let listener: { dispose(): void } | null = null;
		getModel(source.path).then((model) => {
			if (disposed || !model) return;
			setText(model.getValue());
			listener = model.onDidChangeContent(() => setText(model.getValue()));
		});
		return () => {
			disposed = true;
			listener?.dispose();
		};
	}, [source?.path, source?.index]);

	const range = text !== null && source ? rangeOf(text, source) : null;
	const machine = useMemo(() => (text !== null && range ? parseMachine(text, range) : null), [text, range?.from, range?.to]);
	const live = runningFor(source, running);

	const apply = (edit: (text: string, range: Range) => string | null) => {
		if (!source) return;
		const current = peekModel(source.path)?.getValue();
		const where = current !== undefined ? rangeOf(current, source) : null;
		if (current === undefined || !where) return;
		const next = edit(current, where);
		if (next === null) {
			store.set({ status: 'That name is taken, or is not one a state or input can have' });
			return;
		}
		replaceText(source.path, next).then(() => noteEdit(source.path));
	};

	const selectedState = machine && selection ? machine.states.find((state) => state.name === selection.state) ?? null : null;

	return (
		<div className="panel machine-panel">
			<div className="toolbar">
				<label>
					Machine
					<select
						value={source ? sources.findIndex((each) => sameSource(each, source)) : -1}
						onChange={(event) => { setSource(sources[Number(event.target.value)] ?? null); setSelection(null); }}
					>
						{sources.length === 0 && <option value={-1}>None</option>}
						{sources.map((each, index) => <option key={each.path + each.index} value={index}>{each.label}</option>)}
					</select>
				</label>
				{creating ? (
					<form className="machine-new" onSubmit={async (event) => {
						event.preventDefault();
						const project = store.get().project;
						if (!project) return;
						const created = await createFile(project.root + '/UI/machines', newName.trim() || 'machine', '.fsm');
						if (created) setSource({ path: created, index: -1, label: relativeTo(project.root, created) });
						setCreating(false);
						setNewName('');
					}}>
						<input autoFocus value={newName} placeholder="machine.fsm" spellCheck={false} onChange={(event) => setNewName(event.target.value)} onKeyDown={(event) => { if (event.key === 'Escape') setCreating(false); }} />
						<button className="button primary" type="submit">Create</button>
					</form>
				) : (
					<button className="button" title="Create a state machine in UI/machines" onClick={() => setCreating(true)}>New</button>
				)}
				{source && source.index < 0 && !creating && (
					<button className="button" title="Move this machine's file to the trash" onClick={async () => {
						const project = store.get().project;
						const users = await documentsUsingMachine(source.path);
						const named = users.map((file) => (project ? relativeTo(project.root, file) : basename(file))).join(', ');
						const detail = users.length
							? `It is moved to the trash. Still used by ${named}: remove folio-machine from ${users.length === 1 ? 'it' : 'them'}, or they warn that the file is missing.`
							: 'It is moved to the trash. No document uses it.';
						if (await deleteFile(source.path, detail)) {
							setSource(null);
							setSelection(null);
						}
					}}>Delete</button>
				)}
				<span className="spacer" />
				{machine && (
					<>
						<button className="button" title="Add a state. Double-clicking the graph does the same where you click" onClick={() => {
							const name = uniqueName(machine.states.map((state) => state.name), 'state');
							apply((text, range) => machineEdits.addState(text, range, name));
							setSelection({ state: name, transition: null });
						}}>Add State</button>
						<button className="button" title="Open the text in Code" onClick={() => {
							openFile(source!.path, (machine.states[0]?.line ?? 1));
						}}>Edit Text</button>
					</>
				)}
			</div>

			{!machine ? (
				<div className="panel empty">No state machine. Click New, or right-click a folder in Files and choose New State Machine.</div>
			) : (
				<div className="machine-body">
					<div
						className="machine-canvas"
						tabIndex={0}
						onKeyDown={(event) => {
							if (event.key !== 'Delete' || !selection) return;
							if (selection.transition !== null) apply((text, range) => machineEdits.removeTransition(text, range, selection.state, selection.transition!));
							else apply((text, range) => machineEdits.removeState(text, range, selection.state));
							setSelection(null);
						}}
					>
						<Graph machine={machine} running={live} selection={selection} onSelect={setSelection} apply={apply} />
					</div>
					<div className="machine-side">
						<PreviewSection running={live} />
						{selectedState && <StateSection machine={machine} state={selectedState} selection={selection} apply={apply} onSelect={setSelection} />}
						<InputsSection machine={machine} apply={apply} />
					</div>
				</div>
			)}
		</div>
	);
}
