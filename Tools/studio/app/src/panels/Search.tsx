import { useEffect, useRef, useState } from 'react';
import { showPanel } from '../dock';
import { basename, dirname, relativeTo } from '../paths';
import { openFile, searchPattern, searchProject, SearchHit, SearchOptions, SearchResult, store } from '../session';

/** Sent by the Show Search command, with the text to search for when something was selected. */
export const FOCUS_SEARCH = 'studio:focus-search';

/** How much of a long line shows before its match. */
const LEAD = 12;

function Toggle({ label, title, on, set }: { label: string; title: string; on: boolean; set: (value: boolean) => void }) {
	return (
		<button className={'search-toggle' + (on ? ' active' : '')} title={title} aria-pressed={on} onClick={() => set(!on)}>
			{label}
		</button>
	);
}

/** One line with its match marked, cut so the match is in view however long the line is. */
function Preview({ hit }: { hit: SearchHit }) {
	const start = hit.column - 1;
	let from = hit.text.length - hit.text.trimStart().length;
	if (start - from > LEAD) from = start - LEAD;
	return (
		<span className="search-preview">
			{from > 0 && hit.text.slice(0, from).trim() ? '…' : ''}
			{hit.text.slice(from, start)}
			<mark>{hit.text.slice(start, start + hit.length)}</mark>
			{hit.text.slice(start + hit.length)}
		</span>
	);
}

export function SearchPanel() {
	const project = store.use((state) => state.project);
	const projectFiles = store.use((state) => state.projectFiles);
	const [query, setQuery] = useState('');
	const [options, setOptions] = useState<SearchOptions>({ caseSensitive: false, wholeWord: false, regex: false });
	const [result, setResult] = useState<SearchResult | null>(null);
	const [invalid, setInvalid] = useState(false);
	const [closed, setClosed] = useState<Set<string>>(new Set());
	const [rerun, setRerun] = useState(0);
	const input = useRef<HTMLInputElement>(null);

	useEffect(() => {
		const focus = (event: Event) => {
			const text = (event as CustomEvent<string | null>).detail;
			if (text) setQuery(text);
			input.current?.focus();
			input.current?.select();
		};
		window.addEventListener(FOCUS_SEARCH, focus);
		return () => window.removeEventListener(FOCUS_SEARCH, focus);
	}, []);

	useEffect(() => {
		if (!query) {
			setResult(null);
			setInvalid(false);
			return;
		}
		const pattern = searchPattern(query, options);
		setInvalid(!pattern);
		if (!pattern) return;

		let cancelled = false;
		const timer = window.setTimeout(async () => {
			const found = await searchProject(pattern);
			if (!cancelled) setResult(found);
		}, 200);
		return () => {
			cancelled = true;
			window.clearTimeout(timer);
		};
	}, [query, options, projectFiles, rerun]);

	if (!project) return <div className="panel empty">No project open.</div>;

	const set = (change: Partial<SearchOptions>) => setOptions({ ...options, ...change });
	const toggle = (file: string) => {
		const next = new Set(closed);
		if (!next.delete(file)) next.add(file);
		setClosed(next);
	};
	const hits = result?.files.reduce((total, entry) => total + entry.hits.length, 0) ?? 0;

	let summary: string | null = null;
	if (invalid) summary = 'Not a valid regular expression.';
	else if (result && !hits) summary = 'No results.';
	else if (result) {
		summary = `${hits}${result.truncated ? '+' : ''} result${hits === 1 ? '' : 's'} in ${result.files.length} file${result.files.length === 1 ? '' : 's'}`;
		if (result.truncated) summary += '. Narrow the search to see the rest.';
	}

	return (
		<div className="panel search-panel">
			<div className="panel-search search-bar">
				<input
					ref={input}
					type="search"
					value={query}
					placeholder="Search project files"
					spellCheck={false}
					onChange={(event) => setQuery(event.target.value)}
					onKeyDown={(event) => {
						if (event.key === 'Enter') setRerun(rerun + 1);
						if (event.key === 'Escape' && query) {
							event.stopPropagation();
							setQuery('');
						}
					}}
				/>
				<Toggle label="Aa" title="Match Case" on={options.caseSensitive} set={(value) => set({ caseSensitive: value })} />
				<Toggle label="ab" title="Match Whole Word" on={options.wholeWord} set={(value) => set({ wholeWord: value })} />
				<Toggle label=".*" title="Use Regular Expression" on={options.regex} set={(value) => set({ regex: value })} />
			</div>
			{summary && <div className={'panel-note search-summary' + (invalid ? ' error' : '')}>{summary}</div>}
			{result?.files.map(({ file, hits: found }) => {
				const open = !closed.has(file);
				const folder = dirname(relativeTo(project.root, file));
				return (
					<div key={file}>
						<div className="tree-row search-file" role="button" aria-expanded={open} title={file} onClick={() => toggle(file)}>
							<span className="twisty">{open ? '▾' : '▸'}</span>
							<span className="search-name">{basename(file)}</span>
							<span className="grow search-folder">{folder}</span>
							<span className="count">{found.length}</span>
						</div>
						{open && found.map((hit, index) => (
							<div
								key={index}
								className="tree-row search-hit"
								onClick={() => {
									openFile(file, hit.line, hit.column);
									showPanel('code');
								}}
							>
								<span className="search-line">{hit.line}</span>
								<Preview hit={hit} />
							</div>
						))}
					</div>
				);
			})}
		</div>
	);
}
