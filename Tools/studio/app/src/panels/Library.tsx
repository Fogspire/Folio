import { useEffect, useState } from 'react';
import { popup } from '../commands';
import { MARKUP_MIME, SNIPPETS } from '../dnd';
import { showPanel } from '../dock';
import { insertNear } from '../edit/commands';
import { host } from '../host';
import { basename, dirname, extension, join, stem } from '../paths';
import { copyLibraryDocument, isLibraryDocument, openDocument, openFile, store } from '../session';
import { GroupRow, matches, SearchField, useOpenGroups } from './groups';

/** A reference group only opens in Code: its `.rml` is a template, not a screen. */
const GROUPS: { title: string; directory: string; hint: string; reference?: boolean }[] = [
	{ title: 'Recipes', directory: 'rcss/recipes', hint: 'Complete screens to start from.' },
	{ title: 'Examples', directory: 'examples', hint: 'Single techniques, shown working.' },
	{ title: 'Component styles', directory: 'rcss/lib', hint: 'The classes every document gets from lib.rml.', reference: true },
];

interface RecipeIndex {
	/** Genres in the order the README lists them. */
	groups: string[];
	/** By file stem: its genre and the README's one-line description. */
	recipes: Map<string, { group: string; description: string }>;
}

/** Reads rcss/recipes/README.md: tables of `name.rml` rows under `###` genre headings. */
function parseRecipeIndex(text: string): RecipeIndex {
	const index: RecipeIndex = { groups: [], recipes: new Map() };
	let group = '';
	for (const line of text.split('\n')) {
		const heading = /^###\s+(.*)$/.exec(line);
		if (heading) {
			group = heading[1].trim();
			index.groups.push(group);
			continue;
		}
		const row = /^\|\s*`([\w-]+)\.rml`\s*\|\s*(.*?)\s*\|\s*$/.exec(line);
		if (row && group) {
			const description = row[2].replace(/\s*See \[[^\]]*\]\([^)]*\)\.?/g, '').replace(/`/g, '').trim();
			index.recipes.set(row[1], { group, description });
		}
	}
	return index;
}

const UPPER = new Set(['hud', 'ui', 'hp', 'xp', 'crt', 'lcd', 'rml', 'rcss']);

/** `race_hud` reads as "Race HUD". */
function displayName(file: string): string {
	const words = stem(file).split(/[_-]+/).map((word) => (UPPER.has(word) ? word.toUpperCase() : word));
	const first = words[0] ?? '';
	return [first.charAt(0).toUpperCase() + first.slice(1), ...words.slice(1)].join(' ');
}

const OTHER = 'Other';

function Palette({ query }: { query: string }) {
	const snippets = SNIPPETS.filter((snippet) => matches(query, snippet.name, snippet.hint));
	if (!snippets.length) return null;
	return (
		<section>
			<h3>Elements</h3>
			{!query && <p className="dim">Drag onto the canvas, or click to add to the selection.</p>}
			<div className="palette">
				{snippets.map((snippet) => (
					<button
						key={snippet.name}
						className="palette-item"
						draggable
						title={snippet.hint}
						onDragStart={(event) => {
							event.dataTransfer.setData(MARKUP_MIME, snippet.markup);
							event.dataTransfer.effectAllowed = 'copy';
						}}
						onClick={() => {
							insertNear(snippet.markup);
							showPanel('canvas');
						}}
					>
						{snippet.name}
					</button>
				))}
			</div>
		</section>
	);
}

/** Recipe files split by genre, in the README's order, with any it does not list under Other. */
function genres(index: RecipeIndex, files: string[]): [string, string[]][] {
	const byGenre = new Map<string, string[]>(index.groups.map((genre) => [genre, []]));
	for (const file of files) {
		const genre = index.recipes.get(stem(file))?.group ?? OTHER;
		if (!byGenre.has(genre)) byGenre.set(genre, []);
		byGenre.get(genre)!.push(file);
	}
	return [...byGenre].filter(([, list]) => list.length);
}

export function LibraryPanel() {
	const project = store.use((state) => state.project);
	const files = store.use((state) => state.libraryFiles);
	const documentPath = store.use((state) => state.document);
	const [name, setName] = useState('');
	const [query, setQuery] = useState('');
	const [recipeIndex, setRecipeIndex] = useState<RecipeIndex | null>(null);
	const [open, toggle, reveal] = useOpenGroups('folio.studio.library.open');
	const folioRoot = project?.folioRoot ?? null;

	useEffect(() => {
		if (!folioRoot) return;
		let cancelled = false;
		host.readFile(join(folioRoot, 'rcss/recipes/README.md')).then((data: Uint8Array | null) => {
			if (!cancelled) setRecipeIndex(data ? parseRecipeIndex(new TextDecoder().decode(data)) : null);
		});
		return () => {
			cancelled = true;
		};
	}, [folioRoot]);

	// Opening a recipe opens its genre once; after that the genre closes like any other.
	const openGenre = documentPath && recipeIndex ? recipeIndex.recipes.get(stem(documentPath))?.group : undefined;
	useEffect(() => {
		if (openGenre && documentPath && isLibraryDocument(documentPath)) reveal(openGenre);
	}, [documentPath, openGenre]);

	if (!project) return <div className="panel empty">No project open.</div>;

	const previewing = documentPath && isLibraryDocument(documentPath) ? documentPath : null;
	const preview = (file: string, isDocument: boolean) => {
		if (isDocument) {
			openDocument(file);
			showPanel('canvas');
		} else {
			openFile(file);
			showPanel('code');
		}
	};
	const defaultName = previewing ? stem(previewing) : '';
	const row = (file: string, reference: boolean, description?: string) => {
		const isDocument = !reference && extension(file) === '.rml';
		return (
			<div
				key={file}
				className={'tree-row file' + (file === documentPath ? ' selected' : '')}
				title={description ? description + (isDocument ? '\n\nClick to preview. Use copies it into your project.' : '') : isDocument ? 'Click to preview. Use copies it into your project.' : 'Open in Code'}
				onClick={() => preview(file, isDocument)}
				onContextMenu={async (event) => {
					event.preventDefault();
					const chosen = await popup([
						...(isDocument ? [{ id: 'use', label: 'Use as a New Document' }, { id: 'preview', label: 'Preview on the Canvas' }] : []),
						{ id: 'code', label: 'Open in Code' },
					]);
					if (chosen === 'use') copyLibraryDocument(file, stem(file));
					else if (chosen === 'preview') preview(file, true);
					else if (chosen === 'code') {
						openFile(file);
						showPanel('code');
					}
				}}
			>
				<span className="grow">{isDocument ? displayName(file) : stem(file)}</span>
				{isDocument && (
					<button
						className="row-action"
						title={'Copy to UI/screens/' + basename(file) + ' and open it'}
						onClick={(event) => {
							event.stopPropagation();
							copyLibraryDocument(file, stem(file));
						}}
					>
						Use
					</button>
				)}
			</div>
		);
	};


	const needle = query.trim();
	const recipeText = (file: string) => {
		const entry = recipeIndex?.recipes.get(stem(file));
		return [displayName(file), stem(file), entry?.group, entry?.description];
	};
	const sections = GROUPS.map((group) => ({
		group,
		entries: files.filter((file) => dirname(file).endsWith(group.directory) && matches(needle, ...(group.title === 'Recipes' ? recipeText(file) : [displayName(file), stem(file)]))),
	})).filter(({ entries }) => entries.length);
	const anyElement = SNIPPETS.some((snippet) => matches(needle, snippet.name, snippet.hint));

	return (
		<div className="panel library">
			<SearchField value={query} onChange={setQuery} placeholder="Search elements, recipes and examples" />
			{previewing && (
				<form
					className="library-use"
					onSubmit={(event) => {
						event.preventDefault();
						copyLibraryDocument(previewing, name.trim() || defaultName).then((created) => {
							if (created) setName('');
						});
					}}
				>
					<span className="dim">Copy <b>{basename(previewing)}</b> to UI/screens/ as</span>
					<div className="row">
						<input value={name} placeholder={defaultName} onChange={(event) => setName(event.target.value)} spellCheck={false} />
						<button className="button primary" type="submit">Use</button>
					</div>
				</form>
			)}
			<Palette query={needle} />
			{sections.map(({ group, entries }) => {
				return (
					<section key={group.title}>
						<h3>{group.title}</h3>
						{!needle && <p className="dim">{group.hint}</p>}
						{group.title === 'Recipes' && recipeIndex ? (
							genres(recipeIndex, entries).map(([genre, files]) => {
								const expanded = !!needle || open.has(genre);
								return (
									<div key={genre}>
										<GroupRow name={genre} count={files.length} open={expanded} toggle={toggle} />
										{expanded && <div className="group-rows">{files.map((file) => row(file, false, recipeIndex.recipes.get(stem(file))?.description))}</div>}
									</div>
								);
							})
						) : (
							entries.map((file) => row(file, !!group.reference))
						)}
					</section>
				);
			})}
			{needle && !anyElement && !sections.length && <p className="dim">Nothing matches.</p>}
		</div>
	);
}
