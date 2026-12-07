import MarkdownIt from 'markdown-it';
import { useEffect, useMemo, useRef, useState } from 'react';
import { popup, REPO_URL, SITE_URL } from '../commands';
import { host } from '../host';
import { dirname, join } from '../paths';
import { store } from '../session';
import { GroupRow, useOpenGroups } from './groups';

interface Page {
	/** Relative to the docs directory, such as `tutorials/inventory.md`. */
	path: string;
	title: string;
	section: string;
	/** A `###` heading inside the section, such as a tutorial's genre, or empty. */
	group: string;
	text: string;
}

const markdown = new MarkdownIt({ html: false, linkify: true });

function slug(text: string): string {
	return text.toLowerCase().replace(/[^\w\s-]/g, '').trim().replace(/\s+/g, '-');
}

// Headings get ids, so a link to a section of a page lands on it.
markdown.renderer.rules.heading_open = (tokens, index, options, _env, self) => {
	const inline = tokens[index + 1];
	if (inline?.type === 'inline') tokens[index].attrSet('id', slug(inline.content));
	return self.renderToken(tokens, index, options);
};

function normalise(path: string): string {
	const out: string[] = [];
	for (const part of path.split('/')) {
		if (part === '..') out.pop();
		else if (part !== '.' && part !== '') out.push(part);
	}
	return out.join('/');
}

