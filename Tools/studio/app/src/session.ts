import type { Dialog } from './Dialogs';
import type { Target } from './edit/target';
import { followMoves, namesFiles, sidecarOf } from './edit/assets';
import { applyEdits, TextEdit } from './edit/rcss';
import { Diagnostic, EngineClient, Inspection, TreeNode } from './engine';
import { showPanel } from './dock';
import { BuildStatus, host, HostState, ProjectInfo, TreeFile, UpdateStatus } from './host';
import { COMMANDS, keysFor, toAccelerator } from './keys';
import { formatModel } from './lang/formatting';
import { languageFor, monaco } from './monaco';
import { basename, dirname, extension, isUnder, join, relativeTo, stem } from './paths';
import { loadSettings, saveSettings, Settings } from './settings';
import { createStore } from './store';
import { blankMachine } from './edit/fsm';
import { defaultStops, formatRampFile } from './edit/ramp';

export interface Reveal {
	path: string;
	line: number;
	column: number;
	/** Changes on every request, so revealing the same place twice still scrolls. */
	nonce: number;
}

export interface Timeline {
	/** Seconds since the document opened. */
	time: number;
	playing: boolean;
}

export type InputDevice = 'keyboard' | 'mouse' | 'gamepad';
export type ColourVision = 'none' | 'protanopia' | 'deuteranopia' | 'tritanopia' | 'achromatopsia';

/** What a player can change in the game's own settings, which the canvas draws the document under. */
export interface PlayerSettings {
	themes: string[];
	textScale: number;
	reducedMotion: boolean;
	instantText: boolean;
	textSpeed: number;
	screenEffects: boolean;
	inputDevice: InputDevice;
	confirmButton: 'south' | 'east';
	vision: ColourVision;
}

export const DEFAULT_PLAYER: PlayerSettings = {
	themes: [],
	textScale: 1,
	reducedMotion: false,
	instantText: false,
	textSpeed: 1,
	screenEffects: true,
	inputDevice: 'keyboard',
	confirmButton: 'south',
	vision: 'none',
};

/** How many of the player's settings differ from the game's defaults. */
export function changedPlayerSettings(player: PlayerSettings): number {
	return (Object.keys(DEFAULT_PLAYER) as (keyof PlayerSettings)[]).filter((name) =>
		JSON.stringify(player[name]) !== JSON.stringify(DEFAULT_PLAYER[name])).length;
}

export interface State {
	hostState: HostState | null;
	project: ProjectInfo | null;
	projectFiles: string[];
	libraryFiles: string[];
	engineReady: boolean;
	/** The .rml on the canvas, as a host path. */
	document: string | null;
	documentOpen: boolean;
	/** Set once the renderer has crashed: what it reported, and the document it was showing. */
	engineCrash: { message: string; document: string | null } | null;
	openFiles: string[];
	activeFile: string | null;
	dirty: Record<string, true>;
	tree: TreeNode | null;
	selection: string | null;
	hover: string | null;
	inspection: Inspection | null;
	/** Where new properties on the selected element are written, once the person has said. */
	writeTarget: Target | null;
	diagnostics: Diagnostic[];
	/** The accessibility and performance checks against the document as it stands. */
	checks: Diagnostic[];
	/** The last flashing check, and the document it was run on. */
	flash: { document: string; result: Diagnostic } | null;
	/** The contrast ratio the checks hold normal text to: 4.5, or 7 for a high-contrast theme. */
	contrast: number;
	width: number;
	height: number;
	/** Null derives the ratio from the height against 1080, as the game does. */
	dpRatio: number | null;
	zoom: number | 'fit';
	/** How far the document has been dragged past where scrolling can take it, in screen pixels. */
	pan: { x: number; y: number };
	mode: 'edit' | 'play';
	player: PlayerSettings;
	culture: string;
	update: UpdateStatus | null;
	/** Which of the Folio checkout's own builds are behind its sources, and why. */
	builds: BuildStatus;
	/** A build the Terminal panel is asked to run in place of a shell. */
	terminalBuild: keyof BuildStatus | 'studio' | null;
	status: string;
	/** Every status message shown this session, oldest first, so one that was replaced can still be read. */
	messages: { time: number; text: string }[];
	/** What the control under the pointer does, from its title, for the bar along the bottom. */
	hint: string;
	reveal: Reveal | null;
	/** Bumps whenever the engine's document was reloaded, for views that read it directly. */
	revision: number;
	/** The element whose text is being typed over on the canvas. */
	editing: string | null;
	/** Canvas pixels drawn per document pixel, which follows the zoom so a zoomed canvas is sharp. */
	renderScale: number;
	settings: Settings;
	/** The document's clock held still or played from its first frame, for looking at motion. */
	timeline: Timeline | null;
	/** The dialog open over the app, if one is. */
	dialog: Dialog | null;
}

export const store = createStore<State>({
	hostState: null,
	project: null,
	projectFiles: [],
	libraryFiles: [],
	engineReady: false,
	document: null,
	documentOpen: false,
	engineCrash: null,
	openFiles: [],
	activeFile: null,
	dirty: {},
	tree: null,
	selection: null,
	hover: null,
	inspection: null,
	writeTarget: null,
	diagnostics: [],
	checks: [],
	flash: null,
	contrast: 4.5,
	width: 1920,
	height: 1080,
	dpRatio: null,
	zoom: 'fit',
	pan: { x: 0, y: 0 },
	mode: 'edit',
	player: DEFAULT_PLAYER,
	culture: '',
	update: null,
	builds: { libraries: null, preview: null },
	terminalBuild: null,
	status: '',
	messages: [],
	hint: '',
	reveal: null,
	revision: 0,
	editing: null,
	renderScale: 1,
	settings: loadSettings(),
	timeline: null,
	dialog: null,
});

const MESSAGE_LIMIT = 500;
/** How long a message stays in the top bar. It stays in Messages for the session. */
const STATUS_SECONDS = 8;
let loggedStatus = '';
let statusTimer = 0;
store.subscribe(() => {
	const { status, messages } = store.get();
	if (status === loggedStatus) return;
	loggedStatus = status;
	window.clearTimeout(statusTimer);
	if (!status) return;
	store.set({ messages: [...messages.slice(1 - MESSAGE_LIMIT), { time: Date.now(), text: status }] });
	// Work still in progress, such as "Opening project…", stays until whatever finishes it replaces it.
	if (!status.endsWith('…')) statusTimer = window.setTimeout(() => store.get().status === status && store.set({ status: '' }), STATUS_SECONDS * 1000);
});

/** The scale the canvas is drawn at right now, which is what "fit" currently comes to. */
export const canvasScale = { value: 1 };

/** How many panels need the document's clock running while the canvas tab is hidden behind another. */
export const clockWatchers = { value: 0 };
export const MIN_ZOOM = 0.05;
export const MAX_ZOOM = 8;

export const engine = new EngineClient();
const DEFAULT_WIDTH = 1920;
const DEFAULT_HEIGHT = 1080;

/** Properties the inspector resolves whether or not a rule set them. */
export const INSPECTED_PROPERTIES = [
	'display', 'position', 'left', 'top', 'right', 'bottom', 'z-index', 'width', 'height', 'min-width', 'min-height',
	'max-width', 'max-height', 'box-sizing', 'flex-direction', 'flex-wrap', 'justify-content', 'align-items', 'align-self',
	'flex-grow', 'flex-shrink', 'flex-basis', 'row-gap', 'column-gap',
	'margin-top', 'margin-right', 'margin-bottom', 'margin-left',
	'padding-top', 'padding-right', 'padding-bottom', 'padding-left',
	'font-family', 'font-size', 'font-weight', 'font-style', 'line-height', 'text-align', 'letter-spacing', 'color',
	'background-color', 'opacity',
	'border-top-width', 'border-right-width', 'border-bottom-width', 'border-left-width',
	'border-top-color', 'border-right-color', 'border-bottom-color', 'border-left-color',
	'border-top-left-radius-x', 'border-top-right-radius-x', 'border-bottom-right-radius-x', 'border-bottom-left-radius-x',
	'border-top-left-radius-y', 'border-top-right-radius-y', 'border-bottom-right-radius-y', 'border-bottom-left-radius-y',
	'overflow-x', 'overflow-y', 'transform', 'filter', 'box-shadow', 'decorator', 'font-effect', 'transition',
];

