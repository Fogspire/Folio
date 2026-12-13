import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { createPortal } from 'react-dom';
import { cssColour } from './colour';
import { Drag, placePopover } from './ColourPicker';
import { defaultGradient, formatGradient, Gradient, GradientKind, GradientStop, maskImageSource, opacityAt, parseGradient, RADIAL_SIZES, RadialSize } from './edit/gradient';
import { host } from './host';
import { dirname, extension, join } from './paths';
import { resolveSourcePath, store } from './session';

interface Props {
	value: string;
	/** The file the value is written in, which a relative image path is read against. */
	sourceFile: string | null;
	/** The element's border box, in document pixels: the preview's shape and a new image's size. */
	width: number;
	height: number;
	/** Names a new mask image. */
	elementName: string;
	disabled?: boolean;
	onPreview: (value: string) => void;
	onCommit: (value: string) => void;
	onCancel: () => void;
}

type Source = 'gradient' | 'image';

const KINDS: [GradientKind, string][] = [['linear', 'Linear'], ['radial', 'Radial'], ['conic', 'Conic']];
const SIZE_NAMES: Record<RadialSize, string> = { 'farthest-corner': 'Farthest corner', 'closest-side': 'Closest side', 'farthest-side': 'Farthest side', 'closest-corner': 'Closest corner' };
const clamp = (value: number, low: number, high: number) => Math.min(high, Math.max(low, value));

/** Resolves `..` and `.` in a forward-slashed absolute path. */
function normalise(path: string): string {
	const out: string[] = [];
	for (const part of path.split('/')) {
		if (part === '..') out.pop();
		else if (part !== '.') out.push(part);
	}
	return out.join('/');
}

/** The file an image mask names, or null for a sprite, a game texture or a file that is not in reach. */
export function maskImageFile(value: string, sourceFile: string | null): string | null {
	const source = maskImageSource(value);
	if (!source || !extension(source) || source.includes('://')) return null;
	if (source.startsWith('/')) return resolveSourcePath(source);
	return sourceFile ? normalise(join(dirname(sourceFile), source)) : null;
}

/** The same gradient with every stop white, so the preview shows where the element shows. */
function previewCss(gradient: Gradient): string {
	return formatGradient({ ...gradient, stops: gradient.stops.map((stop) => ({ ...stop, colour: { r: 1, g: 1, b: 1, a: stop.colour.a } })) });
}

/** A well that opens the mask editor, showing the mask as it is now. */
export function MaskButton(props: Props) {
	const anchor = useRef<HTMLButtonElement>(null);
	const [open, setOpen] = useState(false);
	const opened = useRef(props.value);
	const gradient = parseGradient(props.value);

	return (
		<>
			<button
				ref={anchor}
				type="button"
				className={'well' + (open ? ' open' : '')}
				disabled={props.disabled}
				title="Edit the mask"
				onClick={() => {
					opened.current = props.value;
					setOpen(!open);
				}}
			>
				<span className={!gradient && maskImageSource(props.value) ? 'mask-well-image' : ''} style={gradient ? { background: previewCss(gradient) } : undefined} />
			</button>
			{open && anchor.current && (
				<MaskPopover
					{...props}
					anchor={anchor.current}
					value={opened.current}
					onClose={(picked) => {
						setOpen(false);
						if (picked !== null && picked !== normalised(opened.current)) props.onCommit(picked);
						else props.onCancel();
					}}
				/>
			)}
		</>
	);
}

/** A value as the editor would write it, so opening and closing it on an unchanged mask writes nothing. */
function normalised(value: string): string {
	const gradient = parseGradient(value);
	return gradient ? formatGradient(gradient) : value.trim();
}

