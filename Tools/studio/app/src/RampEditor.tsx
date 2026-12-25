import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { createPortal } from 'react-dom';
import { formatHex, parseColour } from './colour';
import { ColourPicker, placePopover } from './ColourPicker';
import { noteEdit, previewElementAttribute, setElementAttribute } from './edit/commands';
import { GradientStop, stripCss } from './edit/gradient';
import { defaultStops, findRamp, formatRampCall, formatRampFile, nameRampCall, parseRampFile, RAMP_NAME, withRamp } from './edit/ramp';
import { NumberInput, StopStrip } from './MaskEditor';
import { dirname, extension, join, stem } from './paths';
import { documentRootPath, getModel, peekModel, previewText, replaceText, store, writeText } from './session';

/** The menu's entry for stops written in the attribute. A ramp's name cannot hold a space. */
const INLINE = 'in this attribute';

const rampFile = (name: string) => join(documentRootPath() ?? '', 'UI/ramps', name + '.ramp');

function rampNames(files: string[]): string[] {
	const directory = join(documentRootPath() ?? '', 'UI/ramps').toLowerCase();
	return files.filter((file) => extension(file) === '.ramp' && dirname(file).toLowerCase() === directory).map(stem);
}

const same = (a: GradientStop[], b: GradientStop[]) => formatRampFile(a) === formatRampFile(b);

/** The stops, the selected one's colour and position, and what applies to all of them. */
function RampStops({ stops, onChange, disabled, documentColours }: {
	stops: GradientStop[];
	onChange: (stops: GradientStop[]) => void;
	disabled?: boolean;
	documentColours?: () => Promise<string[]>;
}) {
	const [selected, setSelected] = useState(0);
	const index = Math.min(selected, stops.length - 1);
	const stop = stops[index];
	const before = useRef<GradientStop[] | null>(null);
	const setStop = (changes: Partial<GradientStop>) => onChange(stops.map((entry, at) => (at === index ? { ...entry, ...changes } : entry)));
	const remove = (at: number) => {
		if (stops.length <= 2) return;
		onChange(stops.filter((_, entry) => entry !== at));
		setSelected(Math.max(0, at - 1));
	};
	const pick = (value: string) => {
		const colour = parseColour(value);
		if (colour) setStop({ colour });
	};

	return (
		<fieldset className="ramp-stops" disabled={disabled}>
			<StopStrip coloured stops={stops} selected={index} onSelect={setSelected} onChange={onChange} onRemove={remove} />
			<div className="mk-fields">
				<ColourPicker
					value={formatHex(stop.colour)}
					title="Pick this stop's colour"
					disabled={disabled}
					documentColours={documentColours}
					onPreview={(value) => {
						before.current ??= stops;
						pick(value);
					}}
					onCommit={(value) => {
						before.current = null;
						pick(value);
					}}
					onCancel={() => {
						if (before.current) onChange(before.current);
						before.current = null;
					}}
				/>
				<NumberInput label="Position" value={stop.position} unit="%" min={0} max={100} onChange={(position) => setStop({ position })} />
				<button className="cp-icon" title="Remove stop (Delete)" disabled={stops.length <= 2} onClick={() => remove(index)}>×</button>
			</div>
			<div className="mk-actions">
				<button
					className="button"
					title="Swap the low and high ends"
					onClick={() => {
						onChange(stops.map((entry) => ({ ...entry, position: 100 - entry.position })).reverse());
						setSelected(stops.length - 1 - index);
					}}
				>
					Reverse
				</button>
				<button
					className="button"
					title="Spread the stops evenly from 0% to 100%"
					onClick={() => {
						const order = stops.map((_, at) => at).sort((a, b) => stops[a].position - stops[b].position);
						onChange(order.map((at, place) => ({ ...stops[at], position: order.length > 1 ? (place * 100) / (order.length - 1) : 0 })));
						setSelected(order.indexOf(index));
					}}
				>
					Space Evenly
				</button>
			</div>
		</fieldset>
	);
}

interface ButtonProps {
	elementId: string;
	attribute: string;
	expression: string;
	disabled?: boolean;
	documentColours?: () => Promise<string[]>;
}

