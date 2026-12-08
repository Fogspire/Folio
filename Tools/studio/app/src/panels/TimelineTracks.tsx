import { useEffect, useRef, useState } from 'react';
import {
	AnimationPart, findKeyframes, formatSeconds, KeyframesBlock, partsOf, timelineEdits, Timing, TransitionPart, TWEENS,
} from '../edit/keyframes';
import { Declaration, findDeclarations, findRule, Range, Rule } from '../edit/rcss';
import { parseRml } from '../edit/rml';
import { linkedSheets } from '../lang/editor';
import { extension, isUnder } from '../paths';
import { engine, flushPush, getModel, openFile, reopen, replaceText, resolveSourcePath, seekTimeline, store } from '../session';
import { noteEdit } from '../edit/commands';

/** Where an `animation` or `transition` declaration is, found again from scratch before every edit. */
interface DeclarationAt {
	path: string;
	selector: string;
	line: number;
	name: 'animation' | 'transition';
	part: number;
}

interface Track {
	key: string;
	at: DeclarationAt;
	timing: Timing;
	label: string;
	detail: string;
	/** The `@keyframes` an animation plays, and the file it is in. */
	keyframes: { path: string; block: KeyframesBlock } | null;
	iterations: number;
}

/** The style ranges of a document, or the whole of a stylesheet. */
function rangesOf(path: string, text: string): Range[] {
	return extension(path) === '.rml' ? parseRml(text).styles : [{ from: 0, to: text.length }];
}

function findDeclaration(text: string, at: DeclarationAt): { rule: Rule; declaration: Declaration } | null {
	for (const range of rangesOf(at.path, text)) {
		const rule = findRule(text, at.selector, at.line, range);
		if (!rule) continue;
		const declaration = findDeclarations(text, rule.bodyStart, rule.bodyEnd).filter((each) => each.name === at.name).pop();
		if (declaration) return { rule, declaration };
	}
	return null;
}

/** Whether Studio may write a file: never what Folio ships, as with every other edit. */
function editable(path: string): boolean {
	const { project } = store.get();
	return !!project && (isUnder(project.root, path) || !isUnder(project.folioRoot, path));
}

async function findBlock(name: string, near: string, documentPath: string): Promise<{ path: string; block: KeyframesBlock } | null> {
	const documentText = (await getModel(documentPath))?.getValue() ?? '';
	const candidates: { path: string; text: string }[] = [];
	const nearText = (await getModel(near))?.getValue();
	if (nearText !== undefined) candidates.push({ path: near, text: nearText });
	candidates.push({ path: documentPath, text: documentText });
	for (const sheet of await linkedSheets(documentText)) candidates.push({ path: sheet.path, text: sheet.text });
	for (const candidate of candidates) {
		for (const range of rangesOf(candidate.path, candidate.text)) {
			const block = findKeyframes(candidate.text, range).filter((each) => each.name === name).pop();
			if (block) return { path: candidate.path, block };
		}
	}
	return null;
}

/** Every animation and transition on the document's elements that comes from a file Studio can edit. */
async function collectTracks(): Promise<Track[]> {
	const documentPath = store.get().document;
	const activity = engine.isOpen ? engine.activity() : null;
	if (!activity || !documentPath) return [];

	const seen = new Set<string>();
	const tracks: Track[] = [];
	for (const element of activity.elements) {
		if (!element.finite.length && !element.forever.length && !element.transitions.length) continue;
		const inspection = engine.inspect(element.id, []);
		for (const rule of inspection?.rules ?? []) {
			if ((rule.name !== 'animation' && rule.name !== 'transition') || rule.inherited) continue;
			const path = resolveSourcePath(rule.file);
			if (!path || !editable(path)) continue;
			const id = `${path}:${rule.line}:${rule.rule}:${rule.name}`;
			if (seen.has(id)) continue;
			seen.add(id);

			const text = (await getModel(path))?.getValue();
			if (text === undefined) continue;
			const name = rule.name as 'animation' | 'transition';
			const found = findDeclaration(text, { path, selector: rule.rule, line: rule.line, name, part: 0 });
			if (!found) continue;
			const parts = partsOf(text, found.declaration);
			for (let index = 0; index < parts.length; index++) {
				const part = parts[index];
				const at: DeclarationAt = { path, selector: rule.rule, line: rule.line, name, part: index };
				if (name === 'animation') {
					const animation = part as AnimationPart;
					tracks.push({
						key: id + ':' + index, at, timing: part, label: rule.rule, detail: animation.name,
						keyframes: await findBlock(animation.name, path, documentPath), iterations: animation.iterations,
					});
				} else {
					tracks.push({ key: id + ':' + index, at, timing: part, label: rule.rule, detail: (part as TransitionPart).properties.join(' '), keyframes: null, iterations: 1 });
				}
			}
		}
	}
	return tracks;
}

