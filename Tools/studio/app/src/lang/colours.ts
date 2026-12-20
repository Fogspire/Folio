/*
 * Where the colours in a stylesheet or a document are, for the swatches in the code editor.
 */

import { parseColour, Rgba } from '../colour';
import { Range } from '../edit/rcss';
import { parseRml, RmlElement } from '../edit/rml';

export interface ColourSpan {
	from: number;
	to: number;
	colour: Rgba;
}

/** A comment, a quoted string, a colour, or a character that ends a statement. */
const TOKEN = /\/\*[\s\S]*?(?:\*\/|$)|"[^"\n]*"|'[^'\n]*'|(?<![-\w&])#[0-9a-f]{3,8}(?![-\w])|(?<![-\w])(?:rgba?|hsla?)\([^(){};]*\)|[{};]/gi;
const COLOUR = /(?<![-\w&])#[0-9a-f]{3,8}(?![-\w])|(?<![-\w])(?:rgba?|hsla?)\([^(){};]*\)/gi;

function spansIn(text: string, from: number): ColourSpan[] {
	return [...text.matchAll(COLOUR)].flatMap((match) => {
		const colour = parseColour(match[0]);
		return colour ? [{ from: from + match.index, to: from + match.index + match[0].length, colour }] : [];
	});
}

/** The colours in a stylesheet's declarations. What comes before a `{` is a selector, where `#add` is an id. */
function inStylesheet(text: string, range: Range): ColourSpan[] {
	const found: ColourSpan[] = [];
	let statement: ColourSpan[] = [];
	for (const match of text.slice(range.from, range.to).matchAll(TOKEN)) {
		const token = match[0];
		if (token.startsWith('/*')) continue;
		if (token === '{') statement = [];
		else if (token === ';' || token === '}') {
			found.push(...statement);
			statement = [];
		} else statement.push(...spansIn(token, range.from + match.index));
	}
	return [...found, ...statement];
}

/** Every colour written in some RCSS or RML, in the order they appear. */
export function colourSpans(text: string, language: 'rml' | 'rcss'): ColourSpan[] {
	if (language === 'rcss') return inStylesheet(text, { from: 0, to: text.length });

	const { roots, styles } = parseRml(text);
	const found = styles.flatMap((range) => inStylesheet(text, range));
	const visit = (element: RmlElement) => {
		for (const { name, valueStart, valueEnd } of element.attributes) {
			// A link's `#add` is an element's id.
			if (name !== 'href') found.push(...spansIn(text.slice(valueStart, valueEnd), valueStart));
		}
		element.children.forEach(visit);
	};
	roots.forEach(visit);
	return found.sort((a, b) => a.from - b.from);
}