/** A well beside a binding that opens its colour ramp, showing the ramp as it is now. */
export function RampButton(props: ButtonProps) {
	const anchor = useRef<HTMLButtonElement>(null);
	const [open, setOpen] = useState(false);
	const [named, setNamed] = useState<GradientStop[] | null>(null);
	const revision = store.use((state) => state.revision);
	const files = store.use((state) => state.projectFiles);
	const call = findRamp(props.expression);
	const name = call?.name ?? null;

	useEffect(() => {
		let live = true;
		setNamed(null);
		if (name) getModel(rampFile(name)).then((model) => live && setNamed(model && parseRampFile(model.getValue())));
		return () => {
			live = false;
		};
	}, [name, revision, files]);

	const shown = call?.stops ?? named;
	return (
		<>
			<button
				ref={anchor}
				type="button"
				className={'well' + (open ? ' open' : '')}
				disabled={props.disabled}
				title={call ? 'Edit the colour ramp' : 'Add a colour ramp'}
				onClick={() => setOpen(!open)}
			>
				<span style={shown ? { background: stripCss(shown) } : undefined} />
			</button>
			{open && anchor.current && <RampPopover {...props} anchor={anchor.current} onClose={() => setOpen(false)} />}
		</>
	);
}

function RampPopover({ anchor, elementId, attribute, expression, documentColours, onClose }: ButtonProps & { anchor: HTMLElement; onClose: () => void }) {
	const root = useRef<HTMLDivElement>(null);
	const [position, setPosition] = useState<{ left: number; top: number } | null>(null);
	const names = rampNames(store.use((state) => state.projectFiles));
	const [original] = useState({ expression, call: findRamp(expression) });
	const { call } = original;
	const [source, setSource] = useState(call?.name ?? INLINE);
	const [stops, setStops] = useState(call?.stops ?? defaultStops());
	/** The chosen file's stops as they are written, or null while it loads or when it cannot be read. */
	const [saved, setSaved] = useState<GradientStop[] | null>(null);
	/** Whether there is anything to write: opening the editor on a value with no ramp must not add one. */
	const [touched, setTouched] = useState(false);
	const [naming, setNaming] = useState<string | null>(null);
	const [error, setError] = useState('');
	const inline = source === INLINE;

	useLayoutEffect(() => setPosition(placePopover(anchor, root.current!)), [anchor]);

	useEffect(() => {
		if (inline) return;
		let live = true;
		setSaved(null);
		getModel(rampFile(source)).then((model) => {
			if (!live) return;
			const read = model && parseRampFile(model.getValue());
			setSaved(read);
			if (read) setStops(read);
			setError(read ? '' : model ? `${source}.ramp has a line that is not a colour. Fix it in Code.` : `UI/ramps/${source}.ramp does not exist.`);
		});
		return () => {
			live = false;
		};
	}, [source]);

	const nextExpression = () => (!touched ? original.expression : withRamp(original.expression, inline ? formatRampCall(stops) : nameRampCall(source)));
	const changedFile = () => (!inline && saved && !same(saved, stops) ? source : null);

	// The canvas follows the edit. Nothing is written until the editor closes.
	const previewed = useRef(new Set<string>());
	const clearPreviews = () => {
		window.clearTimeout(timer.current);
		for (const path of previewed.current) previewText(path, null);
		previewed.current.clear();
	};
	const timer = useRef(0);
	useEffect(() => {
		if (!touched) return;
		window.clearTimeout(timer.current);
		timer.current = window.setTimeout(() => {
			const document = previewElementAttribute(elementId, attribute, nextExpression());
			if (document) previewed.current.add(document);
			const file = changedFile();
			if (file) {
				previewText(rampFile(file), formatRampFile(stops));
				previewed.current.add(rampFile(file));
			}
		}, 60);
	}, [stops, source, touched, saved]);

	const close = async (keep: boolean) => {
		clearPreviews();
		onClose();
		if (!keep) return;
		const file = changedFile();
		if (file) {
			await replaceText(rampFile(file), formatRampFile(stops));
			noteEdit(rampFile(file));
		}
		const next = nextExpression();
		if (next !== original.expression) await setElementAttribute(elementId, attribute, next);
	};
	const latest = useRef(close);
	latest.current = close;

	useEffect(() => {
		// The stop's own colour picker opens over this and closes first.
		const picking = () => !!document.querySelector('.colour-picker');
		const onDown = (event: MouseEvent) => {
			if (picking() || root.current?.contains(event.target as Node) || anchor.contains(event.target as Node)) return;
			latest.current(true);
		};
		const onKey = (event: KeyboardEvent) => {
			if (picking() || (event.target instanceof HTMLElement && event.target.dataset.dirty)) return;
			if (event.key === 'Escape') {
				event.stopPropagation();
				latest.current(false);
			}
			else if (event.key === 'Enter' && !(event.target instanceof HTMLInputElement) && !(event.target instanceof HTMLSelectElement) && !(event.target instanceof HTMLButtonElement)) latest.current(true);
		};
		const onAnchor = (event: MouseEvent) => {
			event.stopPropagation();
			latest.current(true);
		};
		window.addEventListener('mousedown', onDown, true);
		window.addEventListener('keydown', onKey, true);
		anchor.addEventListener('click', onAnchor);
		return () => {
			window.removeEventListener('mousedown', onDown, true);
			window.removeEventListener('keydown', onKey, true);
			anchor.removeEventListener('click', onAnchor);
			clearPreviews();
		};
	}, [anchor]);

	const saveAs = async () => {
		const name = (naming ?? '').trim();
		if (!RAMP_NAME.test(name)) return setError('A ramp name is letters, digits, _ and -.');
		if (names.some((entry) => entry.toLowerCase() === name.toLowerCase()) || peekModel(rampFile(name))) return setError(`There is already a ramp named ${name}.`);
		await writeText(rampFile(name), formatRampFile(stops));
		store.set({ projectFiles: [...store.get().projectFiles, rampFile(name)].sort() });
		setError('');
		setNaming(null);
		setSource(name);
		setTouched(true);
	};

	const unreadable = inline && !!call && !call.stops && !touched;
	return createPortal(
		<div
			ref={root}
			className="mask-editor ramp-editor"
			style={position ? { left: position.left, top: position.top } : { left: -9999, top: 0 }}
			onContextMenu={(event) => event.preventDefault()}
		>
			<div className="mk-fields">
				<label className="mk-number ramp-source">
					<span className="mk-label">Ramp</span>
					<select
						value={source}
						onChange={(event) => {
							setSource(event.target.value);
							setNaming(null);
							setError('');
							setTouched(true);
						}}
					>
						<option value={INLINE}>In this attribute</option>
						{[...new Set([...names, ...(inline ? [] : [source])])].sort().map((name) => <option key={name} value={name}>{name}</option>)}
					</select>
				</label>
				{inline && naming === null && <button className="button" title="Write these stops to UI/ramps, so other elements can use them by name" onClick={() => setNaming('')}>Save as Ramp…</button>}
			</div>
			{inline && naming !== null && (
				<div className="mk-fields">
					<input
						autoFocus
						className="ramp-name"
						value={naming}
						placeholder="health"
						spellCheck={false}
						data-dirty="true"
						onChange={(event) => setNaming(event.target.value)}
						onKeyDown={(event) => {
							if (event.key === 'Enter') saveAs();
							else if (event.key === 'Escape') setNaming(null);
							event.stopPropagation();
						}}
					/>
					<button className="button primary" onClick={saveAs}>Save</button>
				</div>
			)}
			<RampStops
				stops={stops}
				disabled={!inline && !saved}
				documentColours={documentColours}
				onChange={(next) => {
					setStops(next);
					setTouched(true);
				}}
			/>
			{unreadable && <p className="mk-note">This ramp is written in a form the editor cannot change. An edit here replaces it.</p>}
			{!inline && saved && <p className="mk-note">Changes apply everywhere {source} is used.</p>}
			{error && <p className="mk-error">{error}</p>}
		</div>,
		document.body,
	);
}

