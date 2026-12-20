import { describe, expect, it } from 'vitest';
import { formatHex } from '../app/src/colour';
import { colourSpans } from '../app/src/lang/colours';

const written = (text: string, language: 'rml' | 'rcss') => colourSpans(text, language).map((span) => text.slice(span.from, span.to));

describe('colours in the code', () => {
	it('finds a colour inside a function or a quoted shader', () => {
		expect(written('a { filter: glow(#5636b1b6 6dp 4); }', 'rcss')).toEqual(['#5636b1b6']);
		expect(written('a { decorator: shader("sweep #000000 0.5 1 -90"),\n\tlinear-gradient(#ffffff1f 0%,#0000001c 20%); }', 'rcss')).toEqual(['#000000', '#ffffff1f', '#0000001c']);
		expect(written('@keyframes k { from { color: #abc; } to { color: rgba(1, 2, 3, 128) } }', 'rcss')).toEqual(['#abc', 'rgba(1, 2, 3, 128)']);
	});

	it('reads alpha as 0-255', () => {
		expect(formatHex(colourSpans('a { color: rgba(255, 0, 0, 128); }', 'rcss')[0].colour)).toBe('#ff000080');
	});

	it('leaves selectors, comments and half-typed colours alone', () => {
		expect(written('#add, #fade:hover { color: #fff; /* #123456 */ }\n#bad { color: #12345; }', 'rcss')).toEqual(['#fff']);
		expect(written('a { color: #fff', 'rcss')).toEqual(['#fff']);
	});

	it('reads style blocks and attributes in a document', () => {
		const text = '<rml><head><style>#add { color: #111111; }</style></head><body><a href="#add" style="filter: glow(#222222 2dp)" data-style-color="Hot ? \'#333333\' : \'#444444\'">#555555</a></body></rml>';
		expect(written(text, 'rml')).toEqual(['#111111', '#222222', '#333333', '#444444']);
	});
});
