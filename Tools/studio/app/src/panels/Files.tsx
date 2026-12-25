import { useEffect, useMemo, useRef, useState } from 'react';
import { popup } from '../commands';
import { showPanel } from '../dock';
import { host } from '../host';
import { basename, dirname, extension, join, relativeTo, stem } from '../paths';
import { askBake, askBakeFolder, copyLibraryDocument, documentsIn, createFile, deleteFile, openDocument, openFile, renameFile, store } from '../session';
import { isPackFile, openFolder, openPack } from '../sprites/session';
import { matches, SearchField } from './groups';

/** A file about to be made, waiting for its name. */
interface Creating {
	directory: string;
	kind: '.rml' | '.rcss' | '.fsm' | '.ramp';
	/** The recipe it is copied from, for a document that does not start empty. */
	recipe: string | null;
}

/** The context menu of a folder: what can be made in it. */
async function folderMenu(directory: string, begin: (creating: Creating) => void) {
	const recipes = store.get().libraryFiles.filter((file) => file.includes('/rcss/recipes/') && extension(file) === '.rml');
	const chosen = await popup([
		{ id: 'document', label: 'New Document…' },
		{ label: 'New Document from Recipe', enabled: recipes.length > 0, submenu: recipes.map((file) => ({ id: 'recipe:' + file, label: stem(file) })) },
		{ id: 'stylesheet', label: 'New Stylesheet…' },
		{ id: 'machine', label: 'New State Machine…' },
		{ id: 'ramp', label: 'New Colour Ramp…' },
		{ separator: true },
		{ id: 'bake', label: 'Bake Documents to PNG…', enabled: documentsIn(directory).length > 0 },
		{ id: 'sprites', label: 'Pack PNGs as Sprites…', enabled: store.get().projectFiles.some((file) => extension(file) === '.png' && dirname(file).toLowerCase() === directory.toLowerCase()) },
		{ separator: true },
		{ id: 'reveal', label: 'Show in the File Manager' },
		{ id: 'path', label: 'Copy Path' },
	]);
	if (chosen === 'document') begin({ directory, kind: '.rml', recipe: null });
	else if (chosen === 'stylesheet') begin({ directory, kind: '.rcss', recipe: null });
	else if (chosen === 'machine') begin({ directory, kind: '.fsm', recipe: null });
	else if (chosen === 'ramp') begin({ directory: join(store.get().project!.root, 'UI/ramps'), kind: '.ramp', recipe: null });
	else if (chosen?.startsWith('recipe:')) begin({ directory, kind: '.rml', recipe: chosen.slice('recipe:'.length) });
	else if (chosen === 'bake') askBakeFolder(directory);
	else if (chosen === 'sprites') openFolder(directory);
	else if (chosen === 'reveal') host.reveal(directory);
	else if (chosen === 'path') navigator.clipboard.writeText(directory);
}

function NameForm({ creating, done }: { creating: Creating; done: () => void }) {
	const root = store.get().project!.root;
	const suggestion = creating.recipe ? stem(creating.recipe) : creating.kind === '.rml' ? 'screen' : creating.kind === '.fsm' ? 'machine' : creating.kind === '.ramp' ? 'ramp' : 'styles';
	const [name, setName] = useState('');

	return (
		<form
			className="library-use"
			onSubmit={async (event) => {
				event.preventDefault();
				const chosen = name.trim() || suggestion;
				const created = creating.recipe
					? await copyLibraryDocument(creating.recipe, chosen, creating.directory)
					: await createFile(creating.directory, chosen, creating.kind);
				if (!created) return;
				showPanel(creating.kind === '.rml' ? 'canvas' : creating.kind === '.fsm' ? 'machine' : 'code');
				done();
			}}
		>
			<span className="dim">
				New {creating.recipe ? stem(creating.recipe) + ' document' : creating.kind === '.rml' ? 'document' : creating.kind === '.fsm' ? 'state machine' : creating.kind === '.ramp' ? 'colour ramp' : 'stylesheet'} in <b>{relativeTo(root, creating.directory)}/</b>
			</span>
			<div className="row">
				<input
					autoFocus
					value={name}
					placeholder={suggestion + creating.kind}
					spellCheck={false}
					onChange={(event) => setName(event.target.value)}
					onKeyDown={(event) => { if (event.key === 'Escape') done(); }}
				/>
				<button className="button primary" type="submit">Create</button>
			</div>
		</form>
	);
}