const TEXT_EXTENSIONS = new Set(['.rml', '.rcss', '.fsm', '.ramp', '.json', '.terms', '.md', '.txt']);
/** Files a tab shows a picture of, or a specimen of, rather than their text. */
export const IMAGE_EXTENSIONS = new Set(['.png', '.jpg', '.svg']);
export const FONT_EXTENSIONS = new Set(['.ttf', '.otf']);
const LISTED_EXTENSIONS = new Set(['.rml', '.rcss', '.fsm', '.ramp', '.json', '.terms', '.png', '.jpg', '.tga', '.svg', '.ttf', '.otf']);
/** Folio directories the renderer reads from: stylesheets and recipes, fonts, examples and the plugin's mocks. */
const FOLIO_DIRECTORIES = ['rcss', 'fonts', 'examples', 'UI'];

interface Mount {
	host: string;
	wasm: string;
}

const mounts: Mount[] = [];
const models = new Map<string, monaco.editor.ITextModel>();
const savedVersions = new Map<string, number>();
const pendingPush = new Set<string>();
let pushTimer: number | null = null;
let relistTimer: number | null = null;
let engineBooted: () => void;
const engineBoot = new Promise<void>((resolve) => (engineBooted = resolve));
let revealNonce = 0;

function key(path: string): string {
	return path.toLowerCase();
}

function toWasm(hostPath: string): string[] {
	return mounts.filter((mount) => isUnder(mount.host, hostPath)).map((mount) => mount.wasm + hostPath.slice(mount.host.length));
}

/** The host directory the open document's root-relative paths resolve against. */
function documentRoot(): Mount | null {
	const { project, document } = store.get();
	if (!project || !document) return null;
	if (isUnder(project.root, document) && toWasm(document).some((path) => path.startsWith('/project/')))
		return { host: project.root, wasm: '/project' };
	return { host: project.folioRoot, wasm: '/folio' };
}

/**
 * Turns a path as the renderer reports it into a file on disk.
 *
 * The renderer names files the way documents do, root-relative, with /folio/ standing for the
 * plugin's own stylesheets. This is the same resolution its file interface performs.
 */
export function resolveSourcePath(reported: string): string | null {
	const { project } = store.get();
	const root = documentRoot();
	if (!project || !root || !reported) return null;

	const path = reported.replace(/\\/g, '/').replace(/^\/+/, '');
	if (path.startsWith('folio/examples/')) return join(project.folioRoot, 'examples', path.slice('folio/examples/'.length));
	if (path.startsWith('folio/')) return join(project.folioRoot, 'rcss', path.slice('folio/'.length));
	if (path.startsWith('project/')) return join(project.root, path.slice('project/'.length));
	return join(root.host, path);
}

async function mirror(hostDirectory: string, wasmDirectory: string): Promise<void> {
	if (mounts.some((mount) => key(mount.host) === key(hostDirectory) && mount.wasm === wasmDirectory)) return;
	if (!(await host.exists(hostDirectory))) return;

	await engineBoot;
	const files: TreeFile[] = await host.readTree(hostDirectory);
	// Read in batches of about this much, so a project with gigabytes under UI/ loads rather than failing in one reply.
	const batchBytes = 32 * 1024 * 1024;
	for (let start = 0; start < files.length;) {
		let end = start;
		let bytes = 0;
		while (end < files.length && (end === start || bytes + files[end].size <= batchBytes)) bytes += files[end++].size;
		const batch = files.slice(start, end);
		const data: (Uint8Array | null)[] = await host.readTreeFiles(hostDirectory, batch.map((file) => file.path));
		batch.forEach((file, index) => {
			const contents = data[index];
			if (contents) engine.writeFile(wasmDirectory + '/' + file.path, contents);
		});
		start = end;
	}
	mounts.push({ host: hostDirectory, wasm: wasmDirectory });
	host.watch(hostDirectory);
}

/** Looks again at whether the Folio checkout's builds are behind its sources. */
export async function checkBuilds() {
	store.set({ builds: await host.checkBuilds() });
}

function setStatus(status: string) {
	store.set({ status });
}

export async function initialise() {
	const hostState: HostState = await host.state();
	store.set({ hostState });
	host.onFilesChanged(onFilesChanged);
	await bootEngine();
	pushMenuState();
	if (updateCheckEnabled()) host.checkUpdates().then((update: UpdateStatus) => store.set({ update }));
	if (hostState.initialProject) await openProject(hostState.initialProject, hostState.initialDocument);
}

/** Tells the menu bar what to mark and which key to show beside each command. */
let sentMenuState = '';

function pushMenuState() {
	const { settings, mode } = store.get();
	const keys: Record<string, string | undefined> = {};
	for (const entry of COMMANDS) keys[entry.id] = toAccelerator(keysFor(entry.id, settings.keys)[0]);
	const state = { updateCheck: settings.updateCheck, mode, keys };
	// The shell rebuilds the whole native menu bar on each one, and most settings changes leave it as it was.
	const serialised = JSON.stringify(state);
	if (serialised === sentMenuState) return;
	sentMenuState = serialised;
	host.setMenuState(state);
}

export function updateSettings(changes: Partial<Settings>) {
	const settings = { ...store.get().settings, ...changes };
	saveSettings(settings);
	store.set({ settings });
	pushMenuState();
}

export function updateCheckEnabled(): boolean {
	return store.get().settings.updateCheck;
}

/** Asks the remote now, whatever the setting, and says what it found. */
export async function checkForUpdatesNow() {
	setStatus('Checking for updates…');
	const update: UpdateStatus = await host.checkUpdates();
	store.set({ update });
	setStatus(update.latest === null ? 'Could not read release tags from origin' : update.available ? '' : `Version ${update.current} is the latest`);
}

export function toggleUpdateCheck() {
	const enabled = !updateCheckEnabled();
	updateSettings({ updateCheck: enabled });
	setStatus(enabled ? 'Checking for updates at startup' : 'No longer checking for updates at startup');
}

async function bootEngine() {
	engine.onCrash = (message) => {
		const crashed = store.get().document;
		// The document comes off the canvas, so the restart does not open straight back into the crash.
		store.set({
			engineCrash: { message, document: crashed }, document: null, documentOpen: false,
			tree: null, selection: null, hover: null, inspection: null,
			status: 'The renderer crashed' + (crashed ? ' on ' + basename(crashed) : '') + ': ' + message,
		});
	};
	engine.acceptsKeys = () => store.get().mode === 'play' && document.activeElement === engine.canvas;
	await engine.boot();
	store.set({ engineReady: true });
	engineBooted();
}

async function listProjectFiles(project: ProjectInfo): Promise<string[]> {
	const out: string[] = [];
	const add = async (directory: string) => {
		if (!(await host.exists(directory))) return;
		const files: TreeFile[] = await host.listTree(directory);
		for (const file of files) {
			if (LISTED_EXTENSIONS.has(extension(file.path))) out.push(join(directory, file.path));
		}
	};
	await add(join(project.root, 'UI'));
	// A project that is the plugin itself keeps its documents beside its stylesheets.
	if (key(project.root) === key(project.folioRoot)) {
		await add(join(project.root, 'rcss'));
		await add(join(project.root, 'examples'));
	}
	return out.sort();
}

async function listLibraryFiles(project: ProjectInfo): Promise<string[]> {
	const out: string[] = [];
	for (const directory of ['rcss/recipes', 'examples', 'rcss/lib']) {
		const base = join(project.folioRoot, directory);
		if (!(await host.exists(base))) continue;
		const files: TreeFile[] = await host.listTree(base);
		for (const file of files) {
			if (!file.path.includes('/') && ['.rml', '.rcss'].includes(extension(file.path))) out.push(join(base, file.path));
		}
	}
	return out.sort();
}

export async function pickProject() {
	const root: string | null = await host.pickProject();
	if (root) await openProject(root);
}

/** The tabs open in each project, remembered so reopening it puts them back. */
const OPEN_FILES_KEY = 'folio.studio.open:';

interface OpenFiles {
	files: string[];
	active: string | null;
	document: string | null;
}

/** Off while a project is opening, so its empty starting state does not overwrite what it remembered. */
let rememberingOpenFiles = false;
let rememberedOpenFiles: unknown[] = [];

store.subscribe(() => {
	const { project, openFiles, activeFile, document } = store.get();
	const current = [project, openFiles, activeFile, document];
	if (current.every((value, index) => value === rememberedOpenFiles[index])) return;
	rememberedOpenFiles = current;
	if (!project || !rememberingOpenFiles || host.testing) return;
	const remembered: OpenFiles = { files: openFiles, active: activeFile, document };
	localStorage.setItem(OPEN_FILES_KEY + key(project.root), JSON.stringify(remembered));
});

function loadOpenFiles(root: string): OpenFiles | null {
	if (host.testing) return null;
	try {
		return JSON.parse(localStorage.getItem(OPEN_FILES_KEY + key(root)) ?? 'null');
	} catch {
		return null;
	}
}

