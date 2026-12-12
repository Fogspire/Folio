/*
 * Sprite names and file paths: completion, renaming a sprite with F2, and updating every path that
 * names a file when it is renamed or moved in the Explorer.
 *
 * What a text names is worked out in assets.js, which Folio Studio shares.
 */

const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const assets = require("./assets.js");

const SPRITE_NAME = /^[A-Za-z_][A-Za-z0-9_-]*$/;

const forward = (file) => file.split("\\").join("/");

function languageOf(file) {
	return /\.rml$/i.test(file) ? "rml" : /\.rcss$/i.test(file) ? "rcss" : null;
}

/** Files of these extensions where a project keeps its UI. `rcss` and `examples` are the plugin's own. */
function projectFiles(root, extensions) {
	return vscode.workspace.findFiles(new vscode.RelativePattern(root, "{UI,rcss,examples}/**/*.{" + extensions + "}"));
}

/** A file's text with any unsaved edits, or null when it cannot be read. */
async function read(uri) {
	try {
		return await vscode.workspace.openTextDocument(uri);
	} catch {
		return null;
	}
}

function toRange(document, span) {
	return new vscode.Range(document.positionAt(span.from), document.positionAt(span.to));
}

function addEdits(edit, document, edits) {
	for (const entry of edits) {
		edit.replace(document.uri, toRange(document, entry), entry.text);
	}
}

/** Every document and stylesheet, with the sprites it names. */
async function spriteFiles(root) {
	const files = [];
	for (const uri of await projectFiles(root, "rml,rcss")) {
		const document = await read(uri);
		if (document) {
			const language = languageOf(uri.fsPath);
			files.push({ document, language, spans: assets.spriteSpans(document.getText(), language) });
		}
	}
	return files;
}

/** The sprites of every stylesheet a document links, through the templates it links. */
async function linkedSprites(text, file, root, seen = new Set()) {
	const sprites = [];
	for (const link of assets.linksIn(text)) {
		// `/folio/` is the plugin's own, which declares no sprites for a game to use.
		if (link.href.startsWith("/folio/")) {
			continue;
		}
		const target = link.href.startsWith("/") ? path.join(root, link.href) : path.join(path.dirname(file), link.href);
		const linked = seen.has(target.toLowerCase()) ? null : await read(vscode.Uri.file(target));
		seen.add(target.toLowerCase());
		if (!linked) {
			continue;
		}
		sprites.push(...assets.definedSprites(linked.getText(), link.template ? "rml" : "rcss", path.basename(target)));
		if (link.template) {
			sprites.push(...await linkedSprites(linked.getText(), target, root, seen));
		}
	}
	return sprites;
}

async function provideCompletion(root, document, position) {
	const text = document.getText();
	const offset = document.offsetAt(position);
	const language = languageOf(document.fileName);
	if (!root || !language) {
		return [];
	}

	let sprites;
	if (language === "rml") {
		sprites = await linkedSprites(text, document.fileName, root);
	} else {
		// A stylesheet does not say which others load beside it, so it is offered every sprite.
		sprites = (await spriteFiles(root))
			.filter((file) => file.language === "rcss" && file.document.uri.toString() !== document.uri.toString())
			.flatMap((file) => assets.definedSprites(file.document.getText(), "rcss", path.basename(file.document.fileName)));
	}
	const files = (await projectFiles(root, "rml,rcss,fsm,png,jpg,tga,ttf,otf")).map((uri) => "/" + forward(path.relative(root, uri.fsPath))).sort();

	return assets.assetItems(text, offset, language, { files, sprites }).map((entry) => {
		const item = new vscode.CompletionItem(entry.label, entry.kind === "file" ? vscode.CompletionItemKind.File : vscode.CompletionItemKind.Constant);
		const replacing = toRange(document, entry.range);
		item.range = { inserting: replacing.with(undefined, position), replacing };
		item.detail = entry.detail;
		item.sortText = (entry.preferred ? "0" : "1") + entry.label;
		return item;
	});
}

/** The sprite at a position. Throws the reason when there is none to rename, which the editor shows. */
async function renamable(root, document, position) {
	const offset = document.offsetAt(position);
	const language = languageOf(document.fileName);
	const span = language && assets.spriteSpans(document.getText(), language).find((entry) => offset >= entry.from && offset <= entry.to);
	if (!root || !span) {
		throw new Error("Only a sprite can be renamed here.");
	}
	const files = await spriteFiles(root);
	const defining = files.filter((file) => file.spans.some((entry) => entry.definition && entry.name === span.name));
	if (!defining.length) {
		throw new Error("No stylesheet in the project defines a sprite named " + span.name + ".");
	}
	for (const file of defining) {
		// Packing again would write the old name back over the stylesheet.
		const pack = file.document.fileName.replace(/\.rcss$/i, ".spritepack.json");
		if (pack !== file.document.fileName && fs.existsSync(pack)) {
			throw new Error(path.basename(file.document.fileName) + " is a packed sheet. Rename the sprite in Folio Studio's Sprites panel, then Pack.");
		}
	}
	return { span, files };
}

async function renameSprite(root, document, position, name) {
	const { span, files } = await renamable(root, document, position);
	if (!SPRITE_NAME.test(name)) {
		throw new Error("A sprite name is letters, digits, _ and -, and does not start with a digit.");
	}
	if (files.some((file) => file.spans.some((entry) => entry.definition && entry.name === name))) {
		throw new Error("There is already a sprite named " + name + ".");
	}
	const edit = new vscode.WorkspaceEdit();
	for (const file of files) {
		addEdits(edit, file.document, assets.renameSprites(file.document.getText(), file.language, new Map([[span.name, name]])));
	}
	return edit;
}

async function followMoves(root, files) {
	const edit = new vscode.WorkspaceEdit();
	const moves = files.map((file) => ({ from: forward(file.oldUri.fsPath), to: forward(file.newUri.fsPath) }));
	for (const uri of await projectFiles(root, "rml,rcss,json,fsm")) {
		const document = await read(uri);
		if (document) {
			addEdits(edit, document, assets.followMoves(document.getText(), forward(uri.fsPath), forward(root), moves, fs.existsSync));
		}
	}
	for (const move of moves) {
		const from = assets.sidecarOf(move.from);
		const to = assets.sidecarOf(move.to);
		if (from && to && fs.existsSync(from) && !moves.some((entry) => entry.from === from)) {
			edit.renameFile(vscode.Uri.file(from), vscode.Uri.file(to));
		}
	}
	return edit;
}

function register(context, rootArgument) {
	const selector = [{ language: "rml" }, { language: "rcss" }];
	context.subscriptions.push(
		vscode.languages.registerCompletionItemProvider(selector, {
			provideCompletionItems: (document, position) => provideCompletion(rootArgument(), document, position),
		}, "\"", "'", "(", "/", ":", " "),
		vscode.languages.registerRenameProvider(selector, {
			prepareRename: async (document, position) => {
				const { span } = await renamable(rootArgument(), document, position);
				return { range: toRange(document, span), placeholder: span.name };
			},
			provideRenameEdits: (document, position, name) => renameSprite(rootArgument(), document, position, name),
		}),
		vscode.workspace.onWillRenameFiles((event) => {
			const root = rootArgument();
			if (root) {
				event.waitUntil(followMoves(root, event.files));
			}
		}));
}

module.exports = { register };