/** Edits a file's path in the project, starting with its name selected. */
function RenameForm({ file, done }: { file: string; done: () => void }) {
	const root = store.get().project!.root;
	const [path, setPath] = useState(relativeTo(root, file));
	const input = useRef<HTMLInputElement>(null);
	useEffect(() => {
		const start = path.length - basename(path).length;
		input.current!.focus();
		input.current!.setSelectionRange(start, start + stem(path).length);
	}, []);

	return (
		<form
			className="library-use"
			onSubmit={async (event) => {
				event.preventDefault();
				const target = join(root, path.trim().replace(/\\/g, '/'));
				if (target === file || (await renameFile(file, target))) done();
			}}
		>
			<span className="dim">Rename or move <b>{basename(file)}</b></span>
			<div className="row">
				<input
					ref={input}
					value={path}
					spellCheck={false}
					onChange={(event) => setPath(event.target.value)}
					onKeyDown={(event) => { if (event.key === 'Escape') done(); }}
				/>
				<button className="button primary" type="submit">Rename</button>
			</div>
			<span className="dim">Paths in the project's UI files are updated.{extension(file) === '.rml' && ' Unreal assets and C++ that open this document are not.'}</span>
		</form>
	);
}

interface Folder {
	name: string;
	path: string;
	folders: Map<string, Folder>;
	files: string[];
}

function buildTree(root: string, files: string[]): Folder {
	const top: Folder = { name: '', path: '', folders: new Map(), files: [] };
	for (const file of files) {
		const parts = relativeTo(root, file).split('/');
		let folder = top;
		for (const part of parts.slice(0, -1)) {
			if (!folder.folders.has(part)) folder.folders.set(part, { name: part, path: folder.path + '/' + part, folders: new Map(), files: [] });
			folder = folder.folders.get(part)!;
		}
		folder.files.push(file);
	}
	return top;
}

interface RowProps {
	folder: Folder;
	depth: number;
	collapsed: Set<string>;
	toggle: (path: string) => void;
	begin: (creating: Creating) => void;
	rename: (file: string) => void;
}

function FolderRows({ folder, depth, collapsed, toggle, begin, rename }: RowProps) {
	const root = store.use((state) => state.project?.root ?? '');
	const documentPath = store.use((state) => state.document);
	const activeFile = store.use((state) => state.activeFile);
	const dirty = store.use((state) => state.dirty);

	return (
		<>
			{[...folder.folders.values()].map((child) => (
				<div key={child.path}>
					<div
						className="tree-row folder"
						style={{ paddingLeft: 6 + depth * 12 }}
						onClick={() => toggle(child.path)}
						onContextMenu={(event) => {
							event.preventDefault();
							event.stopPropagation();
							folderMenu(root + child.path, begin);
						}}
					>
						<span className="twisty">{collapsed.has(child.path) ? '▸' : '▾'}</span>
						{child.name}
					</div>
					{!collapsed.has(child.path) && <FolderRows folder={child} depth={depth + 1} collapsed={collapsed} toggle={toggle} begin={begin} rename={rename} />}
				</div>
			))}
			{folder.files.map((file) => {
				const isDocument = extension(file) === '.rml';
				const isPack = isPackFile(file);
				return (
					<div
						key={file}
						className={'tree-row file' + (file === documentPath ? ' selected' : '') + (file === activeFile ? ' active' : '') + (isDocument ? ' document' : '')}
						style={{ paddingLeft: 6 + depth * 12 + 14 }}
						title={isDocument ? 'Show on the canvas' : isPack ? 'Open in Sprites' : 'Open'}
						onClick={() => {
							if (isDocument) {
								openDocument(file);
							} else if (isPack) {
								openPack(file);
							} else {
								openFile(file);
								showPanel(extension(file) === '.fsm' ? 'machine' : 'code');
							}
						}}
						onContextMenu={async (event) => {
							event.preventDefault();
							event.stopPropagation();
							const chosen = await popup([
								{ id: 'canvas', label: 'Show on the Canvas', enabled: isDocument },
								{ id: 'code', label: 'Open in Code' },
								...(isPack ? [{ id: 'sprites', label: 'Open in Sprites' }] : []),
								{ id: 'bake', label: 'Bake to PNG…', enabled: isDocument },
								{ separator: true },
								{ id: 'reveal', label: 'Show in the File Manager' },
								{ id: 'path', label: 'Copy Path' },
								{ separator: true },
								{ id: 'rename', label: 'Rename or Move…' },
								{ id: 'delete', label: 'Delete' },
							]);
							if (chosen === 'delete') deleteFile(file);
							else if (chosen === 'rename') rename(file);
							else if (chosen === 'sprites') openPack(file);
							else if (chosen === 'bake') {
								// The whole document, as it lays out at the canvas size.
								if (store.get().document !== file) await openDocument(file);
								askBake('');
							}
							else if (chosen === 'canvas') {
								openDocument(file);
								showPanel('canvas');
							} else if (chosen === 'code') {
								openFile(file);
								showPanel('code');
							} else if (chosen === 'reveal') host.reveal(file);
							else if (chosen === 'path') navigator.clipboard.writeText(file);
						}}
					>
						{basename(file)}
						{dirty[file] && <span className="dirty-dot" title="Unsaved changes">●</span>}
					</div>
				);
			})}
		</>
	);
}