function MaskPopover({ anchor, value, sourceFile, width, height, elementName, onPreview, onClose }: Props & { anchor: HTMLElement; onClose: (picked: string | null) => void }) {
	const root = useRef<HTMLDivElement>(null);
	const [position, setPosition] = useState<{ left: number; top: number } | null>(null);
	const parsed = parseGradient(value);
	const [source, setSource] = useState<Source>(maskImageSource(value) ? 'image' : 'gradient');
	const [gradient, setGradient] = useState<Gradient>(parsed ?? defaultGradient());
	const [image, setImage] = useState(maskImageSource(value) ? value.trim() : '');
	const [selected, setSelected] = useState(0);
	/** Whether the gradient differs from what was written: a mask the editor cannot read is only replaced once it is edited. */
	const [touched, setTouched] = useState(false);

	const current = source === 'image' ? image : touched || parsed ? formatGradient(gradient) : value.trim();
	const latest = useRef({ current, onClose });
	latest.current = { current, onClose };

	useLayoutEffect(() => setPosition(placePopover(anchor, root.current!)), [anchor]);

	const frame = useRef(0);
	const first = useRef(true);
	useEffect(() => {
		if (first.current) {
			first.current = false;
			return;
		}
		cancelAnimationFrame(frame.current);
		if (current) frame.current = requestAnimationFrame(() => onPreview(current));
	}, [current]);

	useEffect(() => {
		const finish = (picked: string | null) => {
			cancelAnimationFrame(frame.current);
			latest.current.onClose(picked);
		};
		const onDown = (event: MouseEvent) => {
			if (root.current?.contains(event.target as Node) || anchor.contains(event.target as Node)) return;
			finish(latest.current.current);
		};
		const onKey = (event: KeyboardEvent) => {
			if (event.target instanceof HTMLElement && event.target.dataset.dirty) return;
			if (event.key === 'Escape') {
				event.stopPropagation();
				finish(null);
			}
			else if (event.key === 'Enter' && !(event.target instanceof HTMLInputElement) && !(event.target instanceof HTMLSelectElement)) finish(latest.current.current);
		};
		const onAnchor = () => finish(latest.current.current);
		window.addEventListener('mousedown', onDown, true);
		window.addEventListener('keydown', onKey, true);
		anchor.addEventListener('click', onAnchor);
		return () => {
			window.removeEventListener('mousedown', onDown, true);
			window.removeEventListener('keydown', onKey, true);
			anchor.removeEventListener('click', onAnchor);
		};
	}, [anchor]);

	const edit = (next: Gradient) => {
		setGradient(next);
		setTouched(true);
	};

	const makeImage = async () => {
		const made = await writeMaskImage(gradient, width, height, elementName);
		if (typeof made === 'string') return made;
		setImage(`image(${made.reference})`);
		setSource('image');
		await openInEditor(made.file);
		return '';
	};

	return createPortal(
		<div
			ref={root}
			className="mask-editor"
			style={position ? { left: position.left, top: position.top } : { left: -9999, top: 0 }}
			onContextMenu={(event) => event.preventDefault()}
		>
			<div className="segmented mk-source">
				<button className={source === 'gradient' ? 'active' : ''} onClick={() => setSource('gradient')}>Gradient</button>
				<button className={source === 'image' ? 'active' : ''} onClick={() => setSource('image')}>Image</button>
			</div>
			{source === 'gradient' ? (
				<GradientEditor
					gradient={gradient}
					unreadable={!parsed && !!value.trim() && !maskImageSource(value) && !touched}
					width={width}
					height={height}
					selected={selected}
					onSelect={setSelected}
					onChange={edit}
					onMakeImage={makeImage}
				/>
			) : (
				<ImageEditor value={image} sourceFile={sourceFile} onMakeImage={makeImage} />
			)}
		</div>,
		document.body,
	);
}

