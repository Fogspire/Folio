import { describe, expect, it } from 'vitest';
import { blankMachine, inlineMachines, initialState, machineEdits, parseMachine } from '../app/src/edit/fsm';

// As with the stylesheet edits, every case asserts on the whole text: nothing else may move.

const door = `/* A door. */

initial: closed;

input open: trigger;
input locked: bool false;   /* set from the model */

state closed {
	on open -> opening if !locked;
	when locked -> jammed;
}

state jammed { class: jammed; when !locked -> closed; }

state opening {
	class: moving;
	on end -> open;
}

state open {
	after 0.5s -> closed;
}
`;

const all = (text: string) => ({ from: 0, to: text.length });

describe('parseMachine', () => {
	it('reads inputs, states and transitions with what each one says', () => {
		const machine = parseMachine(door);
		expect(machine.initial).toBe('closed');
		expect(machine.inputs.map((input) => [input.name, input.type, input.initial])).toEqual([['open', 'trigger', ''], ['locked', 'bool', 'false']]);
		expect(machine.states.map((state) => state.name)).toEqual(['closed', 'jammed', 'opening', 'open']);
		expect(machine.states[0].transitions.map((t) => [t.kind, t.event, t.target, t.condition])).toEqual([
			['trigger', 'open', 'opening', '!locked'],
			['when', 'locked', 'jammed', ''],
		]);
		expect(machine.states[1].classes).toBe('jammed');
		expect(machine.states[2].transitions[0].kind).toBe('end');
		expect(machine.states[3].transitions[0]).toMatchObject({ kind: 'after', event: '0.5s', target: 'closed' });
		expect(machine.states[0].line).toBe(8);
	});

	it('reads enums and the initial state when none is named', () => {
		const machine = parseMachine('input mood: enum(calm, angry) angry;\nstate a { }\nstate b { }\n');
		expect(machine.inputs[0]).toMatchObject({ type: 'enum', options: ['calm', 'angry'], initial: 'angry' });
		expect(initialState(machine)).toBe('a');
	});

	it('finds a machine written inside a document', () => {
		const rml = '<div folio-machine="">\n\t<machine name="lamp">\n\t\tstate on { after 1s -> off; }\n\t\tstate off { }\n\t</machine>\n</div>\n';
		const [range] = inlineMachines(rml);
		expect(range.name).toBe('lamp');
		expect(parseMachine(rml, range).states.map((state) => state.name)).toEqual(['on', 'off']);
	});
});

describe('machineEdits', () => {
	it('adds a state after the last one, matching the file', () => {
		expect(machineEdits.addState(door, all(door), 'stuck', { x: 40.4, y: 80 })).toBe(door.replace(
			'state open {\n\tafter 0.5s -> closed;\n}',
			'state open {\n\tafter 0.5s -> closed;\n}\n\nstate stuck {\n\tat: 40 80;\n}',
		));
	});

	it('refuses a state name that is taken or not a name', () => {
		expect(machineEdits.addState(door, all(door), 'open')).toBeNull();
		expect(machineEdits.addState(door, all(door), 'two words')).toBeNull();
	});

	it('renames a state, the transitions into it and initial', () => {
		const renamed = machineEdits.renameState(door, all(door), 'closed', 'shut')!;
		expect(renamed).toBe(door
			.replace('initial: closed;', 'initial: shut;')
			.replace('state closed {', 'state shut {')
			.replace('when !locked -> closed;', 'when !locked -> shut;')
			.replace('after 0.5s -> closed;', 'after 0.5s -> shut;'));
	});

	it('removes a state with the transitions into it and its blank line', () => {
		expect(machineEdits.removeState(door, all(door), 'jammed')).toBe(door
			.replace('\twhen locked -> jammed;\n', '')
			.replace('state jammed { class: jammed; when !locked -> closed; }\n\n', ''));
	});

	it('moves a state by writing at, and replaces at when it is there', () => {
		const once = machineEdits.setPosition(door, all(door), 'opening', 10, 20)!;
		expect(once).toBe(door.replace('\ton end -> open;\n}', '\ton end -> open;\n\tat: 10 20;\n}'));
		expect(machineEdits.setPosition(once, all(once), 'opening', 30, 40)).toBe(door.replace('\ton end -> open;\n}', '\ton end -> open;\n\tat: 30 40;\n}'));
	});

	it('keeps a one-line state on one line', () => {
		expect(machineEdits.setClasses(door, all(door), 'jammed', 'jammed shaking')).toBe(door.replace('class: jammed;', 'class: jammed shaking;'));
		expect(machineEdits.addTransition(door, all(door), 'jammed', { kind: 'trigger', event: 'open', target: 'closed', condition: '' }))
			.toBe(door.replace('when !locked -> closed; }', 'when !locked -> closed; on open -> closed; }'));
	});

	it('rewrites one transition and leaves the trailing comment and others alone', () => {
		const edited = machineEdits.setTransition(door, all(door), 'closed', 0, { kind: 'trigger', event: 'open', target: 'opening', condition: '' });
		expect(edited).toBe(door.replace('on open -> opening if !locked;', 'on open -> opening;'));
		expect(machineEdits.removeTransition(door, all(door), 'open', 0)).toBe(door.replace('\tafter 0.5s -> closed;\n', ''));
	});

	it('adds, changes and removes inputs', () => {
		const added = machineEdits.addInput(door, all(door), { name: 'speed', type: 'number', initial: '1', options: [] })!;
		expect(added).toBe(door.replace('/* set from the model */\n', '/* set from the model */\ninput speed: number 1;\n'));
		expect(machineEdits.setInput(door, all(door), 'locked', { name: 'locked', type: 'bool', initial: 'true', options: [] }))
			.toBe(door.replace('input locked: bool false;', 'input locked: bool true;'));
		expect(machineEdits.removeInput(door, all(door), 'open')).toBe(door.replace('input open: trigger;\n', ''));
	});

	it('sets the initial state, adding the line when there is none', () => {
		expect(machineEdits.setInitial(door, all(door), 'open')).toBe(door.replace('initial: closed;', 'initial: open;'));
		const bare = 'state a { }\nstate b { }\n';
		expect(machineEdits.setInitial(bare, all(bare), 'b')).toBe('initial: b;\n\nstate a { }\nstate b { }\n');
	});

	it('writes an announce line quoted, and removes it when emptied', () => {
		const said = machineEdits.setAnnounce(door, all(door), 'jammed', 'The door is "stuck"')!;
		expect(said).toBe(door.replace('when !locked -> closed; }', 'when !locked -> closed; announce: "The door is \\"stuck\\""; }'));
		expect(machineEdits.setAnnounce(said, all(said), 'jammed', '')).toBe(door);
	});

	it('edits a machine inside a document without touching the markup around it', () => {
		const rml = '<body>\n\t<div folio-machine="">\n\t\t<machine>\n\t\t\tstate on { }\n\t\t</machine>\n\t</div>\n</body>\n';
		const [range] = inlineMachines(rml);
		expect(machineEdits.addState(rml, range, 'off')).toBe(rml.replace('state on { }', 'state on { }\n\n\t\t\tstate off { }'));
	});

	it('starts a new file that parses', () => {
		const machine = parseMachine(blankMachine());
		expect(machine.states.map((state) => state.name)).toEqual(['idle', 'active']);
		expect(machine.inputs[0].type).toBe('trigger');
	});
});