/** Folders collapsed in the Files panel, remembered per project. */
const COLLAPSED_KEY = 'folio.studio.collapsed:';

function loadCollapsed(root: string | undefined): Set<string> {
	if (!root || host.testing) return new Set();
	try {
		return new Set(JSON.parse(localStorage.getItem(COLLAPSED_KEY + root.toLowerCase()) ?? '[]'));
	} catch {
		return new Set();
	}
}

export function FilesPanel() {
	const project = store.use((state) => state.project);
	const files = store.use((state) => state.projectFiles);
	const [collapsed, setCollapsed] = useState<Set<string>>(() => loadCollapsed(project?.root));
	const [creating, setCreating] = useState<Creating | null>(null);
	const [renaming, setRenaming] = useState<string | null>(null);
	const [query, setQuery] = useState('');
	const needle = query.trim();
	const tree = useMemo(
		() => (project ? buildTree(project.root, needle ? files.filter((file) => matches(needle, relativeTo(project.root, file))) : files) : null),
		[project, files, needle],
	);

	useEffect(() => setCollapsed(loadCollapsed(project?.root)), [project?.root]);

	const toggle = (path: string) => setCollapsed((current) => {
		const next = new Set(current);
		if (!next.delete(path)) next.add(path);
		if (project && !host.testing) localStorage.setItem(COLLAPSED_KEY + project.root.toLowerCase(), JSON.stringify([...next]));
		return next;
	});

	if (!project || !tree) return <div className="panel empty">No project open.</div>;
	// Empty space is the project's UI folder, so a project with nothing in it can still be started here.
	const onBackground = (event: React.MouseEvent) => {
		event.preventDefault();
		folderMenu(join(project.root, 'UI'), begin);
	};
	const begin = (next: Creating) => { setRenaming(null); setCreating(next); };
	const rename = (file: string) => { setCreating(null); setRenaming(file); };
	const form = renaming ? <RenameForm key={renaming} file={renaming} done={() => setRenaming(null)} /> : creating && <NameForm key={creating.directory + creating.kind + creating.recipe} creating={creating} done={() => setCreating(null)} />;
	if (!files.length) {
		return (
			<div className="panel empty" onContextMenu={onBackground}>
				{form}
				No documents under <code>UI/</code>. Right-click here for a new one, or start from one in Library.
			</div>
		);
	}
	return (
		<div className="panel tree" onContextMenu={onBackground}>
			<SearchField value={query} onChange={setQuery} placeholder="Search files" />
			{form}
			{/* While searching every folder holding a match shows open. */}
			<FolderRows folder={tree} depth={0} collapsed={needle ? new Set() : collapsed} toggle={toggle} begin={begin} rename={rename} />
			{needle && !tree.folders.size && !tree.files.length && <p className="dim panel-note">Nothing matches.</p>}
		</div>
	);
}