function GradientEditor({ gradient, unreadable, width, height, selected, onSelect, onChange, onMakeImage }: {
	gradient: Gradient;
	unreadable: boolean;
	width: number;
	height: number;
	selected: number;
	onSelect: (index: number) => void;
	onChange: (gradient: Gradient) => void;
	onMakeImage: () => Promise<string>;
}) {
	const [error, setError] = useState('');
	const aspect = width > 0 && height > 0 ? height / width : 1;
	const previewHeight = clamp(Math.round(296 * aspect), 48, 200);
	const previewWidth = Math.round(previewHeight / aspect) > 296 ? 296 : Math.round(previewHeight / aspect);
	const stop = gradient.stops[selected] ?? gradient.stops[0];
	const centred = gradient.kind !== 'linear';

	const setStop = (index: number, changes: Partial<GradientStop>) => onChange({ ...gradient, stops: gradient.stops.map((entry, at) => (at === index ? { ...entry, ...changes } : entry)) });
	const removeStop = (index: number) => {
		if (gradient.stops.length <= 2) return;
		onChange({ ...gradient, stops: gradient.stops.filter((_, at) => at !== index) });
		onSelect(Math.max(0, index - 1));
	};

	return (
		<>
			{unreadable && <p className="mk-note">The mask is written in a form this editor cannot change. An edit here replaces it with a gradient.</p>}
			<Drag
				className="mk-preview cp-checker"
				style={{ width: previewWidth, height: previewHeight }}
				label={centred ? 'Centre' : 'Direction'}
				onMove={(x, y) => {
					if (centred) onChange({ ...gradient, x: Math.round(x * 100), y: Math.round(y * 100) });
					else onChange({ ...gradient, angle: Math.round(((Math.atan2(x - 0.5, 0.5 - y) * 180) / Math.PI + 360) % 360) });
				}}
				onKey={(dx, dy) => {
					if (centred) onChange({ ...gradient, x: clamp(gradient.x + dx, 0, 100), y: clamp(gradient.y + dy, 0, 100) });
					else onChange({ ...gradient, angle: (gradient.angle + (dx || dy) + 360) % 360 });
				}}
			>
				<span className="mk-fill" style={{ background: previewCss(gradient) }} />
				{centred && <span className="cp-thumb" style={{ left: `${gradient.x}%`, top: `${gradient.y}%` }} />}
			</Drag>

			<div className="segmented mk-kind">
				{KINDS.map(([kind, label]) => (
					<button key={kind} className={gradient.kind === kind ? 'active' : ''} onClick={() => onChange({ ...gradient, kind, angle: kind === 'linear' ? 180 : kind === 'conic' ? 0 : gradient.angle })}>{label}</button>
				))}
			</div>

			<div className="mk-fields">
				{gradient.kind !== 'radial' && (
					<NumberInput label={gradient.kind === 'linear' ? 'Angle' : 'From'} value={gradient.angle} unit="°" min={-360} max={360} onChange={(angle) => onChange({ ...gradient, angle })} />
				)}
				{gradient.kind === 'radial' && (
					<>
						<div className="segmented">
							<button className={gradient.shape === 'circle' ? 'active' : ''} onClick={() => onChange({ ...gradient, shape: 'circle' })}>Circle</button>
							<button className={gradient.shape === 'ellipse' ? 'active' : ''} onClick={() => onChange({ ...gradient, shape: 'ellipse' })}>Ellipse</button>
						</div>
						<select value={gradient.size} title="How far the gradient reaches" onChange={(event) => onChange({ ...gradient, size: event.target.value as RadialSize })}>
							{RADIAL_SIZES.map((size) => <option key={size} value={size}>{SIZE_NAMES[size]}</option>)}
						</select>
					</>
				)}
				{centred && (
					<>
						<NumberInput label="X" value={gradient.x} unit="%" min={-100} max={200} onChange={(x) => onChange({ ...gradient, x })} />
						<NumberInput label="Y" value={gradient.y} unit="%" min={-100} max={200} onChange={(y) => onChange({ ...gradient, y })} />
					</>
				)}
			</div>

			<StopStrip gradient={gradient} selected={selected} onSelect={onSelect} onChange={onChange} onRemove={removeStop} />

			<div className="mk-fields">
				<NumberInput label="Position" value={stop.position} unit="%" min={0} max={100} onChange={(position) => setStop(selected, { position })} />
				<NumberInput label="Opacity" value={Math.round(stop.colour.a * 100)} unit="%" min={0} max={100} onChange={(opacity) => setStop(selected, { colour: { ...stop.colour, a: opacity / 100 } })} />
				<button className="cp-icon" title="Remove stop (Delete)" disabled={gradient.stops.length <= 2} onClick={() => removeStop(selected)}>×</button>
			</div>

			<div className="mk-actions">
				<button className="button" title="Swap shown and hidden" onClick={() => onChange({ ...gradient, stops: gradient.stops.map((entry) => ({ ...entry, colour: { ...entry.colour, a: 1 - entry.colour.a } })) })}>Invert</button>
				<button
					className="button"
					title="Write this gradient as a PNG to paint on, and open it in your image editor"
					onClick={async () => setError(await onMakeImage())}
				>
					Paint as Image
				</button>
			</div>
			{error && <p className="mk-error">{error}</p>}
		</>
	);
}

