// Drives the Search panel against a scratch project: a document and a stylesheet beside it.
const { store, session, commands, log, wait, capture } = studio;
const expect = (condition, message) => { if (!condition) throw new Error(message); log('ok   ' + message); };
const options = (change = {}) => ({ caseSensitive: false, wholeWord: false, regex: false, ...change });
const search = (query, change) => session.searchProject(session.searchPattern(query, options(change)));
const type = (value) => {
	const input = document.querySelector('.search-panel input');
	Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(input, value);
	input.dispatchEvent(new Event('input', { bubbles: true }));
};

await wait(2500);
const root = store.get().project.root;
const sheet = root + '/UI/screens/search_test.rcss';

const all = await search('box-shadow');
const inSheet = all.files.find((entry) => entry.file === sheet);
expect(!!inSheet && inSheet.hits.length === 2, 'a plain search ignores case');
expect(inSheet.hits[0].line === 3 && inSheet.hits[0].column === 2, 'and reports the line and column');
expect((await search('box-shadow', { caseSensitive: true })).files.find((entry) => entry.file === sheet).hits.length === 1, 'Match Case narrows it');
expect(!(await search('shad', { wholeWord: true })).files.some((entry) => entry.file === sheet), 'Match Whole Word skips part of a word');
expect((await search('0 \\d+dp', { regex: true })).files.some((entry) => entry.file === sheet), 'a regular expression matches');
expect(session.searchPattern('(', options({ regex: true })) === null, 'a broken regular expression is refused');
await search('a*', { regex: true });
log('ok   a pattern that can match nothing finishes');

await session.openFile(sheet);
session.peekModel(sheet).setValue(session.peekModel(sheet).getValue() + '\n.unsaved-only {}\n');
expect((await search('unsaved-only')).files.length === 1, 'unsaved edits are searched');

commands.runCommand('panel:search');
await wait(500);
expect(document.activeElement === document.querySelector('.search-panel input'), 'Search Project Files focuses the field');
type('main-menu');
await wait(800);
const rows = document.querySelectorAll('.search-panel .search-hit');
expect(rows.length > 0, 'the panel lists matches: ' + rows.length);
expect(document.querySelector('.search-summary').textContent.includes('result'), 'with a count');
await capture(studio.shots + '/studio-search.png');

rows[0].click();
await wait(500);
expect(store.get().activeFile && store.get().reveal?.line > 0, 'clicking a match opens it at its line');