/** Reopens the tabs a project last had, skipping any whose file has gone. Returns its canvas document. */
async function restoreOpenFiles(remembered: OpenFiles): Promise<string | null> {
	const present = new Set<string>();
	for (const file of remembered.files) {
		if (await host.exists(file)) present.add(file);
	}
	for (const file of remembered.files) {
		if (present.has(file)) await openFile(file);
	}
	return remembered.document && present.has(remembered.document) ? remembered.document : null;
}

export async function openProject(root: string, initialDocument: string | null = null) {
	rememberingOpenFiles = false;
	try {
		await openProjectFiles(root, initialDocument);
	} finally {
		rememberingOpenFiles = true;
		rememberedOpenFiles = [];
		store.set({});
	}
}

async function openProjectFiles(root: string, initialDocument: string | null) {
	setStatus('Opening project…');
	const project: ProjectInfo = await host.openProject(root);

	for (const model of models.values()) model.dispose();
	models.clear();
	savedVersions.clear();
	mounts.length = 0;
	await engineBoot;
	engine.close();

	store.set({
		project, projectFiles: [], libraryFiles: [], document: null, documentOpen: false, openFiles: [], activeFile: null,
		dirty: {}, tree: null, selection: null, hover: null, inspection: null, diagnostics: [],
	});

	for (const directory of FOLIO_DIRECTORIES) await mirror(join(project.folioRoot, directory), '/folio/' + directory);
	await mirror(join(project.root, 'UI'), '/project/UI');

	const [projectFiles, libraryFiles] = await Promise.all([listProjectFiles(project), listLibraryFiles(project)]);
	store.set({ projectFiles, libraryFiles });
	setStatus('');
	checkBuilds();

	const remembered = loadOpenFiles(project.root);
	const restored = remembered ? await restoreOpenFiles(remembered) : null;
	const first = initialDocument
		? (initialDocument.includes(':') || initialDocument.startsWith('/') ? initialDocument.replace(/\\/g, '/') : join(project.root, initialDocument))
		: remembered ? restored : projectFiles.find((file) => extension(file) === '.rml');
	if (first) await openDocument(first);
	const { openFiles } = store.get();
	if (remembered?.active && openFiles.includes(remembered.active) && extension(remembered.active) !== '.rml') store.set({ activeFile: remembered.active });
}

let opening = 0;

/** Puts a document on the canvas and in the code editor. */
export async function openDocument(path: string) {
	const { project } = store.get();
	if (!project) return;
	const token = ++opening;

	// Documents can live outside UI/, and whatever sits beside one is what its relative paths reach.
	// Not for what Folio ships: that is mounted already, and its parent is every plugin the project has.
	const shipped = key(project.folioRoot) !== key(project.root) && isUnder(project.folioRoot, path);
	if (isUnder(project.root, path) && !shipped) {
		const top = relativeTo(project.root, path).split('/')[0];
		await mirror(join(project.root, top), '/project/' + top);
	}
	if (token !== opening) return;

	store.set({ document: path, selection: null, hover: null, inspection: null });
	await openFile(path);
	if (token !== opening) return;

	// A document that says what size it was designed for is shown at that size, as the engine's picker
	// fills it in for whoever assigns the document, and at 1x: the size is in dp, and a surface or panel
	// does not shrink with its own height the way a full-screen document follows the viewport.
	// One that does not is shown as it last was, or at the default, never at the last document's size.
	const declared = /<meta\s+name="folio-size"\s+content="(\d+)\s*x\s*(\d+)"/i.exec(peekModel(path)?.getValue() ?? '');
	if (declared) store.set({ width: Number(declared[1]), height: Number(declared[2]), dpRatio: 1 });
	else store.set(documentSizes.get(key(path)) ?? { width: DEFAULT_WIDTH, height: DEFAULT_HEIGHT, dpRatio: null });
	reopen();
}

/** The time the renderer is told it is: the wall clock, or the timeline's moment when that is open. */
function engineTime(): number {
	const { timeline } = store.get();
	return timeline ? timelineBase + timeline.time : performance.now() / 1000;
}

/** What the timeline's zero is on the renderer's clock: the moment the document was last opened. */
let timelineBase = 0;
/** How finely the timeline steps through time to reach a moment. Animations sample at this rate. */
const TIMELINE_STEP = 1 / 60;

/** Rebuilds the renderer for the current document, which is what a change of size policy or theme needs. */
export function reopen() {
	const state = store.get();
	// A document opened again starts its animations again, so the timeline starts again with it.
	if (state.timeline) {
		timelineBase = performance.now() / 1000;
		store.set({ timeline: { ...state.timeline, time: 0 } });
	}
	const root = documentRoot();
	if (!state.document || !root || !engine.ready) return;

	const wasmDocument = toWasm(state.document).find((path) => path.startsWith(root.wasm + '/'));
	if (!wasmDocument) return;

	const opened = engine.open({
		root: root.wasm,
		document: wasmDocument,
		width: state.width,
		height: state.height,
		dpRatio: state.dpRatio ?? undefined,
		themes: state.player.themes,
		culture: state.culture || undefined,
		textScale: state.player.textScale,
		reducedMotion: state.player.reducedMotion,
		instantText: state.player.instantText,
		textSpeed: state.player.textSpeed,
		noScreenEffects: !state.player.screenEffects,
		inputDevice: state.player.inputDevice,
		confirmButton: state.player.confirmButton,
		simulate: state.player.vision,
		contrast: state.contrast,
		// Loaded a moment before its first frame: an animation updated with no time passed shows its last keyframe.
		time: engineTime() - 0.001,
	});
	store.set({ documentOpen: opened });
	refresh();
}

/** Re-reads everything the page shows about the live document. */
export function refresh() {
	const state = store.get();
	const diagnostics = engine.diagnostics();
	if (!engine.isOpen) {
		store.set({ tree: null, inspection: null, diagnostics, checks: [], revision: state.revision + 1 });
		return;
	}

	// One frame first: layout is what the boxes are read from, and a reload leaves it stale until drawn.
	engine.frame(engineTime());
	const tree = engine.tree();
	const checks = engine.checks();
	const inspection = state.selection !== null ? engine.inspect(state.selection, INSPECTED_PROPERTIES) : null;
	store.set({
		tree,
		diagnostics,
		checks,
		inspection,
		selection: inspection ? state.selection : null,
		revision: state.revision + 1,
	});
}

export function select(id: string | null) {
	const inspection = id !== null && engine.isOpen ? engine.inspect(id, INSPECTED_PROPERTIES) : null;
	const selection = inspection ? id : null;
	if (selection !== store.get().selection) setEditing(null);
	// A chosen target belongs to the element it was chosen for.
	const writeTarget = selection === store.get().selection ? store.get().writeTarget : null;
	store.set({ selection, inspection, writeTarget });
}

export function setWriteTarget(writeTarget: Target | null) {
	store.set({ writeTarget });
}

export function setHover(id: string | null) {
	if (store.get().hover !== id) store.set({ hover: id });
}

/** The size each document was last shown at, for one that does not declare its own. */
const documentSizes = new Map<string, { width: number; height: number; dpRatio: number | null }>();

export function setViewport(width: number, height: number, dpRatio: number | null) {
	store.set({ width, height, dpRatio });
	const { document } = store.get();
	if (document) documentSizes.set(key(document), { width, height, dpRatio });
	if (!engine.isOpen) return;
	engine.resize(width, height, dpRatio);
	refresh();
}

export function setZoom(zoom: number | 'fit') {
	if (zoom === 'fit') store.set({ zoom, pan: { x: 0, y: 0 } });
	else store.set({ zoom: Math.min(MAX_ZOOM, Math.max(MIN_ZOOM, zoom)) });
}

/** The most canvas pixels the renderer is asked for, since every effect layer is a target that size. */
const MAX_RENDER_PIXELS = 16_000_000;

/** Draws the document with enough pixels for the zoom it is shown at, and never fewer than its own. */
export function setRenderScale(wanted: number) {
	const { width, height, renderScale } = store.get();
	const limit = Math.sqrt(MAX_RENDER_PIXELS / (width * height));
	const next = Math.max(1, Math.round(Math.min(wanted, limit) * 20) / 20);
	if (next === renderScale) return;
	store.set({ renderScale: next });
	if (engine.ready && engine.setRenderScale(next)) refresh();
}

export function toggleTimeline() {
	if (store.get().timeline) {
		store.set({ timeline: null });
		return;
	}
	store.set({ timeline: { time: 0, playing: true } });
	reopen();
}