/** Writes an edit, then shows the document again at the moment the timeline stood at, with the edit in it. */
async function write(path: string, edit: (text: string) => string | null) {
	const text = (await getModel(path))?.getValue();
	if (text === undefined) return;
	const next = edit(text);
	if (next === null || next === text) return;
	await replaceText(path, next);
	noteEdit(path);
	flushPush();
	const time = store.get().timeline?.time ?? 0;
	reopen();
	seekTimeline(time);
}

async function editTiming(track: Track, field: 'duration' | 'delay' | 'easing', value: number | string) {
	await write(track.at.path, (text) => {
		const found = findDeclaration(text, track.at);
		const part = found ? partsOf(text, found.declaration)[track.at.part] : null;
		return part ? timelineEdits.setTiming(text, part, field, value) : null;
	});
}

async function moveKey(track: Track, stopIndex: number, offsetIndex: number, offset: number) {
	const target = track.keyframes!;
	await write(target.path, (text) => {
		const block = rangesOf(target.path, text).flatMap((range) => findKeyframes(text, range)).filter((each) => each.name === target.block.name).pop();
		return block && block.stops[stopIndex] ? timelineEdits.moveStop(text, block, stopIndex, offsetIndex, offset) : null;
	});
}

async function setKeyValue(track: Track, stopIndex: number, property: string, value: string) {
	const target = track.keyframes!;
	await write(target.path, (text) => {
		const block = rangesOf(target.path, text).flatMap((range) => findKeyframes(text, range)).filter((each) => each.name === target.block.name).pop();
		return block && block.stops[stopIndex] ? timelineEdits.setStopValue(text, block.stops[stopIndex], property, value) : null;
	});
}

type Drag =
	| { kind: 'key'; track: string; stop: number; offset: number; time: number; from: number }
	| { kind: 'delay' | 'duration'; track: string; startX: number; value: number; moved: number };

function KeyValues({ track, stop, onClose }: { track: Track; stop: number; onClose: () => void }) {
	const declarations = track.keyframes!.block.stops[stop]?.declarations ?? [];
	const percent = Math.round((track.keyframes!.block.stops[stop]?.offsets[0] ?? 0) * 100);
	return (
		<div className="timeline-key-values">
			<span className="dim">{track.keyframes!.block.name} at {percent}%</span>
			{declarations.map((declaration) => (
				<label key={declaration.name + declaration.start}>
					<span>{declaration.name}</span>
					<ValueField value={declaration.value} onCommit={(value) => setKeyValue(track, stop, declaration.name, value)} />
				</label>
			))}
			<button className="link" title="Open this keyframe in Code" onClick={() => openFile(track.keyframes!.path, track.keyframes!.block.line)}>Show in Code</button>
			<span className="spacer" />
			<button className="icon-button" title="Close" onClick={onClose}>×</button>
		</div>
	);
}

function ValueField({ value, onCommit }: { value: string; onCommit: (value: string) => void }) {
	const [draft, setDraft] = useState(value);
	useEffect(() => setDraft(value), [value]);
	return (
		<input
			className="mono"
			value={draft}
			spellCheck={false}
			onChange={(event) => setDraft(event.target.value)}
			onBlur={() => { if (draft.trim() && draft !== value) onCommit(draft.trim()); }}
			onKeyDown={(event) => {
				if (event.key === 'Enter' && draft.trim() && draft !== value) onCommit(draft.trim());
				if (event.key === 'Escape') setDraft(value);
			}}
		/>
	);
}

/**
 * The document's animations and transitions on the timeline's clock. A key, a bar's end and its start
 * drag; easing is chosen per row; a key's values edit in place. Every change is written to the rule or
 * `@keyframes` it came from.
 */
