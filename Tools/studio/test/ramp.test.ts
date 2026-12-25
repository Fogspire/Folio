import { describe, expect, it } from 'vitest';
import { defaultStops, findRamp, formatRampCall, formatRampFile, parseRampFile, takesRamp, withRamp } from '../app/src/edit/ramp';

describe('colour ramps', () => {
	it('reads the stops of a ramp in an expression', () => {
		const call = findRamp("(Health / 100) | ramp('#dc3232', 'rgb(240, 200, 50) 30%', 'lime')")!;
		expect(call.stops!.map((stop) => stop.position)).toEqual([0, 30, 100]);
		expect(call.name).toBeNull();
	});

	it('tells a named ramp from a single colour', () => {
		expect(findRamp("Health | ramp('health')")).toMatchObject({ name: 'health', stops: null });
		expect(findRamp("Health | ramp('red')")).toMatchObject({ name: null, stops: [{ position: 0 }] });
	});

	it('leaves alone a ramp it could not write back', () => {
		expect(findRamp("Health | ramp(Low, 'red')")).toMatchObject({ name: null, stops: null });
		expect(findRamp("Health + '| ramp(1)'")).toBeNull();
	});

	it('replaces only the call, or adds one after the value', () => {
		expect(withRamp("'glow(' + (Heat | ramp('red', 'blue')) + ' 4dp)'", "ramp('heat')")).toBe("'glow(' + (Heat | ramp('heat')) + ' 4dp)'");
		expect(withRamp('Health', "ramp('health')")).toBe("Health | ramp('health')");
		expect(withRamp('Health / 100', "ramp('health')")).toBe("(Health / 100) | ramp('health')");
	});

	it('writes positions only when the stops are not evenly spread', () => {
		const stops = defaultStops();
		expect(formatRampCall(stops)).toBe("ramp('#d9534f', '#f0c832', '#63c98a')");
		stops[1].position = 30;
		expect(formatRampCall(stops)).toBe("ramp('#d9534f 0%', '#f0c832 30%', '#63c98a 100%')");
	});

	it('round trips a file, holding stops in order as the renderer does', () => {
		expect(formatRampFile(parseRampFile('#d9534f\r\n\r\n#f0c832 30%\r\n#63c98a\r\n')!)).toBe('#d9534f 0%\n#f0c832 30%\n#63c98a 100%\n');
		expect(parseRampFile('red 50%\nblue 20%')!.map((stop) => stop.position)).toEqual([50, 50]);
		expect(parseRampFile('red\nnope')).toBeNull();
	});

	it('offers a ramp on a colour bound to a plain value', () => {
		expect(takesRamp('data-style-background-color', 'Health')).toBe(true);
		expect(takesRamp('data-style-color', "bLow ? 'red' : 'white'")).toBe(false);
		expect(takesRamp('data-style-width', "Health + '%'")).toBe(false);
	});
});