export function setTimelinePlaying(playing: boolean) {
	const { timeline, settings } = store.get();
	if (!timeline) return;
	// Play at the end means play again from the start.
	if (playing && timeline.time >= settings.timelineDuration) {
		seekTimeline(0);
		store.set({ timeline: { time: 0, playing: true } });
		return;
	}
	store.set({ timeline: { ...timeline, playing } });
}

/**
 * Shows the document as it is a number of seconds after opening. Animations only run forwards, so
 * going back opens the document again and steps from its start.
 */
export function seekTimeline(seconds: number) {
	const { timeline, settings } = store.get();
	if (!timeline || !engine.isOpen) return;
	const target = Math.max(0, Math.min(settings.timelineDuration, seconds));
	let from = timeline.time;
	if (target < from) {
		reopen();
		from = 0;
	}
	for (let time = from + TIMELINE_STEP; time < target; time += TIMELINE_STEP) engine.step(timelineBase + time);
	store.set({ timeline: { ...store.get().timeline!, time: target } });
	refresh();
}

/** Moves a playing timeline on by the time since the last frame, and draws it. */
export function advanceTimeline(seconds: number) {
	const { timeline, settings } = store.get();
	if (!timeline?.playing || !engine.isOpen) return;
	const time = Math.min(settings.timelineDuration, timeline.time + seconds);
	const finished = time >= settings.timelineDuration;
	store.set({ timeline: { time, playing: !finished } });
	if (finished) refresh();
	else engine.frame(timelineBase + time);
}

