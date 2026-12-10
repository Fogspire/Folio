// Export Animation: the timeline written out as numbered PNGs, an MP4 and a GIF, each frame at its own moment.
const { store, session, log, wait, host } = studio;
const fail = (message) => { throw new Error(message); };
const expect = (condition, message) => { if (!condition) fail(message); log('ok   ' + message); };

await wait(2000);
const root = store.get().project.root;
const documentPath = root + '/UI/screens/slide.rml';
await host.writeFile(documentPath, `<rml>
<head>
	<link type="text/rcss" href="/folio/folio.rcss"/>
	<style>
		@keyframes slide { from { left: 0dp; } to { left: 300dp; } }
		body { width: 100%; height: 100%; background-color: #101014; }
		#box { position: absolute; top: 40dp; left: 0dp; width: 100dp; height: 100dp; background-color: #ffffff; animation: 1s linear slide; }
	</style>
</head>
<body><div id="box"></div></body>
</rml>
`);
await wait(800);
await session.openDocument(documentPath);
await wait(500);
session.setViewport(400, 200, 1);
await wait(300);

// Whether the pixel at x is the white box, in a PNG.
const whiteAt = async (png, x) => {
	const image = await createImageBitmap(new Blob([png], { type: 'image/png' }));
	const canvas = new OffscreenCanvas(image.width, image.height);
	const context = canvas.getContext('2d');
	context.drawImage(image, 0, 0);
	return context.getImageData(x, 90, 1, 1).data[0] > 200;
};

const out = root + '/Saved/export';
await session.exportAnimation({ format: 'png', fps: 30, seconds: 1, samples: 1, background: null }, out + '/frames');
await wait(300);
const first = await host.readFile(out + '/frames/slide_0000.png');
const last = await host.readFile(out + '/frames/slide_0029.png');
expect(first && last && !(await host.exists(out + '/frames/slide_0030.png')), 'one second at 30 fps writes frames 0 to 29');
expect(await whiteAt(first, 50) && !(await whiteAt(first, 350)), 'the first frame has the box at the start');
expect(!(await whiteAt(last, 50)) && await whiteAt(last, 350), 'the last frame has it at the end');
expect(store.get().timeline === null && store.get().dialog === null, 'the canvas goes back to its live clock after');

for (const [format, magic, at] of [['mp4', 'ftyp', 4], ['gif', 'GIF8', 0]]) {
	if (!(await host.findFfmpeg())) {
		log('skip ' + format + ': no ffmpeg on the PATH');
		continue;
	}
	const target = out + '/slide.' + format;
	await session.exportAnimation({ format, fps: 30, seconds: 0.5, samples: 2, background: null }, target);
	await wait(300);
	const data = await host.readFile(target);
	expect(data && new TextDecoder().decode(data.slice(at, at + 4)) === magic, 'a ' + format.toUpperCase() + ' is encoded through ffmpeg');
}

studio.commands.runCommand('export-animation');
await wait(600);
expect(document.querySelector('.dialog[aria-label="Export Animation"]'), 'File > Export Animation asks for its choices');
await studio.capture(studio.shots + '/studio-export.png');