/** The stops along a bar: drag one to move it, click the bar to add one, Delete removes the selected one. */
function StopStrip({ gradient, selected, onSelect, onChange, onRemove }: {
	gradient: Gradient;
	selected: number;
	onSelect: (index: number) => void;
	onChange: (gradient: Gradient) => void;
	onRemove: (index: number) => void;
}) {
	const bar = useRef<HTMLDivElement>(null);
	const dragging = useRef<number | null>(null);
	const sorted = [...gradient.stops].sort((a, b) => a.position - b.position);
	const strip = `linear-gradient(to right, ${sorted.map((entry) => `${cssColour({ r: 1, g: 1, b: 1, a: entry.colour.a })} ${entry.position}%`).join(', ')})`;

	const at = (clientX: number) => {
		const box = bar.current!.getBoundingClientRect();
		return Math.round(clamp(((clientX - box.left) / box.width) * 100, 0, 100) * 10) / 10;
	};
	const move = (index: number, position: number) => onChange({ ...gradient, stops: gradient.stops.map((entry, i) => (i === index ? { ...entry, position } : entry)) });

	return (
		<div
			ref={bar}
			className="mk-strip"
			onPointerDown={(event) => {
				if ((event.target as HTMLElement).closest('.mk-stop')) return;
				const position = at(event.clientX);
				const neighbour = sorted.reduce((best, entry) => (Math.abs(entry.position - position) < Math.abs(best.position - position) ? entry : best));
				const index = gradient.stops.length;
				onChange({ ...gradient, stops: [...gradient.stops, { colour: { ...neighbour.colour, a: opacityAt(gradient.stops, position) }, position }] });
				onSelect(index);
				dragging.current = index;
				event.currentTarget.setPointerCapture(event.pointerId);
			}}
			onPointerMove={(event) => {
				if (dragging.current !== null && event.currentTarget.hasPointerCapture(event.pointerId)) move(dragging.current, at(event.clientX));
			}}
			onPointerUp={() => {
				dragging.current = null;
			}}
		>
			<span className="mk-bar cp-checker"><span style={{ background: strip }} /></span>
			{gradient.stops.map((entry, index) => (
				<button
					key={index}
					className={'mk-stop' + (index === selected ? ' selected' : '')}
					style={{ left: `${entry.position}%` }}
					title={`${Math.round(entry.position)}%, opacity ${Math.round(entry.colour.a * 100)}%`}
					onPointerDown={(event) => {
						onSelect(index);
						dragging.current = index;
						bar.current!.setPointerCapture(event.pointerId);
						event.currentTarget.focus();
					}}
					onKeyDown={(event) => {
						const step = event.shiftKey ? 10 : 1;
						if (event.key === 'ArrowLeft' || event.key === 'ArrowRight') {
							event.preventDefault();
							move(index, clamp(entry.position + (event.key === 'ArrowLeft' ? -step : step), 0, 100));
						}
						else if (event.key === 'Delete' || event.key === 'Backspace') {
							event.preventDefault();
							event.stopPropagation();
							onRemove(index);
						}
					}}
				>
					<span className="cp-checker"><span style={{ background: cssColour({ r: 1, g: 1, b: 1, a: entry.colour.a }) }} /></span>
				</button>
			))}
		</div>
	);
}