/** A `.ramp` file opened as a tab: its stops over its text. */
export function RampFile({ path, readOnly }: { path: string; readOnly: boolean }) {
	const [text, setText] = useState(() => peekModel(path)?.getValue() ?? '');
	useEffect(() => {
		const model = peekModel(path);
		if (!model) return;
		setText(model.getValue());
		const listener = model.onDidChangeContent(() => setText(model.getValue()));
		return () => listener.dispose();
	}, [path]);

	const stops = parseRampFile(text);
	const [draft, setDraft] = useState<GradientStop[] | null>(null);
	const pending = useRef(0);
	useEffect(() => {
		// A drag is one edit: written once it has been still for a moment.
		window.clearTimeout(pending.current);
		if (!draft) return;
		previewText(path, formatRampFile(draft));
		pending.current = window.setTimeout(async () => {
			await replaceText(path, formatRampFile(draft));
			noteEdit(path);
			setDraft(null);
		}, 300);
	}, [draft]);

	return (
		<div className="ramp-file">
			{stops ? <RampStops stops={draft ?? stops} disabled={readOnly} onChange={setDraft} /> : <p className="mk-error">A line below is not a colour, such as #f0c832 30%.</p>}
			<p className="mk-note">Use it in a binding: Health | {nameRampCall(stem(path))}</p>
		</div>
	);
}