/** Why a bake was refused, in terms of the element the person picked rather than the name it was baked under. */
function bakeRefusal(code: string, message: string, id: string | null): string {
	if (code === 'E-BAKE-NEEDSENGINE') {
		const { project, document } = store.get();
		const where = project && document && isUnder(project.root, document) ? relativeTo(project.root, document) : basename(document ?? '');
		return 'It draws a layer effect (box-shadow, filter, backdrop-filter or mask-image), which Studio and the engine draw differently, so it has to be baked in the Unreal editor: '
			+ (id ? `folio.Bake ${where} #${id} UI/art/${id}.png` : 'Give the element an id, then: folio.Bake ' + where + ' #<id> UI/art/<id>.png');
	}
	return message ? message.replace(/#folio-studio-bake/g, 'The element') : 'The renderer did not say why. Problems may have more.';
}

let answerPending: ((choice: string | null) => void) | null = null;

/**
 * Asks something in the app's own dialog and resolves with the button pressed, or null when it was
 * dismissed. A scripted run has nobody to ask, so it takes the default.
 */
export function ask(title: string, detail: string, buttons: string[], preferred = buttons[buttons.length - 1]): Promise<string | null> {
	if (host.testing) return Promise.resolve(preferred);
	answerDialog(null);
	return new Promise((resolve) => {
		answerPending = resolve;
		store.set({ dialog: { kind: 'notice', title, detail, buttons, default: preferred } });
	});
}

/** Closes whatever dialog is open, answering it if it asked something. */
export function answerDialog(choice: string | null) {
	const pending = answerPending;
	answerPending = null;
	store.set({ dialog: null });
	pending?.(choice);
}

function bakeName(id: string): string {
	return findNode(store.get().tree, id)?.attributes.id || (id === '' ? stem(store.get().document ?? 'baked') : 'baked');
}

/** An element as a person would point at it: its id, or its tag and first class. */
function describeElement(id: string): string {
	const node = findNode(store.get().tree, id);
	if (!node || id === '') return basename(store.get().document ?? 'the document');
	if (node.attributes.id) return '#' + node.attributes.id;
	const firstClass = (node.attributes.class ?? '').split(/\s+/).filter(Boolean)[0];
	return node.tag + (firstClass ? '.' + firstClass : '');
}

/** The documents whose folio-machine names this file, by file name. */
export async function documentsUsingMachine(machine: string): Promise<string[]> {
	const name = basename(machine).toLowerCase();
	const found: string[] = [];
	for (const file of store.get().projectFiles) {
		if (!/\.rml$/i.test(file)) continue;
		const text = models.get(key(file))?.getValue() ?? new TextDecoder().decode((await host.readFile(file)) ?? new Uint8Array());
		for (const attribute of text.matchAll(/\bfolio-machine\s*=\s*["']([^"']*)["']/g)) {
			if (basename(attribute[1]).toLowerCase() === name) {
				found.push(file);
				break;
			}
		}
	}
	return found;
}

export interface SearchOptions {
	caseSensitive: boolean;
	wholeWord: boolean;
	regex: boolean;
}

export interface SearchHit {
	line: number;
	/** 1-based, as the editor counts. */
	column: number;
	length: number;
	text: string;
}

export interface SearchResult {
	files: { file: string; hits: SearchHit[] }[];
	/** Set when the search stopped at the limit rather than at the last file. */
	truncated: boolean;
}

/** The pattern a search runs, or null for a regular expression that does not compile. */
export function searchPattern(query: string, options: SearchOptions): RegExp | null {
	let source = options.regex ? query : query.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
	if (options.wholeWord) source = `\\b(?:${source})\\b`;
	try {
		return new RegExp(source, options.caseSensitive ? 'g' : 'gi');
	} catch {
		return null;
	}
}

/** Searches the project's text files line by line, reading unsaved edits rather than the files on disk. */
export async function searchProject(pattern: RegExp, limit = 2000): Promise<SearchResult> {
	const result: SearchResult = { files: [], truncated: false };
	let count = 0;
	for (const file of store.get().projectFiles) {
		if (!TEXT_EXTENSIONS.has(extension(file))) continue;
		const text = models.get(key(file))?.getValue() ?? new TextDecoder().decode((await host.readFile(file)) ?? new Uint8Array());
		const hits: SearchHit[] = [];
		text.split(/\r?\n/).forEach((line, index) => {
			pattern.lastIndex = 0;
			for (let match = pattern.exec(line); match; match = pattern.exec(line)) {
				// A pattern that can match nothing, such as a*, would otherwise match at the same place forever.
				if (!match[0].length) {
					pattern.lastIndex++;
					continue;
				}
				hits.push({ line: index + 1, column: match.index + 1, length: match[0].length, text: line });
			}
		});
		if (!hits.length) continue;
		result.files.push({ file, hits: hits.slice(0, limit - count) });
		count += hits.length;
		if (count >= limit) {
			result.truncated = true;
			break;
		}
	}
	return result;
}

/** The stylesheets whose @spritesheet takes its image from this file, by file name. */
async function spritesheetsUsing(image: string): Promise<string[]> {
	const name = basename(image).toLowerCase();
	const found: string[] = [];
	for (const file of store.get().projectFiles) {
		if (!/\.(rcss|rml)$/i.test(file)) continue;
		const text = models.get(key(file))?.getValue() ?? new TextDecoder().decode((await host.readFile(file)) ?? new Uint8Array());
		for (const sheet of text.matchAll(/@spritesheet[^{]*\{([^}]*)\}/g)) {
			const src = /\bsrc\s*:\s*([^;]+);/.exec(sheet[1])?.[1].trim() ?? '';
			if (basename(src.replace(/["']/g, '')).toLowerCase() === name) found.push(file);
		}
	}
	return found;
}

/** Shrinks an image the renderer found far larger than the document draws it, in place, after asking. */
export async function resizeImage(entry: Diagnostic) {
	const data = entry.data ?? {};
	const path = resolveSourcePath(String(data.path ?? ''));
	const width = Number(data.suggestedWidth);
	const height = Number(data.suggestedHeight);
	if (!path || !(width > 0) || !(height > 0)) return;

	const sheets = await spritesheetsUsing(path);
	if (sheets.length) {
		await ask(
			basename(path) + ' is a sprite sheet',
			`${sheets.map(basename).join(', ')} cut${sheets.length === 1 ? 's' : ''} sprites from it by pixel position, so a smaller image would put them in the wrong place. Rebuild the sheet with smaller sprites instead.`,
			['OK'],
		);
		return;
	}

	const before = `${data.width}x${data.height}`;
	const choice = await ask(
		`Resize ${basename(path)} to ${width}x${height}?`,
		`It is ${before} and is replaced on disk, which cannot be undone. Keep a copy first if you need the original.`,
		['Cancel', 'Resize'],
		'Resize',
	);
	if (choice !== 'Resize') return;

	const png = await host.readFile(path);
	if (!png) {
		await ask('Nothing was resized', `${path} could not be read.`, ['OK']);
		return;
	}
	const image = await decodePng(png);
	const result = new OffscreenCanvas(width, height);
	result.getContext('2d')!.drawImage(halveTo(image, width, height), 0, 0, width, height);
	const blob = await result.convertToBlob({ type: 'image/png' });
	await host.writeFile(path, new Uint8Array(await blob.arrayBuffer()));
	setStatus(`Resized ${basename(path)} from ${before} to ${width}x${height}`);
}

/** Asks how to bake an element, then bakes it. */
export function askBake(id: string) {
	if (engine.isOpen) store.set({ dialog: { kind: 'bake', id, name: describeElement(id) } });
}

function decodePng(png: Uint8Array): Promise<ImageBitmap> {
	return createImageBitmap(new Blob([png.slice()], { type: 'image/png' }), { colorSpaceConversion: 'none', premultiplyAlpha: 'premultiply' });
}

/**
 * Halves the image until it reaches the size asked for: each halving averages four pixels into one,
 * so every sample drawn counts, which one large step down does not.
 */
function halveTo(image: ImageBitmap, width: number, height: number): CanvasImageSource {
	let source: CanvasImageSource = image;
	let current = { width: image.width, height: image.height };
	while (current.width > width || current.height > height) {
		const next = { width: Math.max(width, Math.round(current.width / 2)), height: Math.max(height, Math.round(current.height / 2)) };
		const canvas = new OffscreenCanvas(next.width, next.height);
		const context = canvas.getContext('2d')!;
		context.imageSmoothingEnabled = true;
		context.imageSmoothingQuality = 'high';
		context.drawImage(source, 0, 0, next.width, next.height);
		source = canvas;
		current = next;
	}
	return source;
}

/**
 * Brings a bake to its size and puts it over its background. The background goes under last, so the
 * averaging is of the element's own edge and not of the edge against a colour.
 */
async function finishBake(png: Uint8Array, factor: number, background: string | null): Promise<Uint8Array> {
	if (factor <= 1 && !background) return png;
	const image = await decodePng(png);
	const width = Math.max(1, Math.round(image.width / factor));
	const height = Math.max(1, Math.round(image.height / factor));
	const source = halveTo(image, width, height);

	const result = new OffscreenCanvas(width, height);
	const context = result.getContext('2d')!;
	if (background) {
		context.fillStyle = background;
		context.fillRect(0, 0, width, height);
	}
	context.drawImage(source, 0, 0);
	const blob = await result.convertToBlob({ type: 'image/png' });
	return new Uint8Array(await blob.arrayBuffer());
}

/** Renders an element to a PNG the game can draw instead, which is how a costly effect becomes a texture. */
export async function bakeElement(id: string, chosen?: string, samples = 1, background: string | null = null) {
	const { project, tree } = store.get();
	if (!project || !engine.isOpen) return;
	const node = findNode(tree, id);
	const name = bakeName(id);

	// Baked before asking where, so an element that cannot be baked says why without a wasted dialog.
	const drawn = engine.bake(id, 0, samples);
	refresh();
	if (!drawn) {
		const reason = engine.diagnostics().filter((entry) => entry.code.startsWith('E-BAKE')).pop();
		await ask('Nothing was baked', bakeRefusal(reason?.code ?? '', reason?.message ?? '', node?.attributes.id ?? null), ['OK']);
		return;
	}
	const data = await finishBake(drawn, samples, background);

	let target = chosen ?? null;
	if (target) {
		await host.writeFile(target, data);
	} else {
		const saved = await host.saveFile('Bake to PNG', join(project.root, 'UI', 'art', name + '.png'), 'png', data);
		if (!saved) return;
		if (saved.error || !saved.path) {
			await ask('The PNG could not be written', saved.error ?? '', ['OK']);
			return;
		}
		target = saved.path;
	}
	const relative = isUnder(project.root, target) ? relativeTo(project.root, target) : target;
	const use = `Draw it with decorator: image(/${relative} fill), and drop what it replaces.`;
	setStatus(`Baked to ${relative}. ${use}`);

	const choice = await ask('Baked ' + basename(target), relative + '. ' + use, ['Open Image', 'Show in Folder', 'OK'], 'OK');
	if (choice === 'Open Image' || choice === 'Show in Folder') {
		const problem = await host.openSaved(target, choice === 'Open Image' ? 'open' : 'reveal');
		if (problem) setStatus('Could not open ' + basename(target) + ': ' + problem);
	}
}

export interface ExportOptions {
	format: 'png' | 'mp4' | 'gif';
	fps: number;
	seconds: number;
	samples: number;
	background: string | null;
}

/** Where a running export has got to, read by its progress dialog. */
export const exportProgress = createStore({ running: false, frame: 0, frames: 0, encoding: false, cancelled: false });

export function askExportAnimation() {
	if (engine.isOpen) store.set({ dialog: { kind: 'export' } });
}

export function cancelExport() {
	if (exportProgress.get().running) exportProgress.set({ cancelled: true });
}

/** The most samples a document this size can be drawn with, held under the renderer's pixel limit. */
export function maxExportSamples(): number {
	const { width, height } = store.get();
	return Math.max(1, Math.floor(Math.sqrt(MAX_RENDER_PIXELS / (width * height))));
}

/**
 * Draws the document from its first frame on the timeline's clock and writes each frame: as numbered
 * PNGs into a folder, or through ffmpeg into a video or GIF. `target` skips asking where.
 */
export async function exportAnimation(options: ExportOptions, target?: string) {
	const { project, document } = store.get();
	if (!project || !document || !engine.isOpen || exportProgress.get().running) return;
	const name = stem(document);
	const video = options.format !== 'png';

	if (!target) {
		const picked = video
			? await host.pickSavePath('Export Animation', join(project.root, 'Saved', 'Folio', name + '.' + options.format), options.format)
			: await host.pickFolder('Export frames into', join(project.root, 'Saved', 'Folio', name));
		if (!picked) return;
		target = picked;
	}
	const folder = video ? await host.framesFolder() : target;
	const frameName = (index: number) => video ? `frame_${String(index).padStart(5, '0')}.png` : `${name}_${String(index).padStart(4, '0')}.png`;
	if (!video && await host.exists(join(folder, frameName(0)))) {
		if (await ask('Frames exist already', `${frameName(0)} and the frames after it in ${basename(folder)}/ will be replaced.`, ['Cancel', 'Replace']) !== 'Replace') return;
	}

	const frames = Math.max(1, Math.round(options.seconds * options.fps));
	// A video has no alpha, and transparent pixels would come out as whatever colour they carry.
	const background = options.background ?? (video ? '#000000' : null);
	const hadTimeline = store.get().timeline !== null;
	exportProgress.set({ running: true, frame: 0, frames, encoding: false, cancelled: false });
	store.set({ dialog: { kind: 'exporting' }, timeline: { time: 0, playing: false } });
	engine.setRenderScale(Math.min(options.samples, maxExportSamples()));
	reopen();

	let error = '';
	let time = 0;
	for (let frame = 0; frame < frames && !exportProgress.get().cancelled; frame++) {
		const next = frame / options.fps;
		for (let step = time + TIMELINE_STEP; step < next; step += TIMELINE_STEP) engine.step(timelineBase + step);
		time = next;
		store.set({ timeline: { time, playing: false } });
		engine.frame(timelineBase + time);
		const shot = engine.screenshot();
		if (!shot) {
			error = 'The renderer did not give back frame ' + frame + '. Problems may say why.';
			break;
		}
		await host.writeFile(join(folder, frameName(frame)), await finishBake(shot, options.samples, background));
		exportProgress.set({ frame: frame + 1 });
	}

	const cancelled = exportProgress.get().cancelled;
	if (video && !error && !cancelled) {
		exportProgress.set({ encoding: true });
		error = await host.encodeFrames(folder, options.fps, target, options.format as 'mp4' | 'gif');
	}
	exportProgress.set({ running: false });
	engine.setRenderScale(store.get().renderScale);
	store.set({ dialog: null, timeline: hadTimeline ? { time: 0, playing: false } : null });
	reopen();

	const where = isUnder(project.root, target) ? relativeTo(project.root, target) : target;
	if (cancelled) return setStatus('Export cancelled');
	if (error) return void await ask('The animation was not exported', error, ['OK']);
	const summary = video ? `Exported ${frames} frames to ${where}` : `Exported ${frames} frames into ${where}/`;
	setStatus(summary);
	const choice = await ask(summary, `${options.seconds} s at ${options.fps} fps, ${store.get().width} × ${store.get().height}.`, video ? ['Open', 'Show in Folder', 'OK'] : ['Show in Folder', 'OK'], 'OK');
	if (choice === 'Open' || (choice === 'Show in Folder' && video)) host.openSaved(target, choice === 'Open' ? 'open' : 'reveal');
	else if (choice === 'Show in Folder') host.reveal(join(target, frameName(0)));
}

/** The documents directly in a folder, not in the folders under it. */
export function documentsIn(directory: string): string[] {
	return store.get().projectFiles.filter((file) => extension(file) === '.rml' && key(dirname(file)) === key(directory));
}

/** Asks how to bake every document in a folder, then bakes them. */
export function askBakeFolder(directory: string) {
	const { project } = store.get();
	const where = project && isUnder(project.root, directory) ? relativeTo(project.root, directory) : basename(directory);
	store.set({ dialog: { kind: 'bake', id: '', name: 'every document in ' + where + '/', folder: directory } });
}

/** Bakes each document in a folder whole, at its own size, to a PNG of the same name in `into`. */
export async function bakeFolder(directory: string, into: string, samples = 1, background: string | null = null) {
	const { project, document: previous } = store.get();
	if (!project) return;
	const documents = documentsIn(directory);
	const targets = new Map(documents.map((file) => [file, join(into, stem(file) + '.png')]));

	const existing = new Set<string>();
	for (const [file, target] of targets) if (await host.exists(target)) existing.add(file);
	let skipped = 0;
	if (existing.size) {
		const names = [...existing].map((file) => basename(targets.get(file)!));
		const title = (existing.size === 1 ? names[0] + ' exists' : existing.size + ' images exist') + ' already';
		const choice = await ask(title, names.join(', '), ['Cancel', 'Skip Existing', 'Replace All']);
		if (choice === 'Skip Existing') skipped = existing.size;
		else if (choice !== 'Replace All') return;
	}

	const baked: string[] = [];
	const refused: string[] = [];
	for (const file of documents) {
		if (skipped && existing.has(file)) continue;
		setStatus(`Baking ${basename(file)}…`);
		await openDocument(file);
		const drawn = engine.isOpen ? engine.bake('', 0, samples) : null;
		if (!drawn) {
			const reason = engine.isOpen ? engine.diagnostics().filter((entry) => entry.code.startsWith('E-BAKE')).pop() : null;
			refused.push(basename(file) + ': ' + (reason ? bakeRefusal(reason.code, reason.message, null) : 'it did not open. Problems may say why.'));
			continue;
		}
		await host.writeFile(targets.get(file)!, await finishBake(drawn, samples, background));
		baked.push(basename(targets.get(file)!));
	}
	if (previous) await openDocument(previous);

	const where = isUnder(project.root, into) ? relativeTo(project.root, into) : into;
	const summary = `Baked ${baked.length} of ${documents.length} into ${where}/` + (skipped ? `, skipped ${skipped} that existed.` : '.');
	setStatus(summary);
	const detail = [baked.join(', '), ...refused.map((line) => 'Not baked: ' + line)].filter(Boolean).join('\n\n');
	const choice = await ask(summary, detail, ['Show in Folder', 'OK'], 'OK');
	if (choice === 'Show in Folder') host.reveal(into);
}

export function setEditing(editing: string | null) {
	if (store.get().editing !== editing) store.set({ editing });
}

/** Whether a document is one Folio ships, shown as a preview rather than the project's own. */
export function isLibraryDocument(path: string | null): boolean {
	const { project, libraryFiles } = store.get();
	return !!project && !!path && libraryFiles.includes(path) && !isUnder(project.root + '/UI', path);
}

export function setMode(mode: 'edit' | 'play') {
	const played = store.get().mode === 'play' && mode === 'edit';
	store.set({ mode, hover: null });
	// Playing moves things the source knows nothing about, so editing starts again from the source.
	if (played) reopen();
	pushMenuState();
}

export function setPlayer(changes: Partial<PlayerSettings>) {
	store.set({ player: { ...store.get().player, ...changes } });
	reopen();
}

export function setContrast(contrast: number) {
	store.set({ contrast });
	reopen();
}

/** Seconds of the document drawn from its first frame when checking for flashing. */
const FLASH_SECONDS = 3;

/** Plays the document from its first frame and reports flashing over the WCAG limit of three a second. */
export function checkFlashing() {
	const { document } = store.get();
	if (!document || !engine.isOpen) return;
	reopen();
	const result = engine.checkFlashing(Math.round(FLASH_SECONDS * 60));
	reopen();
	if (!result) return setStatus('The flashing check could not run. Problems has the reason.');
	store.set({ flash: { document, result } });
	setStatus(result.severity === 'warning' ? result.message : `No flashing over the limit in the first ${FLASH_SECONDS} seconds`);
}

/** Every theme a stylesheet the project or Folio ships declares with @media (theme: name). */
export async function discoverThemes(): Promise<string[]> {
	const { project, projectFiles, libraryFiles } = store.get();
	if (!project) return [];
	const shipped = (await host.listTree(join(project.folioRoot, 'rcss', 'themes'))).map((file: TreeFile) => join(project.folioRoot, 'rcss', 'themes', file.path));
	const themes = new Set<string>();
	for (const file of [...projectFiles, ...libraryFiles, ...shipped]) {
		if (extension(file) !== '.rcss') continue;
		const data = await host.readFile(file);
		if (!data) continue;
		for (const match of new TextDecoder().decode(data).matchAll(/@media\s*\(\s*theme\s*:\s*([\w-]+)\s*\)/g)) themes.add(match[1]);
	}
	// Reduced motion has its own switch, which is what turns this theme on.
	themes.delete('reduced-motion');
	return [...themes].sort();
}

export function setCulture(culture: string) {
	store.set({ culture });
	reopen();
}

export function findNode(tree: TreeNode | null, id: string | null): TreeNode | null {
	if (!tree || id === null) return null;
	let node: TreeNode | undefined = tree;
	if (id === '') return node;
	for (const segment of id.split('/')) {
		node = node.children[Number(segment)];
		if (!node) return null;
	}
	return node;
}

// Buffers. A file open in the editor is a Monaco model, and the model, not the disk, is what the
// renderer draws: typing previews live, and saving is what the game's hot reload sees.

function recomputeDirty(path: string, model: monaco.editor.ITextModel) {
	const isDirty = model.getAlternativeVersionId() !== savedVersions.get(key(path));
	const { dirty } = store.get();
	if (isDirty === !!dirty[path]) return;
	const next = { ...dirty };
	if (isDirty) next[path] = true;
	else delete next[path];
	store.set({ dirty: next });
}

function schedulePush(path: string) {
	pendingPush.add(path);
	if (pushTimer !== null) window.clearTimeout(pushTimer);
	pushTimer = window.setTimeout(flushPush, 120);
}

/** Sends edited buffers to the renderer and reloads as little as they require. */
export function flushPush() {
	if (pushTimer !== null) window.clearTimeout(pushTimer);
	pushTimer = null;
	if (!pendingPush.size || !engine.ready) return;

	const changed: string[] = [];
	for (const path of pendingPush) {
		const model = models.get(key(path));
		if (!model) continue;
		for (const wasmPath of toWasm(path)) {
			engine.writeFile(wasmPath, model.getValue());
			changed.push(wasmPath);
		}
	}
	pendingPush.clear();

	if (!changed.length) return;
	if (engine.isOpen && changed.some((path) => /\/mock\/[^/]+\.json$/i.test(path))) {
		// Mock data is read when a document opens, and only the first model's file is watched for after.
		reopen();
	} else if (engine.isOpen) {
		engine.filesChanged(changed);
		refresh();
	} else {
		// A document that failed to load has nothing to reload into, so an edit is a fresh attempt.
		reopen();
	}
}

/** Draws a file as if it held other text, without touching its buffer. Null puts back what the buffer holds. */
export function previewText(path: string, text: string | null) {
	const shown = text ?? models.get(key(path))?.getValue();
	const paths = toWasm(path);
	if (shown === undefined || !paths.length || !engine.isOpen) return;
	for (const wasmPath of paths) engine.writeFile(wasmPath, shown);
	engine.filesChanged(paths);
}

export async function getModel(path: string): Promise<monaco.editor.ITextModel | null> {
	const existing = models.get(key(path));
	if (existing) return existing;

	const data: Uint8Array | null = await host.readFile(path);
	if (!data) return null;
	const raced = models.get(key(path));
	if (raced) return raced;

	const model = monaco.editor.createModel(new TextDecoder().decode(data), languageFor(path), monaco.Uri.file(path));
	models.set(key(path), model);
	savedVersions.set(key(path), model.getAlternativeVersionId());
	model.onDidChangeContent(() => {
		recomputeDirty(path, model);
		schedulePush(path);
	});
	return model;
}

/** The host directory the open document's root-relative paths, and so its UI/mock and UI/schema, sit under. */
export function documentRootPath(): string | null {
	return documentRoot()?.host ?? null;
}

/**
 * Replaces a text file's contents, creating it if need be.
 *
 * Through the buffer when there is one, so the change can be undone and is saved with everything else.
 * A file that does not exist yet is written straight away, since there is nothing to be unsaved against.
 */
export async function writeText(path: string, text: string) {
	let model = await getModel(path);
	if (!model) {
		await host.writeFile(path, text);
		model = await getModel(path);
		if (model) schedulePush(path);
		return;
	}
	if (model.getValue() === text) return;
	model.pushStackElement();
	model.pushEditOperations(null, [{ range: model.getFullModelRange(), text }], () => null);
	model.pushStackElement();
}

/**
 * Replaces a file's text with an edited copy, as one edit covering only what changed, so undo, the
 * cursor in Code and the dirty mark behave as they do for typing. What the graph and Timeline write through.
 */
export async function replaceText(path: string, next: string) {
	const model = await getModel(path);
	if (!model) return;
	const current = model.getValue();
	if (current === next) return;
	let start = 0;
	while (start < current.length && start < next.length && current[start] === next[start]) start += 1;
	let end = 0;
	while (end < current.length - start && end < next.length - start && current[current.length - 1 - end] === next[next.length - 1 - end]) end += 1;
	const from = model.getPositionAt(start);
	const to = model.getPositionAt(current.length - end);
	model.pushStackElement();
	model.pushEditOperations(null, [{ range: new monaco.Range(from.lineNumber, from.column, to.lineNumber, to.column), text: next.slice(start, next.length - end) }], () => null);
	model.pushStackElement();
}

export function peekModel(path: string): monaco.editor.ITextModel | null {
	return models.get(key(path)) ?? null;
}

export async function openFile(path: string, line = 0, column = 1) {
	const kind = extension(path);
	if (TEXT_EXTENSIONS.has(kind)) {
		if (!(await getModel(path))) return;
	} else if (!IMAGE_EXTENSIONS.has(kind) && !FONT_EXTENSIONS.has(kind)) {
		setStatus('No preview for ' + kind + ' files');
		return;
	}

	const { openFiles } = store.get();
	store.set({
		openFiles: openFiles.includes(path) ? openFiles : [...openFiles, path],
		activeFile: path,
		reveal: line > 0 ? { path, line, column, nonce: ++revealNonce } : store.get().reveal,
	});
}

/** Brings an open file to the front. A document comes to the front of the canvas as well. */
export function activateFile(path: string) {
	if (extension(path) === '.rml' && path !== store.get().document) openDocument(path);
	else store.set({ activeFile: path });
}

/**
 * Closes tabs. Unsaved edits stay in their buffers, so Save All still writes them.
 *
 * Closing the document on the canvas puts the nearest document still open there instead.
 */
export function closeFiles(paths: string[]) {
	const { openFiles, activeFile, document } = store.get();
	const closing = new Set(paths);
	const next = openFiles.filter((file) => !closing.has(file));
	if (next.length === openFiles.length) return;

	/** The tab that takes over from a closed one: the nearest survivor before it, or else after it. */
	const neighbour = (path: string, wanted: (file: string) => boolean) => {
		const index = openFiles.indexOf(path);
		return [...openFiles.slice(0, index).reverse(), ...openFiles.slice(index + 1)].find((file) => !closing.has(file) && wanted(file)) ?? null;
	};

	store.set({ openFiles: next, activeFile: activeFile && closing.has(activeFile) ? neighbour(activeFile, () => true) : activeFile });
	if (!document || !closing.has(document)) return;

	const successor = neighbour(document, (file) => extension(file) === '.rml');
	if (successor) {
		openDocument(successor);
		return;
	}
	++opening;
	engine.close();
	store.set({ document: null, documentOpen: false, tree: null, selection: null, hover: null, inspection: null, diagnostics: [] });
}

/** Moves a file to the trash, and closes whatever was showing it. */
export async function deleteFile(path: string, detail = 'It is moved to the trash.'): Promise<boolean> {
	const { project } = store.get();
	if (!project) return false;
	if (await ask('Delete ' + basename(path) + '?', detail, ['Cancel', 'Delete'], 'Delete') !== 'Delete') return false;
	if (!(await host.trash(path))) return false;

	forgetFile(path);
	for (const wasmPath of toWasm(path)) engine.removeFile(wasmPath);
	store.set({ projectFiles: await listProjectFiles(project) });
	setStatus('Moved ' + basename(path) + ' to the trash');
	return true;
}

/** A file's text as it stands: its buffer when it has one, else what is on disk. */
async function currentText(path: string): Promise<string | null> {
	const buffer = models.get(key(path));
	if (buffer) return buffer.getValue();
	const data: Uint8Array | null = await host.readFile(path);
	return data && new TextDecoder().decode(data);
}

/**
 * Edits text files across the project. One with no unsaved changes is written straight away, unformatted.
 * One with them keeps the edit in its buffer, and is returned for the caller to mention.
 */
export async function editFiles(changes: Map<string, TextEdit[]>): Promise<string[]> {
	const unsaved: string[] = [];
	for (const [path, edits] of changes) {
		const wasDirty = !!store.get().dirty[path];
		const model = await getModel(path);
		if (!model || !edits.length) continue;
		await replaceText(path, applyEdits(model.getValue(), edits));
		if (wasDirty) {
			unsaved.push(path);
			continue;
		}
		await host.writeFile(path, model.getValue());
		savedVersions.set(key(path), model.getAlternativeVersionId());
		recomputeDirty(path, model);
	}
	return unsaved;
}

/** Renames or moves a file, and rewrites every path in the project that names it. */
export async function renameFile(path: string, target: string): Promise<boolean> {
	const { project, projectFiles } = store.get();
	if (!project || path === target) return false;
	const fail = async (detail: string) => {
		await ask('Nothing was renamed', detail, ['OK']);
		return false;
	};
	if (target.split('/').some((part) => part === '..' || part === '.' || part === '') || /[<>:"|?*\\(),;=]/.test(relativeTo(project.root, target))) return fail('A path in a document cannot hold any of < > : " | ? * \\ ( ) , ; =');
	if (extension(target) !== extension(path)) return fail(`The name must end in ${extension(path)}.`);
	if (!isUnder(join(project.root, 'UI'), target) && isUnder(join(project.root, 'UI'), path)) return fail('The file must stay under UI/.');
	const sidecar = sidecarOf(path);
	const movedSidecar = sidecarOf(target);
	if (!!sidecar !== !!movedSidecar) return fail('A name ends in .msdf.png only for a baked vector atlas, and one must keep that ending.');

	const moves = [{ from: path, to: target }];
	const known = new Set(projectFiles.map(key));
	const changes = new Map<string, TextEdit[]>();
	for (const file of projectFiles) {
		if (!namesFiles(file)) continue;
		const text = await currentText(file);
		const edits = text === null ? [] : followMoves(text, file, project.root, moves, (other) => known.has(key(other)));
		if (edits.length) changes.set(file, edits);
	}

	if (sidecar && movedSidecar && (await host.exists(sidecar))) {
		const error = await host.rename(sidecar, movedSidecar);
		if (error) return fail(error);
	}
	const error = await host.rename(path, target);
	if (error) {
		if (sidecar && movedSidecar && (await host.exists(movedSidecar))) await host.rename(movedSidecar, sidecar);
		return fail(error);
	}

	// Unsaved edits move with the file, still unsaved.
	const edited = store.get().dirty[path] ? models.get(key(path))?.getValue() : undefined;
	const { openFiles, activeFile, document } = store.get();
	const follow = (file: string) => (file === path ? target : file);
	const caseOnly = key(path) === key(target);
	if (caseOnly) dropBuffer(path);
	await onFilesChanged([target, ...(movedSidecar ? [movedSidecar] : [])]);
	if (TEXT_EXTENSIONS.has(extension(target))) {
		await getModel(target);
		if (edited !== undefined) await replaceText(target, edited);
	}
	store.set({ projectFiles: await listProjectFiles(project), openFiles: openFiles.map(follow), activeFile: activeFile && follow(activeFile) });
	const own = changes.get(path);
	if (own) {
		changes.delete(path);
		changes.set(target, own);
	}
	const unsaved = await editFiles(changes);
	flushPush();
	if (document === path) await openDocument(target);
	if (!caseOnly) dropBuffer(path);
	for (const old of [path, ...(sidecar ? [sidecar] : [])]) for (const wasmPath of toWasm(old)) engine.removeFile(wasmPath);

	const count = changes.size;
	setStatus(`Renamed to ${relativeTo(project.root, target)}` + (count ? `, and updated ${count} file${count === 1 ? '' : 's'} that name${count === 1 ? 's' : ''} it` : '')
		+ (unsaved.length ? `. Save ${unsaved.map(basename).join(', ')} to keep the update` : ''));
	return true;
}

/** Closes a file that no longer exists and drops everything kept for it. */
function forgetFile(path: string) {
	closeFiles([path]);
	dropBuffer(path);
}

function dropBuffer(path: string) {
	models.get(key(path))?.dispose();
	models.delete(key(path));
	savedVersions.delete(key(path));
	pendingPush.delete(path);
	const dirty = { ...store.get().dirty };
	delete dirty[path];
	store.set({ dirty });
}

export async function save(path: string) {
	const model = models.get(key(path));
	if (!model) return;
	const { project, settings } = store.get();
	const shipped = !!project && project.folioRoot !== project.root && isUnder(project.folioRoot, path);
	if (settings.formatOnSave && !shipped) formatModel(model);
	await host.writeFile(path, model.getValue());
	savedVersions.set(key(path), model.getAlternativeVersionId());
	recomputeDirty(path, model);
}

/**
 * Puts files back as they are on disk, after asking. Done as an edit, so Undo brings the changes back.
 */
export async function revertFiles(paths: string[]) {
	const unsaved = paths.filter((path) => store.get().dirty[path]);
	if (!unsaved.length) return;
	const names = unsaved.length === 1 ? basename(unsaved[0]) : unsaved.length + ' files';
	if (await ask('Revert ' + names + '?', 'Unsaved changes are replaced with what is on disk. Undo brings them back.', ['Cancel', 'Revert'], 'Revert') !== 'Revert') return;

	for (const path of unsaved) {
		const model = models.get(key(path));
		const data: Uint8Array | null = await host.readFile(path);
		if (!model || !data) continue;
		model.pushStackElement();
		model.pushEditOperations(null, [{ range: model.getFullModelRange(), text: new TextDecoder().decode(data) }], () => null);
		model.pushStackElement();
		savedVersions.set(key(path), model.getAlternativeVersionId());
		recomputeDirty(path, model);
	}
	setStatus('Reverted ' + names);
}

export function revertAll() {
	return revertFiles(Object.keys(store.get().dirty));
}

/** Loads Studio again with the same project and tabs, which is the only way back from a renderer crash. */
export async function restart() {
	await saveAll();
	location.reload();
}

export async function saveAll() {
	for (const path of Object.keys(store.get().dirty)) await save(path);
}

/** Asks what to do with unsaved changes before Studio goes away. False when the person backs out. */
async function settleUnsaved(): Promise<boolean> {
	const unsaved = Object.keys(store.get().dirty);
	if (!unsaved.length) return true;
	const names = unsaved.length === 1 ? basename(unsaved[0]) : unsaved.length + ' files';
	const answer = await ask('Save changes to ' + names + '?', 'They are lost if you exit without saving.', ['Cancel', "Don't Save", 'Save'], 'Save');
	if (answer === 'Save') {
		await saveAll();
		return Object.keys(store.get().dirty).length === 0;
	}
	return answer === "Don't Save";
}

/** Builds Studio from its checkout in the Terminal panel, which starts it again when the build succeeds. */
export async function rebuildAndRestart() {
	if (store.get().terminalBuild !== null) return setStatus('A build is already running');
	if (!(await settleUnsaved())) return;
	showPanel('terminal');
	store.set({ terminalBuild: 'studio' });
}

/** Closes Studio, asking first when there are unsaved changes. */
export async function quit() {
	if (!(await settleUnsaved())) return;
	host.quit(0);
}

/** Opens a file the renderer named, at a line, such as the rule a property came from. */
export function revealSource(reported: string, line: number) {
	const path = resolveSourcePath(reported);
	if (path) openFile(path, Math.max(1, line));
}

function scheduleRelist() {
	if (relistTimer !== null) window.clearTimeout(relistTimer);
	relistTimer = window.setTimeout(async () => {
		relistTimer = null;
		const { project } = store.get();
		if (project) store.set({ projectFiles: await listProjectFiles(project) });
	}, 400);
}

async function onFilesChanged(paths: string[]) {
	const changedWasm: string[] = [];
	let relist = false;

	for (const path of paths) {
		const wasmPaths = toWasm(path);
		if (!wasmPaths.length) continue;

		const data: Uint8Array | null = await host.readFile(path);
		const model = models.get(key(path));

		if (!data) {
			// Deleted, or a directory. Either way the listing is what changed.
			if (!(await host.exists(path))) {
				for (const wasmPath of wasmPaths) engine.removeFile(wasmPath);
				// What was open from it closes, except a file with edits, which Save can put back.
				const gone = store.get().openFiles.filter((file) => isUnder(path, file));
				const edited = gone.filter((file) => store.get().dirty[file]);
				for (const file of gone) if (!edited.includes(file)) forgetFile(file);
				if (edited.length) setStatus(edited.map(basename).join(', ') + ' deleted on disk; Save writes your edits back');
			}
			relist = true;
			continue;
		}

		if (!store.get().projectFiles.some((file) => key(file) === key(path))) relist = true;

		if (model) {
			const text = new TextDecoder().decode(data);
			if (text === model.getValue()) continue;
			if (store.get().dirty[path]) {
				setStatus(basename(path) + ' changed on disk; keeping your unsaved edits');
				continue;
			}
			// The model's own listener pushes this to the renderer.
			model.setValue(text);
			savedVersions.set(key(path), model.getAlternativeVersionId());
			recomputeDirty(path, model);
			continue;
		}

		for (const wasmPath of wasmPaths) {
			engine.writeFile(wasmPath, data);
			changedWasm.push(wasmPath);
		}
	}

	if (relist) scheduleRelist();
	if (changedWasm.length && engine.isOpen) {
		engine.filesChanged(changedWasm);
		refresh();
	}
}

const BLANK_DOCUMENT = `<rml>
<head>
	<title>TITLE</title>
	<link type="text/template" href="/folio/lib/lib.rml"/>
	<style>
		body { width: 100%; height: 100%; nav: auto; }
	</style>
</head>

<body>
</body>
</rml>
`;

/** Creates an empty document or stylesheet in a directory of the project, and opens it. */
export async function createFile(directory: string, name: string, kind: '.rml' | '.rcss' | '.fsm' | '.ramp'): Promise<string | null> {
	const { project } = store.get();
	const bare = name.trim().replace(/\.(rml|rcss|fsm|ramp)$/i, '');
	if (!project || !bare) return null;

	const target = join(directory, bare + kind);
	if (await host.exists(target)) {
		setStatus(basename(target) + ' already exists');
		return null;
	}
	await host.writeFile(target, kind === '.rml' ? BLANK_DOCUMENT.replace('TITLE', basename(bare)) : kind === '.fsm' ? blankMachine() : kind === '.ramp' ? formatRampFile(defaultStops()) : '');

	// The watcher would deliver this too, but not before the file is opened below.
	await onFilesChanged([target]);
	store.set({ projectFiles: await listProjectFiles(project) });
	if (kind === '.rml') await openDocument(target);
	else await openFile(target);
	return target;
}

/**
 * Copies a library document into the project, with any mock data it previews against.
 * It goes to UI/screens unless a directory is given.
 */
export async function copyLibraryDocument(source: string, name: string, directory: string | null = null): Promise<string | null> {
	const { project } = store.get();
	if (!project) return null;

	const target = join(directory ?? join(project.root, 'UI', 'screens'), name.trim().replace(/\.rml$/i, '') + '.rml');
	if (await host.exists(target)) {
		setStatus(basename(target) + ' already exists');
		return null;
	}

	const data: Uint8Array | null = await host.readFile(source);
	if (!data) return null;
	const text = new TextDecoder().decode(data);
	await host.writeFile(target, text);

	for (const match of text.matchAll(/data-model\s*=\s*"([^"]+)"/g)) {
		const mock = join(project.folioRoot, 'UI', 'mock', match[1] + '.json');
		const mockTarget = join(project.root, 'UI', 'mock', match[1] + '.json');
		const mockData: Uint8Array | null = await host.readFile(mock);
		if (mockData && !(await host.exists(mockTarget))) await host.writeFile(mockTarget, mockData);
	}

	// The watcher would deliver these too, but not before the document is opened below.
	await onFilesChanged([target, ...[...text.matchAll(/data-model\s*=\s*"([^"]+)"/g)].map((match) => join(project.root, 'UI', 'mock', match[1] + '.json'))]);
	store.set({ projectFiles: await listProjectFiles(project) });
	await openDocument(target);
	return target;
}

export { dirname };