function ImageEditor({ value, sourceFile, onMakeImage }: { value: string; sourceFile: string | null; onMakeImage: () => Promise<string> }) {
	const file = value ? maskImageFile(value, sourceFile) : null;
	const [thumbnail, setThumbnail] = useState<string | null>(null);
	const [error, setError] = useState('');
	const revision = store.use((state) => state.revision);

	useEffect(() => {
		let url: string | null = null;
		let live = true;
		if (file) {
			host.readFile(file).then((bytes: Uint8Array | null) => {
				if (!live || !bytes) return;
				url = URL.createObjectURL(new Blob([bytes as BlobPart]));
				setThumbnail(url);
			});
		}
		else setThumbnail(null);
		return () => {
			live = false;
			if (url) URL.revokeObjectURL(url);
		};
	}, [file, revision]);

	const source = value ? maskImageSource(value) : null;

	return (
		<>
			{file ? (
				<>
					<div className="mk-image cp-checker">{thumbnail && <img src={thumbnail} alt="" draggable={false} />}</div>
					<p className="mk-path" title={file}>{source}</p>
					<div className="mk-actions">
						<button className="button" onClick={async () => setError(await openInEditor(file))}>Edit in Image Editor</button>
						<button className="button" onClick={() => host.openSaved(file, 'reveal')}>Show in Folder</button>
					</div>
					<p className="mk-note">Transparent pixels hide the element and opaque ones show it. Save in your image editor and the canvas updates.</p>
				</>
			) : source ? (
				<p className="mk-note">The mask is the sprite or texture {source}, which has no file of its own to open.</p>
			) : (
				<>
					<p className="mk-note">No image mask yet. Paint as Image writes the gradient as a PNG to paint on.</p>
					<div className="mk-actions">
						<button className="button" onClick={async () => setError(await onMakeImage())}>Paint as Image</button>
					</div>
				</>
			)}
			{error && <p className="mk-error">{error}</p>}
		</>
	);
}

/** Opens a file in the image editor chosen in Preferences, or the system's default. Resolves with an error, or empty. */
async function openInEditor(file: string): Promise<string> {
	const error = await host.openWith(file, store.get().settings.imageEditor);
	return error ? `Could not open the image: ${error}` : '';
}