/** Reads the index, which is tables of links under section headings, into an ordered page list. */
function parseIndex(index: string): Omit<Page, 'text'>[] {
	const pages: Omit<Page, 'text'>[] = [];
	let section = '';
	let group = '';
	for (const line of index.split('\n')) {
		const heading = /^##\s+(.*)$/.exec(line);
		if (heading) {
			section = heading[1].trim();
			group = '';
		}
		const sub = /^###\s+(.*)$/.exec(line);
		if (sub) group = sub[1].trim();
		for (const match of line.matchAll(/\[([^\]]+)\]\(([^)#]+\.md)(#[^)]*)?\)/g)) {
			const path = normalise(match[2]);
			if (!path.startsWith('..') && !pages.some((page) => page.path === path)) pages.push({ path, title: match[1].replace(/[*`]/g, ''), section, group });
		}
	}
	return pages;
}

/** The page's address on GitHub. Paths are relative to docs/, so `../UI_CONVENTIONS.md` is the repo root. */
function githubUrl(path: string): string {
	return `${REPO_URL}/blob/main/${normalise('docs/' + path)}`;
}

/** The page on the docs site, mapped the way `site/build.mjs` names its output. */
function siteUrl(path: string): string {
	const page = normalise('docs/' + path);
	if (page === 'docs/overview.md') return SITE_URL;
	return SITE_URL + page.replace(/(^|\/)README\.md$/, '$1index.html').replace(/\.md$/, '.html');
}

async function readText(path: string): Promise<string | null> {
	const data: Uint8Array | null = await host.readFile(path);
	return data ? new TextDecoder().decode(data) : null;
}

export function DocsPanel() {
	const project = store.use((state) => state.project);
	const [pages, setPages] = useState<Page[]>([]);
	const [current, setCurrent] = useState('README.md');
	const [anchor, setAnchor] = useState('');
	const [query, setQuery] = useState('');
	const [open, toggle, reveal] = useOpenGroups('folio.studio.docs.open');
	const content = useRef<HTMLDivElement>(null);
	const folioRoot = project?.folioRoot ?? null;

	useEffect(() => {
		if (!folioRoot) return;
		let cancelled = false;
		(async () => {
			const docs = join(folioRoot, 'docs');
			const index = await readText(join(docs, 'README.md'));
			if (!index || cancelled) return;
			const listed = [{ path: 'README.md', title: 'Contents', section: '', group: '' }, ...parseIndex(index)];
			// The conventions page sits beside docs/ rather than in it, and is the capability reference.
			const loaded: Page[] = [];
			for (const entry of listed) {
				const text = await readText(join(docs, entry.path));
				if (text !== null) loaded.push({ ...entry, text });
			}
			const conventions = await readText(join(folioRoot, 'UI_CONVENTIONS.md'));
			if (conventions !== null) loaded.push({ path: '../UI_CONVENTIONS.md', title: 'UI conventions', section: 'Reference', group: '', text: conventions });
			if (!cancelled) setPages(loaded);
		})();
		return () => {
			cancelled = true;
		};
	}, [folioRoot]);

	const page = pages.find((entry) => entry.path === current) ?? null;
	// Opening a page opens its genre once; after that the genre closes like any other.
	const pageGroup = page?.group ? page.section + '/' + page.group : '';
	useEffect(() => {
		if (pageGroup) reveal(pageGroup);
	}, [pageGroup]);
	const html = useMemo(() => (page ? markdown.render(page.text) : ''), [page]);

	useEffect(() => {
		const element = anchor ? content.current?.querySelector('#' + CSS.escape(anchor)) : null;
		if (element) element.scrollIntoView();
		else content.current?.scrollTo(0, 0);
	}, [html, anchor]);

	const needle = query.trim().toLowerCase();
	const visible = needle ? pages.filter((entry) => entry.title.toLowerCase().includes(needle) || entry.text.toLowerCase().includes(needle)) : pages;

	const follow = (href: string) => {
		if (/^https?:\/\//.test(href)) {
			host.openExternal(href);
			return;
		}
		const [target, hash = ''] = href.split('#');
		if (!target) {
			setAnchor(hash);
			return;
		}
		const resolved = current === '../UI_CONVENTIONS.md' ? normalise(target.replace(/^docs\//, '')) : normalise(join(dirname(current), target));
		const known = pages.find((entry) => entry.path === resolved || (target.endsWith('UI_CONVENTIONS.md') && entry.path === '../UI_CONVENTIONS.md'));
		if (known) {
			setCurrent(known.path);
			setAnchor(hash);
		}
	};

	if (!project) return <div className="panel empty">No project open.</div>;

	let lastSection: string | null = null;
	let lastGroup: string | null = null;
	const groupKey = (entry: Page) => entry.section + '/' + entry.group;
	// While searching every match shows.
	const groupOpen = (entry: Page) => !!needle || open.has(groupKey(entry));
	return (
		<div className="panel docs">
			<nav className="docs-nav">
				<input className="docs-search" placeholder="Search the docs" value={query} onChange={(event) => setQuery(event.target.value)} spellCheck={false} />
				<div className="docs-list">
					{visible.map((entry) => {
						const heading = entry.section !== lastSection && entry.section ? entry.section : null;
						const startsGroup = !!entry.group && (heading !== null || entry.group !== lastGroup);
						lastSection = entry.section;
						lastGroup = entry.group;
						const expanded = !entry.group || groupOpen(entry);
						const count = visible.filter((other) => groupKey(other) === groupKey(entry)).length;
						return (
							<div key={entry.path}>
								{heading && <h3>{heading}</h3>}
								{startsGroup && <GroupRow name={entry.group} count={count} open={expanded} toggle={() => toggle(groupKey(entry))} />}
								{expanded && <div
									className={'tree-row' + (entry.group ? ' in-group' : '') + (entry.path === current ? ' selected' : '')}
									onClick={() => {
										setCurrent(entry.path);
										setAnchor('');
									}}
									onContextMenu={async (event) => {
										event.preventDefault();
										const chosen = await popup([
											{ id: 'copy-link', label: 'Copy Link' },
											{ id: 'open-site', label: 'Open in Browser' },
										]);
										if (chosen === 'copy-link') navigator.clipboard.writeText(githubUrl(entry.path));
										else if (chosen === 'open-site') host.openExternal(siteUrl(entry.path));
									}}
								>
									{entry.title}
								</div>}
							</div>
						);
					})}
					{!visible.length && <p className="dim">Nothing matches.</p>}
				</div>
			</nav>
			<div
				className="docs-content markdown"
				ref={content}
				dangerouslySetInnerHTML={{ __html: html }}
				onClick={(event) => {
					const link = (event.target as HTMLElement).closest('a');
					if (!link) return;
					event.preventDefault();
					follow(link.getAttribute('href') ?? '');
				}}
			/>
		</div>
	);
}