export function TimelineTracks() {
	const length = store.use((state) => state.settings.timelineDuration);
	const time = store.use((state) => state.timeline?.time ?? 0);
	const revision = store.use((state) => state.revision);
	const open = store.use((state) => state.documentOpen);
	const [tracks, setTracks] = useState<Track[]>([]);
	const [drag, setDrag] = useState<Drag | null>(null);
	const [chosen, setChosen] = useState<{ track: string; stop: number } | null>(null);
	const lane = useRef<HTMLDivElement>(null);

	useEffect(() => {
		let current = true;
		if (!open) setTracks([]);
		else collectTracks().then((found) => { if (current) setTracks(found); });
		return () => { current = false; };
	}, [revision, open]);

	const width = () => lane.current?.getBoundingClientRect().width ?? 1;
	const toX = (seconds: number) => `${(Math.max(0, seconds) / length) * 100}%`;

	useEffect(() => {
		if (!drag) return;
		const move = (event: MouseEvent) => {
			const rect = lane.current!.getBoundingClientRect();
			const seconds = ((event.clientX - rect.left) / rect.width) * length;
			if (drag.kind === 'key') setDrag({ ...drag, time: Math.max(0, Math.min(length, seconds)) });
			else setDrag({ ...drag, moved: ((event.clientX - drag.startX) / width()) * length });
		};
		const up = () => {
			const track = tracks.find((each) => each.key === drag.track);
			if (track && drag.kind === 'key' && Math.abs(drag.time - drag.from) > 0.004) {
				const offset = track.timing.duration > 0 ? (drag.time - track.timing.delay) / track.timing.duration : 0;
				moveKey(track, drag.stop, drag.offset, Math.min(1, Math.max(0, offset)));
			} else if (track && drag.kind !== 'key' && Math.abs(drag.moved) > 0.004) {
				editTiming(track, drag.kind, Math.max(drag.kind === 'duration' ? 0.01 : 0, drag.value + drag.moved));
			}
			setDrag(null);
		};
		window.addEventListener('mousemove', move);
		window.addEventListener('mouseup', up);
		return () => {
			window.removeEventListener('mousemove', move);
			window.removeEventListener('mouseup', up);
		};
	});

	if (!tracks.length) {
		return <div className="timeline-tracks empty dim">No animations or transitions on this document's elements in a stylesheet you can edit.</div>;
	}

	const chosenTrack = chosen ? tracks.find((track) => track.key === chosen.track) ?? null : null;

	return (
		<div className="timeline-tracks">
			{tracks.map((track) => {
				let { delay, duration } = track.timing;
				if (drag && drag.kind === 'delay' && drag.track === track.key) delay = Math.max(0, drag.value + drag.moved);
				if (drag && drag.kind === 'duration' && drag.track === track.key) duration = Math.max(0.01, drag.value + drag.moved);
				const isTransition = track.at.name === 'transition';
				return (
					<div className="timeline-track" key={track.key}>
						<div className="timeline-label" title={`${track.at.name} in ${track.label}, line ${track.at.line}. Click to show it in Code`} onClick={() => openFile(track.at.path, track.at.line)}>
							<code>{track.label}</code>
							<span className="dim">{track.detail}{track.iterations === Infinity ? ' ∞' : ''}</span>
						</div>
						<select
							value={track.timing.easing}
							title="Easing"
							onChange={(event) => editTiming(track, 'easing', event.target.value)}
						>
							{!TWEENS.includes(track.timing.easing) && <option value={track.timing.easing}>{track.timing.easing}</option>}
							{TWEENS.map((tween) => <option key={tween} value={tween}>{tween}</option>)}
						</select>
						<div className="timeline-lane" ref={lane}>
							<div
								className={'timeline-span' + (isTransition ? ' transition' : '')}
								style={{ left: toX(delay), width: `${(duration / length) * 100}%` }}
								title={isTransition
									? `${formatSeconds(duration)} after ${formatSeconds(delay)}, from when the property changes. Drag to change the delay, or the right edge for the length`
									: `${formatSeconds(duration)}, starting at ${formatSeconds(delay)}. Drag to change the delay, or the right edge for the length`}
								onMouseDown={(event) => { event.preventDefault(); setDrag({ kind: 'delay', track: track.key, startX: event.clientX, value: track.timing.delay, moved: 0 }); }}
							>
								<div
									className="timeline-span-end"
									onMouseDown={(event) => { event.preventDefault(); event.stopPropagation(); setDrag({ kind: 'duration', track: track.key, startX: event.clientX, value: track.timing.duration, moved: 0 }); }}
								/>
							</div>
							{track.keyframes?.block.stops.flatMap((stop, stopIndex) => stop.offsets.map((offset, offsetIndex) => {
								const dragging = drag?.kind === 'key' && drag.track === track.key && drag.stop === stopIndex && drag.offset === offsetIndex;
								const at = dragging ? drag.time : delay + offset * duration;
								const selected = chosen?.track === track.key && chosen.stop === stopIndex;
								return (
									<div
										key={stopIndex + ':' + offsetIndex}
										className={'timeline-key' + (selected ? ' selected' : '')}
										style={{ left: toX(at) }}
										title={`${Math.round(offset * 100)}%: ${stop.declarations.map((each) => each.name + ' ' + each.value).join(', ')}. Drag to move it, click to edit its values`}
										onMouseDown={(event) => {
											event.preventDefault();
											event.stopPropagation();
											setChosen({ track: track.key, stop: stopIndex });
											setDrag({ kind: 'key', track: track.key, stop: stopIndex, offset: offsetIndex, time: at, from: at });
										}}
									/>
								);
							}))}
							<div className="timeline-playhead" style={{ left: toX(time) }} />
						</div>
					</div>
				);
			})}
			{chosenTrack?.keyframes && <KeyValues track={chosenTrack} stop={chosen!.stop} onClose={() => setChosen(null)} />}
		</div>
	);
}
