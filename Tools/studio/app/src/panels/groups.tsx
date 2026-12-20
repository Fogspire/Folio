import { RefObject, useState } from 'react';
import { host } from '../host';

function load(key: string): Set<string> {
	if (host.testing) return new Set();
	try {
		return new Set(JSON.parse(localStorage.getItem(key) ?? '[]'));
	} catch {
		return new Set();
	}
}

/**
 * Which named groups of a list are open, remembered across sessions. Every group starts closed.
 * `reveal` opens one without closing it if it is already open, for showing the item being worked on.
 */
export function useOpenGroups(key: string): [Set<string>, (name: string) => void, (name: string) => void] {
	const [open, setOpen] = useState<Set<string>>(() => load(key));
	const change = (name: string, revealOnly: boolean) => setOpen((current) => {
		if (revealOnly && current.has(name)) return current;
		const next = new Set(current);
		if (!next.delete(name)) next.add(name);
		if (!host.testing) localStorage.setItem(key, JSON.stringify([...next]));
		return next;
	});
	return [open, (name) => change(name, false), (name) => change(name, true)];
}

/** A group's header row: a disclosure arrow, the name and how many it holds. */
export function GroupRow({ name, count, open, toggle }: { name: string; count: number; open: boolean; toggle: (name: string) => void }) {
	return (
		<div className="tree-row folder group-row" role="button" aria-expanded={open} onClick={() => toggle(name)}>
			<span className="twisty">{open ? '▾' : '▸'}</span>
			<span className="grow">{name}</span>
			<span className="count">{count}</span>
		</div>
	);
}

/** True when every word of the query appears somewhere in the text. An empty query matches everything. */
export function matches(query: string, ...text: (string | undefined)[]): boolean {
	const haystack = text.join(' ').toLowerCase();
	return query.toLowerCase().split(/\s+/).every((word) => haystack.includes(word));
}

/**
 * A filter field pinned to the top of a scrolling panel. Escape clears it, or with `onClose`, closes it.
 */
export function SearchField({ value, onChange, placeholder, inputRef, onClose }: {
	value: string;
	onChange: (value: string) => void;
	placeholder: string;
	inputRef?: RefObject<HTMLInputElement | null>;
	onClose?: () => void;
}) {
	return (
		<div className="panel-search">
			<input
				ref={inputRef}
				type="search"
				value={value}
				placeholder={placeholder}
				spellCheck={false}
				autoFocus={!!onClose}
				onChange={(event) => onChange(event.target.value)}
				onKeyDown={(event) => {
					if (event.key !== 'Escape' || (!value && !onClose)) return;
					event.stopPropagation();
					if (onClose) onClose();
					else onChange('');
				}}
			/>
		</div>
	);
}
