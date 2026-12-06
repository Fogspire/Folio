import { describe, expect, it } from 'vitest';
import { findKeyframes, parseAnimation, parseTransition, partsOf, timelineEdits } from '../app/src/edit/keyframes';
import { findDeclarations, findRule } from '../app/src/edit/rcss';

const sheet = `/* Entry. */
@keyframes card-in {
	from { transform: translateY(28dp); opacity: 0; }
	60%  { transform: translateY(-4dp); }   /* overshoot */
	to   { transform: translateY(0dp); opacity: 1; }
}

.card { animation: 0.4s cubic-out 0.1s card-in; }
.btn  { transition: background-color transform 0.12s cubic-out; }
`;

const declaration = (selector: string, name: string) => {
	const rule = findRule(sheet, selector)!;
	return findDeclarations(sheet, rule.bodyStart, rule.bodyEnd).find((each) => each.name === name)!;
};

describe('reading', () => {
	it('finds keyframes and their stops', () => {
		const [block] = findKeyframes(sheet);
		expect(block.name).toBe('card-in');
		expect(block.line).toBe(2);
		expect(block.stops.map((stop) => stop.offsets)).toEqual([[0], [0.6], [1]]);
		expect(block.stops[0].declarations.map((d) => d.name)).toEqual(['transform', 'opacity']);
	});

	it('reads the animation and transition shorthands in RmlUi order', () => {
		expect(parseAnimation('0.4s cubic-out 0.1s card-in')[0]).toMatchObject({ duration: 0.4, delay: 0.1, easing: 'cubic-out', name: 'card-in', iterations: 1 });
		expect(parseAnimation('1.2s cubic-in-out infinite pulse')[0]).toMatchObject({ duration: 1.2, delay: 0, iterations: Infinity, name: 'pulse' });
		expect(parseTransition('opacity 0.2s, transform 0.3s back-out 0.05s')[1]).toMatchObject({ properties: ['transform'], duration: 0.3, delay: 0.05, easing: 'back-out' });
	});
});

describe('timelineEdits', () => {
	it('moves a key by rewriting its percentage only', () => {
		const [block] = findKeyframes(sheet);
		expect(timelineEdits.moveStop(sheet, block, 1, 0, 0.45)).toBe(sheet.replace('60%  {', '45%  {'));
		expect(timelineEdits.moveStop(sheet, block, 2, 0, 0.9)).toBe(sheet.replace('to   {', '90%   {'.replace('90%   ', '90%   ')));
	});

	it('changes a value at a key and keeps the comment after it', () => {
		const [block] = findKeyframes(sheet);
		expect(timelineEdits.setStopValue(sheet, block.stops[1], 'transform', 'translateY(-8dp)')).toBe(sheet.replace('translateY(-4dp)', 'translateY(-8dp)'));
		expect(timelineEdits.setStopValue(sheet, block.stops[1], 'opacity', '0.9')).toBe(sheet.replace('translateY(-4dp); }', 'translateY(-4dp); opacity: 0.9; }'));
	});

	it('changes duration, delay and easing one token at a time', () => {
		const [part] = partsOf(sheet, declaration('.card', 'animation'));
		expect(timelineEdits.setTiming(sheet, part, 'duration', 0.6)).toBe(sheet.replace('0.4s cubic-out', '0.6s cubic-out'));
		expect(timelineEdits.setTiming(sheet, part, 'delay', 0)).toBe(sheet.replace('cubic-out 0.1s', 'cubic-out 0s'));
		expect(timelineEdits.setTiming(sheet, part, 'easing', 'back-out')).toBe(sheet.replace('0.4s cubic-out 0.1s', '0.4s back-out 0.1s'));
	});

	it('adds a delay to a transition that had none, after its easing', () => {
		const [part] = partsOf(sheet, declaration('.btn', 'transition'));
		expect(timelineEdits.setTiming(sheet, part, 'delay', 0.25)).toBe(sheet.replace('0.12s cubic-out;', '0.12s cubic-out 0.25s;'));
	});
});
