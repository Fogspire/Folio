import { describe, expect, it } from 'vitest';
import { colourAt, formatGradient, maskImageSource, parseGradient } from '../app/src/edit/gradient';

const roundTrip = (text: string) => formatGradient(parseGradient(text)!);

describe('gradient', () => {
	it('reads and writes back the masks the recipes use', () => {
		const minimap = 'radial-gradient(circle closest-side at 50% 50%, #ffffff 98%, #ffffff00 100%)';
		expect(roundTrip(minimap)).toBe('radial-gradient(circle closest-side, #ffffff 98%, #ffffff00 100%)');
		const ring = 'radial-gradient(circle farthest-side at 50% 50%, #ffffff00 84%, #ffffffff 87%, #ffffffff 97%, #ffffff00 100%)';
		expect(parseGradient(ring)!.stops.map((stop) => stop.position)).toEqual([84, 87, 97, 100]);
	});

	it('reads linear directions as angles', () => {
		expect(parseGradient('linear-gradient(to right, #fff, #fff0)')!.angle).toBe(90);
		expect(parseGradient('linear-gradient(to top left, #fff, #fff0)')!.angle).toBe(315);
		expect(parseGradient('linear-gradient(0.25turn, #fff, #fff0)')!.angle).toBe(90);
		expect(roundTrip('linear-gradient(#fff, #fff0)')).toBe('linear-gradient(#ffffff 0%, #ffffff00 100%)');
		expect(roundTrip('linear-gradient(45deg, #fff 10%, #fff0 90%)')).toBe('linear-gradient(45deg, #ffffff 10%, #ffffff00 90%)');
	});

	it('spreads stops with no position between the ones that have one', () => {
		const stops = parseGradient('linear-gradient(#fff, #fff8, #fff4, #fff0 60%)')!.stops;
		expect(stops.map((stop) => stop.position)).toEqual([0, 20, 40, 60]);
	});

	it('reads two positions on one stop as two stops', () => {
		expect(parseGradient('linear-gradient(#fff 0% 50%, #fff0 50% 100%)')!.stops.length).toBe(4);
	});

	it('reads conic and repeating gradients, and positions by keyword', () => {
		const conic = parseGradient('conic-gradient(from 90deg at left top, #fff, #fff0)')!;
		expect([conic.kind, conic.angle, conic.x, conic.y]).toEqual(['conic', 90, 0, 0]);
		expect(roundTrip('repeating-linear-gradient(90deg, #fff 0%, #fff0 10%)')).toBe('repeating-linear-gradient(90deg, #ffffff 0%, #ffffff00 10%)');
		expect(parseGradient('radial-gradient(at top, #fff, #fff0)')!.y).toBe(0);
	});

	it('leaves alone what it could not write back the same', () => {
		expect(parseGradient('linear-gradient(#fff 10px, #fff0)')).toBeNull();
		expect(parseGradient('radial-gradient(40px at 50% 50%, #fff, #fff0)')).toBeNull();
		expect(parseGradient('linear-gradient(#fff, #fff0), image(mask.png)')).toBeNull();
		expect(parseGradient('image(mask.png)')).toBeNull();
		expect(parseGradient('linear-gradient(#fff)')).toBeNull();
	});

	it('reads colour functions in stops, with RCSS alpha', () => {
		const stops = parseGradient('linear-gradient(rgba(255, 255, 255, 255) 0%, rgba(255, 255, 255, 0) 100%)')!.stops;
		expect(stops.map((stop) => stop.colour.a)).toEqual([1, 0]);
	});

	it('blends opacity between stops', () => {
		const stops = parseGradient('linear-gradient(#ffffff 20%, #ffffff00 60%)')!.stops;
		expect(colourAt(stops, 0).a).toBe(1);
		expect(colourAt(stops, 40).a).toBeCloseTo(0.5);
		expect(colourAt(stops, 100).a).toBe(0);
	});

	it('names the file or sprite of an image mask', () => {
		expect(maskImageSource('image(/UI/art/mask.png)')).toBe('/UI/art/mask.png');
		expect(maskImageSource('image("masks/soft.png" cover)')).toBe('masks/soft.png');
		expect(maskImageSource('image(mask_sprite)')).toBe('mask_sprite');
		expect(maskImageSource('radial-gradient(#fff, #fff0)')).toBeNull();
	});
});