/** Draws a gradient into a canvas the size of the element, white where it shows, the way the renderer lays it out. */
export function rasteriseGradient(gradient: Gradient, width: number, height: number): HTMLCanvasElement {
	const canvas = document.createElement('canvas');
	canvas.width = width;
	canvas.height = height;
	const context = canvas.getContext('2d')!;
	const stops = [...gradient.stops].sort((a, b) => a.position - b.position);
	const fill = (paint: CanvasGradient) => {
		for (const entry of stops) paint.addColorStop(clamp(entry.position / 100, 0, 1), cssColour({ r: 1, g: 1, b: 1, a: entry.colour.a }));
		return paint;
	};

	const cx = (gradient.x / 100) * width;
	const cy = (gradient.y / 100) * height;
	if (gradient.kind === 'linear') {
		const radians = (gradient.angle * Math.PI) / 180;
		const dx = Math.sin(radians);
		const dy = -Math.cos(radians);
		const half = (Math.abs(width * dx) + Math.abs(height * dy)) / 2;
		context.fillStyle = fill(context.createLinearGradient(width / 2 - dx * half, height / 2 - dy * half, width / 2 + dx * half, height / 2 + dy * half));
		context.fillRect(0, 0, width, height);
	}
	else if (gradient.kind === 'conic') {
		context.fillStyle = fill(context.createConicGradient(((gradient.angle - 90) * Math.PI) / 180, cx, cy));
		context.fillRect(0, 0, width, height);
	}
	else {
		const sideX = [cx, width - cx];
		const sideY = [cy, height - cy];
		const near = gradient.size.startsWith('closest');
		const pickX = near ? Math.min(...sideX) : Math.max(...sideX);
		const pickY = near ? Math.min(...sideY) : Math.max(...sideY);
		let rx: number;
		let ry: number;
		if (gradient.shape === 'circle') {
			rx = ry = gradient.size.endsWith('side') ? (near ? Math.min(pickX, pickY) : Math.max(pickX, pickY)) : Math.hypot(pickX, pickY);
		}
		else if (gradient.size.endsWith('side')) [rx, ry] = [pickX, pickY];
		else [rx, ry] = [pickX * Math.SQRT2, pickY * Math.SQRT2];
		rx = Math.max(rx, 0.5);
		ry = Math.max(ry, 0.5);
		context.translate(cx, cy);
		context.scale(1, ry / rx);
		context.fillStyle = fill(context.createRadialGradient(0, 0, 0, 0, 0, rx));
		context.fillRect(-cx, (-cy * rx) / ry, width, (height * rx) / ry);
	}
	return canvas;
}

/** Writes the gradient as a PNG under UI/art/masks, named for the element, and says how a stylesheet names it. */
async function writeMaskImage(gradient: Gradient, width: number, height: number, elementName: string): Promise<{ file: string; reference: string } | string> {
	const { project } = store.get();
	if (!project) return 'Open a project first.';
	const w = Math.max(1, Math.round(width));
	const h = Math.max(1, Math.round(height));
	const blob = await new Promise<Blob | null>((resolve) => rasteriseGradient(gradient, w, h).toBlob(resolve, 'image/png'));
	if (!blob) return 'Could not draw the image.';

	const base = (elementName.replace(/[^\w-]+/g, '_').replace(/^_+|_+$/g, '') || 'mask') + '_mask';
	let name = base;
	for (let index = 2; await host.exists(join(project.root, 'UI/art/masks', name + '.png')); index++) name = `${base}_${index}`;
	const file = join(project.root, 'UI/art/masks', name + '.png');
	await host.writeFile(file, new Uint8Array(await blob.arrayBuffer()));
	return { file, reference: `/UI/art/masks/${name}.png` };
}

function NumberInput({ label, value, unit, min, max, onChange }: { label: string; value: number; unit: string; min: number; max: number; onChange: (value: number) => void }) {
	const text = String(Math.round(value * 10) / 10);
	const [draft, setDraft] = useState<string | null>(null);
	const apply = () => {
		if (draft === null) return;
		const parsed = parseFloat(draft);
		setDraft(null);
		if (!Number.isNaN(parsed)) onChange(clamp(parsed, min, max));
	};
	return (
		<label className="mk-number">
			<span className="mk-label">{label}</span>
			<span className="cp-number">
				<input
					value={draft ?? text}
					data-dirty={draft !== null ? 'true' : undefined}
					spellCheck={false}
					onChange={(event) => setDraft(event.target.value)}
					onFocus={(event) => event.target.select()}
					onBlur={apply}
					onKeyDown={(event) => {
						if (event.key === 'Enter') apply();
						else if (event.key === 'Escape' && draft !== null) {
							setDraft(null);
							event.stopPropagation();
						}
						else if (event.key === 'ArrowUp' || event.key === 'ArrowDown') {
							event.preventDefault();
							setDraft(null);
							onChange(clamp(Math.round(value) + (event.shiftKey ? 10 : 1) * (event.key === 'ArrowUp' ? 1 : -1), min, max));
						}
					}}
				/>
				<span>{unit}</span>
			</span>
		</label>
	);
}
