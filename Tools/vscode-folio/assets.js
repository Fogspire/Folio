// Built from Tools/studio/app/src/edit/assets.ts by npm run build:vscode. Edit that file instead.
"use strict";
var __defProp = Object.defineProperty;
var __getOwnPropDesc = Object.getOwnPropertyDescriptor;
var __getOwnPropNames = Object.getOwnPropertyNames;
var __hasOwnProp = Object.prototype.hasOwnProperty;
var __export = (target, all) => {
  for (var name in all)
    __defProp(target, name, { get: all[name], enumerable: true });
};
var __copyProps = (to, from, except, desc) => {
  if (from && typeof from === "object" || typeof from === "function") {
    for (let key of __getOwnPropNames(from))
      if (!__hasOwnProp.call(to, key) && key !== except)
        __defProp(to, key, { get: () => from[key], enumerable: !(desc = __getOwnPropDesc(from, key)) || desc.enumerable });
  }
  return to;
};
var __toCommonJS = (mod) => __copyProps(__defProp({}, "__esModule", { value: true }), mod);

// app/src/edit/assets.ts
var assets_exports = {};
__export(assets_exports, {
  IMAGE_FILES: () => IMAGE_FILES,
  applyEdits: () => applyEdits,
  assetItems: () => assetItems,
  definedSprites: () => definedSprites,
  followMoves: () => followMoves,
  linksIn: () => linksIn,
  namesFiles: () => namesFiles,
  renameSprites: () => renameSprites,
  sidecarOf: () => sidecarOf,
  spriteSpans: () => spriteSpans
});
module.exports = __toCommonJS(assets_exports);

// app/src/edit/rcss.ts
function applyEdits(text, edits) {
  let out = text;
  for (const edit of [...edits].sort((a, b) => b.from - a.from || b.to - a.to)) out = out.slice(0, edit.from) + edit.text + out.slice(edit.to);
  return out;
}
function scanSkippable(text, index) {
  if (text.startsWith("/*", index)) {
    const end = text.indexOf("*/", index + 2);
    return end === -1 ? text.length : end + 2;
  }
  const quote = text[index];
  if (quote === '"' || quote === "'") {
    let at = index + 1;
    while (at < text.length && text[at] !== quote) at += text[at] === "\\" ? 2 : 1;
    return at + 1;
  }
  return index;
}
function findDeclarations(text, bodyStart, bodyEnd) {
  const declarations = [];
  let index = bodyStart;
  let start = bodyStart;
  let depth = 0;
  const take = (end, terminated) => {
    const chunk = text.slice(start, end);
    const colon = chunk.indexOf(":");
    if (colon === -1) return;
    const name = chunk.slice(0, colon).trim();
    if (!/^[-a-zA-Z][-a-zA-Z0-9]*$/.test(name)) return;
    const valueEnd = terminated ? end : start + chunk.replace(/\s+$/, "").length;
    declarations.push({
      name,
      value: text.slice(start + colon + 1, valueEnd).trim(),
      valueStart: start + colon + 1,
      valueEnd,
      start: start + /^\s*/.exec(chunk)[0].length,
      end: terminated ? end + 1 : valueEnd
    });
  };
  while (index < bodyEnd) {
    const skipped = scanSkippable(text, index);
    if (skipped !== index) {
      if (text.slice(start, index).trim() === "") start = skipped;
      index = skipped;
      continue;
    }
    const character = text[index];
    if (character === "{") depth += 1;
    else if (character === "}") depth -= 1;
    else if (character === ";" && depth === 0) {
      take(index, true);
      start = index + 1;
    }
    index += 1;
  }
  if (text.slice(start, bodyEnd).trim() !== "") take(bodyEnd, false);
  return declarations;
}

// app/src/edit/rml.ts
var RAW_CONTENT = /* @__PURE__ */ new Set(["style", "script", "text"]);
function parseRml(text) {
  const roots = [];
  const stack = [];
  const styles = [];
  let index = 0;
  const markText = (from, to) => {
    const parent = stack[stack.length - 1];
    if (parent && !parent.hasText && text.slice(from, to).trim() !== "") parent.hasText = true;
  };
  while (index < text.length) {
    const open = text.indexOf("<", index);
    if (open === -1) {
      markText(index, text.length);
      break;
    }
    markText(index, open);
    if (text.startsWith("<!--", open)) {
      const end = text.indexOf("-->", open + 4);
      index = end === -1 ? text.length : end + 3;
      continue;
    }
    if (text[open + 1] === "!" || text[open + 1] === "?") {
      const end = text.indexOf(">", open);
      index = end === -1 ? text.length : end + 1;
      continue;
    }
    if (text[open + 1] === "/") {
      const end = text.indexOf(">", open);
      const tag = text.slice(open + 2, end === -1 ? text.length : end).trim().toLowerCase();
      for (let depth = stack.length - 1; depth >= 0; depth--) {
        if (stack[depth].tag !== tag) continue;
        for (let closing = stack.length - 1; closing > depth; closing--) {
          stack[closing].closeStart = open;
          stack[closing].end = open;
        }
        stack[depth].closeStart = open;
        stack[depth].end = end === -1 ? text.length : end + 1;
        stack.length = depth;
        break;
      }
      index = end === -1 ? text.length : end + 1;
      continue;
    }
    const nameMatch = /^[A-Za-z_][\w:.-]*/.exec(text.slice(open + 1, open + 80));
    if (!nameMatch) {
      markText(open, open + 1);
      index = open + 1;
      continue;
    }
    const element = {
      tag: nameMatch[0].toLowerCase(),
      start: open,
      end: text.length,
      openEnd: text.length,
      closeStart: text.length,
      selfClosing: false,
      attributes: [],
      children: [],
      parent: stack[stack.length - 1] ?? null,
      hasText: false
    };
    let at = open + 1 + nameMatch[0].length;
    for (; ; ) {
      while (at < text.length && /\s/.test(text[at])) at++;
      if (at >= text.length) break;
      if (text[at] === ">") {
        at += 1;
        break;
      }
      if (text[at] === "/" && text[at + 1] === ">") {
        element.selfClosing = true;
        at += 2;
        break;
      }
      const start = at;
      while (at < text.length && !/[\s=>]/.test(text[at]) && !(text[at] === "/" && text[at + 1] === ">")) at++;
      const name = text.slice(start, at);
      if (!name) {
        at += 1;
        continue;
      }
      let lookahead = at;
      while (lookahead < text.length && /\s/.test(text[lookahead])) lookahead++;
      if (text[lookahead] !== "=") {
        element.attributes.push({ name, value: "", start, end: at, valueStart: at, valueEnd: at });
        continue;
      }
      at = lookahead + 1;
      while (at < text.length && /\s/.test(text[at])) at++;
      const quote = text[at];
      if (quote === '"' || quote === "'") {
        const close = text.indexOf(quote, at + 1);
        const valueEnd = close === -1 ? text.length : close;
        element.attributes.push({ name, value: text.slice(at + 1, valueEnd), start, end: Math.min(text.length, valueEnd + 1), valueStart: at + 1, valueEnd });
        at = Math.min(text.length, valueEnd + 1);
      } else {
        const valueStart = at;
        while (at < text.length && !/[\s>]/.test(text[at])) at++;
        element.attributes.push({ name, value: text.slice(valueStart, at), start, end: at, valueStart, valueEnd: at });
      }
    }
    element.openEnd = at;
    (element.parent ? element.parent.children : roots).push(element);
    if (element.selfClosing) {
      element.closeStart = at;
      element.end = at;
      index = at;
      continue;
    }
    if (RAW_CONTENT.has(element.tag)) {
      const close = new RegExp(`</${element.tag}\\s*>`, "i").exec(text.slice(at));
      const closeStart = close ? at + close.index : text.length;
      element.closeStart = closeStart;
      element.end = close ? closeStart + close[0].length : text.length;
      element.hasText = text.slice(at, closeStart).trim() !== "";
      if (element.tag === "style") styles.push({ from: at, to: closeStart });
      index = element.end;
      continue;
    }
    stack.push(element);
    index = at;
  }
  const find = (elements, tag) => {
    for (const element of elements) {
      if (element.tag === tag) return element;
      const inner = find(element.children, tag);
      if (inner) return inner;
    }
    return null;
  };
  return { roots, head: find(roots, "head"), body: find(roots, "body"), styles };
}

// app/src/lang/context.ts
var NAME = /[-\w:.]/;
var WORD = /[-\w]/;
function wordAt(text, offset, pattern = WORD, from = 0, to = text.length) {
  let start = offset;
  while (start > from && pattern.test(text[start - 1])) start--;
  let end = offset;
  while (end < to && pattern.test(text[end])) end++;
  return { from: start, to: end };
}
var RAW = /* @__PURE__ */ new Set(["style", "script", "text"]);
var EXPRESSION_ATTRIBUTE = /^data-(?:text|value|checked|if|visible|rml|attr-[\w-]+|attrif-[\w-]+|class-[\w-]+|style-[\w-]+|alias-[\w-]+)$/;
function scopeOf(element, includeOwnLoop = true) {
  var _a, _b;
  const chain = [];
  for (let at = element; at; at = at.parent) chain.unshift(at);
  const scope = { model: null, aliases: [] };
  for (const entry of chain) {
    const model = (_a = entry.attributes.find((attribute) => attribute.name === "data-model")) == null ? void 0 : _a.value;
    if (model) {
      scope.model = model;
      scope.aliases = [];
    }
    const loop = (_b = entry.attributes.find((attribute) => attribute.name === "data-for")) == null ? void 0 : _b.value;
    if (loop !== void 0 && (includeOwnLoop || entry !== element)) scope.aliases.push(...loopAliases(loop));
    for (const attribute of entry.attributes) {
      if (attribute.name.startsWith("data-alias-")) scope.aliases.push({ name: attribute.name.slice("data-alias-".length), path: pathOf(attribute.value) });
    }
  }
  return scope;
}
function loopAliases(loop) {
  const [left, right] = loop.includes(":") ? loop.split(":") : ["", loop];
  const names = left.split(",").map((part) => part.trim()).filter(Boolean);
  const path = pathOf(right);
  return [{ name: names[0] ?? "it", path }, { name: names[1] ?? "it_index", path: [] }];
}
function pathOf(expression) {
  const match = /[A-Za-z_]\w*(?:\s*\.\s*[A-Za-z_]\w*)*/.exec(expression);
  return match ? match[0].split(".").map((part) => part.trim()) : [];
}
function expressionAt(text, start, offset) {
  const before = text.slice(start, offset).replace(/'[^']*'|"[^"]*"/g, (literal) => " ".repeat(literal.length));
  const match = /((?:[A-Za-z_]\w*\s*\.\s*)*)[A-Za-z_]?\w*$/.exec(before);
  const path = match[1].split(".").map((part) => part.trim()).filter(Boolean);
  const piped = !path.length && /\|\s*$/.test(before.slice(0, match.index));
  return { path, piped };
}
function classify(text, offset, language) {
  if (language === "rcss") return { kind: "rcss", inline: false, context: classifyRcss(text, offset, 0, text.length) };
  return classifyRml(text, offset);
}
function classifyRml(text, offset) {
  let index = 0;
  let open = null;
  const stack = [];
  const elementScope = (includeOwnLoop) => {
    const document = parseRml(text);
    let found = null;
    const search = (elements) => {
      for (const element of elements) {
        if (offset > element.start && offset <= element.end) {
          found = element;
          search(element.children);
          return;
        }
      }
    };
    search(document.roots);
    return scopeOf(found, includeOwnLoop);
  };
  while (index < offset) {
    if (!open) {
      if (text.startsWith("<!--", index)) {
        const end = text.indexOf("-->", index + 4);
        if (end === -1 || end + 3 > offset) return { kind: "none" };
        index = end + 3;
        continue;
      }
      if (text.startsWith("{{", index)) {
        const end = text.indexOf("}}", index + 2);
        if (end === -1 || end >= offset) {
          const word = wordAt(text, offset, /\w/);
          const { path, piped } = expressionAt(text, index + 2, offset);
          return { kind: "expression", source: "text", tag: stack[stack.length - 1] ?? "", attribute: null, expressionStart: index + 2, word, prefix: text.slice(word.from, offset), path, piped, scope: elementScope(true) };
        }
        index = end + 2;
        continue;
      }
      if (text[index] === "<") {
        if (text[index + 1] === "/") {
          const end = text.indexOf(">", index);
          if (end === -1 || end >= offset) {
            const word = wordAt(text, offset, NAME, index + 2);
            return { kind: "tag", word, prefix: text.slice(word.from, offset), closing: true, open: [...stack] };
          }
          const tag = text.slice(index + 2, end).trim().toLowerCase();
          const at2 = stack.lastIndexOf(tag);
          if (at2 !== -1) stack.length = at2;
          index = end + 1;
          continue;
        }
        if (text[index + 1] === "!" || text[index + 1] === "?") {
          const end = text.indexOf(">", index);
          if (end === -1 || end >= offset) return { kind: "none" };
          index = end + 1;
          continue;
        }
        const name2 = /^[A-Za-z_][\w:.-]*/.exec(text.slice(index + 1, index + 80));
        if (index + 1 === offset || name2 && index + 1 + name2[0].length >= offset) {
          const word = wordAt(text, offset, NAME, index + 1);
          return { kind: "tag", word, prefix: text.slice(word.from, offset), closing: false, open: [...stack] };
        }
        if (!name2) {
          index += 1;
          continue;
        }
        open = { tag: name2[0].toLowerCase(), start: index, attributes: [] };
        index += 1 + name2[0].length;
        continue;
      }
      index += 1;
      continue;
    }
    const character = text[index];
    if (character === ">" || character === "/" && text[index + 1] === ">") {
      const selfClosing = character === "/";
      index += selfClosing ? 2 : 1;
      const tag = open.tag;
      open = null;
      if (selfClosing) continue;
      if (RAW.has(tag)) {
        const close2 = new RegExp(`</${tag}\\s*>`, "i").exec(text.slice(index));
        const closeStart = close2 ? index + close2.index : text.length;
        if (closeStart >= offset) {
          if (tag === "style") return { kind: "rcss", inline: false, context: classifyRcss(text, offset, index, closeStart) };
          return { kind: "none" };
        }
        index = closeStart + close2[0].length;
        continue;
      }
      stack.push(tag);
      continue;
    }
    if (/\s/.test(character)) {
      index += 1;
      continue;
    }
    const nameStart = index;
    while (index < text.length && !/[\s=>]/.test(text[index]) && !(text[index] === "/" && text[index + 1] === ">")) index++;
    const name = text.slice(nameStart, index);
    if (!name) {
      index += 1;
      continue;
    }
    if (index >= offset) {
      const word = wordAt(text, offset, NAME, nameStart);
      return { kind: "attribute", tag: open.tag, word, prefix: text.slice(word.from, offset), present: open.attributes };
    }
    open.attributes.push(name);
    let at = index;
    while (at < text.length && /\s/.test(text[at])) at++;
    if (text[at] !== "=") continue;
    at += 1;
    while (at < text.length && /\s/.test(text[at])) at++;
    const quote = text[at];
    if (quote !== '"' && quote !== "'") {
      index = at;
      continue;
    }
    const valueStart = at + 1;
    const close = text.indexOf(quote, valueStart);
    const valueEnd = close === -1 ? text.length : close;
    if (valueEnd >= offset && valueStart <= offset) return classifyValue(text, offset, open.tag, name, valueStart, valueEnd, elementScope);
    index = Math.min(text.length, valueEnd + 1);
  }
  if (open) {
    return { kind: "attribute", tag: open.tag, word: { from: offset, to: offset }, prefix: "", present: open.attributes };
  }
  return { kind: "none" };
}
function classifyValue(text, offset, tag, attribute, valueStart, valueEnd, elementScope) {
  if (attribute === "style") return { kind: "rcss", inline: true, context: classifyRcss(text, offset, valueStart, valueEnd, true) };
  const event = attribute.startsWith("data-event-");
  const loop = attribute === "data-for";
  if (event || loop || EXPRESSION_ATTRIBUTE.test(attribute)) {
    let start = valueStart;
    if (loop) {
      const colon = text.indexOf(":", valueStart);
      if (colon !== -1 && colon < valueEnd) {
        if (offset <= colon) return { kind: "none" };
        start = colon + 1;
      }
    }
    const word2 = wordAt(text, offset, /\w/, valueStart, valueEnd);
    const { path, piped } = expressionAt(text, start, offset);
    return {
      kind: "expression",
      source: event ? "event" : loop ? "loop" : "attribute",
      tag,
      attribute,
      expressionStart: start,
      word: word2,
      prefix: text.slice(word2.from, offset),
      path,
      piped,
      scope: elementScope(!loop)
    };
  }
  const word = attribute === "class" ? wordAt(text, offset, WORD, valueStart, valueEnd) : { from: valueStart, to: valueEnd };
  return { kind: "value", tag, attribute, word, prefix: text.slice(word.from, offset), valueStart, valueEnd, scope: elementScope(true) };
}
function skip(text, index) {
  if (text.startsWith("/*", index)) {
    const end = text.indexOf("*/", index + 2);
    return end === -1 ? text.length : end + 2;
  }
  const quote = text[index];
  if (quote === '"' || quote === "'") {
    let at = index + 1;
    while (at < text.length && text[at] !== quote) at += text[at] === "\\" ? 2 : 1;
    return at + 1;
  }
  return index;
}
function classifyRcss(text, offset, from, to, inline = false) {
  var _a, _b;
  const blocks = inline ? [{ kind: "body", atRule: null }] : [];
  let statementStart = from;
  let present = [];
  let index = from;
  while (index < offset) {
    const skipped = skip(text, index);
    if (skipped !== index) {
      if (skipped > offset) return { kind: "none" };
      if (text.slice(statementStart, index).trim() === "") statementStart = skipped;
      index = skipped;
      continue;
    }
    const character = text[index];
    if (character === "{") {
      const prelude = text.slice(statementStart, index).trim();
      const outer = ((_a = blocks[blocks.length - 1]) == null ? void 0 : _a.kind) ?? "rules";
      const atRule = ((_b = /^@[\w-]+/.exec(prelude)) == null ? void 0 : _b[0]) ?? null;
      let kind = "body";
      if (atRule === "@media" || atRule === "@supports") kind = "rules";
      else if (atRule === "@keyframes") kind = "keyframes";
      else if (atRule) kind = "at-body";
      else if (outer === "keyframes") kind = "body";
      blocks.push({ kind, atRule: atRule ?? (outer === "keyframes" ? "@keyframes" : null) });
      present = [];
      statementStart = index + 1;
    } else if (character === "}") {
      blocks.pop();
      statementStart = index + 1;
    } else if (character === ";") {
      const name = /^\s*([-\w]+)\s*:/.exec(text.slice(statementStart, index));
      if (name) present.push(name[1]);
      statementStart = index + 1;
    }
    index += 1;
  }
  const block = blocks[blocks.length - 1] ?? { kind: "rules", atRule: null };
  const statement = text.slice(statementStart, offset);
  const word = wordAt(text, offset, WORD, from, to);
  const prefix = text.slice(word.from, offset);
  if (block.kind === "rules" || block.kind === "keyframes") {
    const selectorWord = wordAt(text, offset, /[-\w.#]/, from, to);
    return { kind: "selector", word: selectorWord, prefix: text.slice(selectorWord.from, offset) };
  }
  const colon = statement.indexOf(":");
  if (colon === -1) return { kind: "property", word, prefix, atRule: block.atRule, present };
  const property = statement.slice(0, colon).trim();
  const valueStart = statementStart + colon + 1;
  return { kind: "value", property, word, prefix, valueStart, fn: enclosingFunction(text.slice(valueStart, offset)), atRule: block.atRule };
}
function enclosingFunction(value) {
  var _a;
  let depth = 0;
  for (let at = value.length - 1; at >= 0; at--) {
    if (value[at] === ")") depth++;
    else if (value[at] === "(") {
      if (depth === 0) return ((_a = /([-\w]+)\s*$/.exec(value.slice(0, at))) == null ? void 0 : _a[1]) ?? null;
      depth--;
    }
  }
  return null;
}

// app/src/paths.ts
function dirname(path) {
  const index = path.lastIndexOf("/");
  return index <= 0 ? path.slice(0, index + 1) : path.slice(0, index);
}
function basename(path) {
  return path.slice(path.lastIndexOf("/") + 1);
}
function extension(path) {
  const name = basename(path);
  const index = name.lastIndexOf(".");
  return index <= 0 ? "" : name.slice(index).toLowerCase();
}
function stem(path) {
  const name = basename(path);
  const index = name.lastIndexOf(".");
  return index <= 0 ? name : name.slice(0, index);
}
function join(...parts) {
  return parts.filter((part) => part !== "").map((part, index) => index === 0 ? part.replace(/\/+$/, "") : part.replace(/^\/+|\/+$/g, "")).join("/");
}
function isUnder(directory, path) {
  const a = directory.toLowerCase().replace(/\/+$/, "");
  const b = path.toLowerCase();
  return b === a || b.startsWith(a + "/");
}
function relativeTo(directory, path) {
  return path.slice(directory.replace(/\/+$/, "").length + 1);
}

// app/src/edit/assets.ts
var IMAGE_FILES = [".png", ".jpg", ".tga"];
var FONT_FILES = [".ttf", ".otf"];
var PACK_SUFFIX = ".spritepack.json";
var NAMING_FILES = [".rml", ".rcss", ".json", ".fsm"];
function namesFiles(path) {
  return NAMING_FILES.includes(extension(path));
}
function flatten(elements) {
  return elements.flatMap((element) => [element, ...flatten(element.children)]);
}
function blankComments(text) {
  return text.replace(/\/\*[\s\S]*?(?:\*\/|$)/g, (comment) => " ".repeat(comment.length));
}
function sheetSprites(text, range, out) {
  const sheet = blankComments(text.slice(range.from, range.to));
  for (const block of sheet.matchAll(/@spritesheet\s+([-\w]+)\s*\{([^{}]*)\}/g)) {
    const bodyStart = range.from + block.index + block[0].length - 1 - block[2].length;
    for (const declaration of findDeclarations(text, bodyStart, bodyStart + block[2].length)) {
      if (declaration.name === "src" || declaration.name === "resolution") continue;
      const from = text.indexOf(declaration.name, declaration.start);
      out.push({ name: declaration.name, from, to: from + declaration.name.length, definition: true, sheet: block[1], rect: declaration.value });
    }
  }
  for (const call of sheet.matchAll(/(?<![-\w])(image|ninepatch|tiled-[a-z]+)\(([^()]*)\)/g)) {
    const argumentsStart = range.from + call.index + call[1].length + 1;
    for (const word of call[2].matchAll(/[^\s,"']+/g)) {
      if (!/^[A-Za-z_][-\w]*$/.test(word[0])) continue;
      const from = argumentsStart + word.index;
      out.push({ name: word[0], from, to: from + word[0].length, definition: false });
    }
  }
}
function spriteSpans(text, language, ranges) {
  const out = [];
  if (language === "rcss") {
    for (const range of ranges ?? [{ from: 0, to: text.length }]) sheetSprites(text, range, out);
    return out;
  }
  const document = parseRml(text);
  for (const range of document.styles) sheetSprites(text, range, out);
  for (const element of flatten(document.roots)) {
    for (const attribute of element.attributes) {
      if (attribute.name === "style") sheetSprites(text, { from: attribute.valueStart, to: attribute.valueEnd }, out);
      else if (attribute.name === "sprite") out.push({ name: attribute.value, from: attribute.valueStart, to: attribute.valueEnd, definition: false });
      else if (attribute.name === "data-attr-sprite") {
        for (const literal of text.slice(attribute.valueStart, attribute.valueEnd).matchAll(/'([-\w]+)'/g)) {
          const from = attribute.valueStart + literal.index + 1;
          out.push({ name: literal[1], from, to: from + literal[1].length, definition: false });
        }
      }
    }
  }
  return out;
}
function renameSprites(text, language, names, definitions = true) {
  return spriteSpans(text, language).filter((span) => names.has(span.name) && (definitions || !span.definition)).map((span) => ({ from: span.from, to: span.to, text: names.get(span.name) }));
}
function same(a, b) {
  return a.toLowerCase() === b.toLowerCase();
}
function tidy(path) {
  const parts = [];
  for (const part of path.split("/")) {
    if (part === ".") continue;
    if (part !== "..") parts.push(part);
    else if (parts.length < 2) return null;
    else parts.pop();
  }
  return parts.join("/");
}
function relativeFrom(directory, path) {
  const from = directory.split("/");
  const to = path.split("/");
  let shared = 0;
  while (shared < from.length && shared < to.length - 1 && same(from[shared], to[shared])) shared++;
  return [...from.slice(shared).map(() => ".."), ...to.slice(shared)].join("/");
}
function movedTo(path, moves) {
  const move = moves.find((entry) => isUnder(entry.from, path));
  return move ? move.to + path.slice(move.from.length) : null;
}
var PATH = /[^"'(),;<>{}\r\n:=]{1,260}?\.(?:rml|rcss|fsm|ramp|json|terms|png|jpg|tga|svg|ttf|otf)(?![-\w.])/gi;
function pathsIn(text, rml) {
  let ranges = [{ from: 0, to: text.length }];
  if (rml) {
    const document = parseRml(text);
    ranges = [...document.styles, ...flatten(document.roots).flatMap((element) => element.attributes.map((attribute) => ({ from: attribute.valueStart, to: attribute.valueEnd })))];
  }
  const out = [];
  for (const range of ranges) {
    for (const match of text.slice(range.from, range.to).matchAll(PATH)) {
      const to = range.from + match.index + match[0].length;
      const whole = to - match[0].trimStart().length;
      if (text.startsWith("//", whole)) continue;
      const word = to - /\S+$/.exec(match[0])[0].length;
      out.push(word === whole ? [{ from: whole, to }] : [{ from: whole, to }, { from: word, to }]);
    }
  }
  return out;
}
function followMoves(text, path, root, moves, exists) {
  const here = movedTo(path, moves) ?? path;
  const pack = path.toLowerCase().endsWith(PACK_SUFFIX);
  const relative = pack || extension(path) !== ".json";
  const edits = [];
  for (const readings of pathsIn(text, extension(path) === ".rml")) {
    for (const span of readings) {
      const written = text.slice(span.from, span.to);
      const rooted = written.startsWith("/");
      if (!rooted && !relative) continue;
      const target = tidy(rooted ? join(root, written) : dirname(path) + "/" + written);
      if (!target) continue;
      const moved = movedTo(target, moves);
      if (!moved && (rooted || same(dirname(here), dirname(path)) || !exists(target))) continue;
      const now = moved ?? target;
      if (rooted && !isUnder(root, now)) break;
      const next = rooted ? "/" + relativeTo(root, now) : relativeFrom(dirname(here), now);
      if (next !== written) edits.push({ from: span.from, to: span.to, text: next });
      break;
    }
  }
  if (pack) edits.push(...followFrames(text, path, here, moves));
  return edits;
}
function followFrames(text, path, here, moves) {
  const frames = /"frames"\s*:\s*"([^"]*)"/.exec(text);
  const folder = frames && tidy(/^([A-Za-z]:)?\//.test(frames[1]) ? frames[1] : dirname(path) + "/" + frames[1]);
  if (!frames || !folder) return [];
  const edits = [];
  const movedFolder = movedTo(folder, moves) ?? folder;
  if (!same(movedFolder, folder) || !same(dirname(here), dirname(path))) {
    const from = frames.index + frames[0].length - 1 - frames[1].length;
    if (!/^([A-Za-z]:)?\//.test(frames[1])) edits.push({ from, to: from + frames[1].length, text: relativeFrom(dirname(here), movedFolder + "/x").replace(/\/?x$/, "") || "." });
  }
  for (const match of text.matchAll(/"file"\s*:\s*"([^"]*)"/g)) {
    const moved = moves.find((move) => same(move.from, folder + "/" + match[1] + ".png"));
    if (!moved || !same(dirname(moved.to), folder)) continue;
    const from = match.index + match[0].length - 1 - match[1].length;
    edits.push({ from, to: from + match[1].length, text: stem(moved.to) });
  }
  return edits;
}
function sidecarOf(path) {
  return /\.msdf\.png$/i.test(path) ? path.slice(0, -".png".length) : null;
}
function linksIn(text) {
  return flatten(parseRml(text).roots).filter((element) => element.tag === "link").flatMap((element) => {
    const value = (name) => {
      var _a;
      return (_a = element.attributes.find((attribute) => attribute.name === name)) == null ? void 0 : _a.value;
    };
    const href = value("href");
    return href ? [{ href, template: value("type") === "text/template" }] : [];
  });
}
function definedSprites(text, language, from, ranges) {
  return spriteSpans(text, language, ranges).filter((span) => span.definition).map((span) => ({ name: span.name, from, rect: span.rect }));
}
var SHIPPED = ["/folio/folio.rcss", "/folio/lib/lib.rml"];
function assetItems(text, offset, language, source) {
  const context = classify(text, offset, language);
  let range;
  let wanted = [];
  let sprites = false;
  if (context.kind === "value") {
    range = { from: context.valueStart, to: context.valueEnd };
    if (context.attribute === "sprite") sprites = true;
    else if (context.attribute === "src") wanted = IMAGE_FILES;
    else if (context.attribute === "href") wanted = [".rcss", ".rml"];
    else if (context.attribute === "folio-machine") wanted = [".fsm"];
  } else if (context.kind === "rcss" && context.context.kind === "value") {
    const { atRule, property, fn, valueStart } = context.context;
    let from = offset;
    while (from > valueStart && !/[\s"'(),;]/.test(text[from - 1])) from--;
    let to = offset;
    while (to < text.length && !/[\s"'(),;{}<>]/.test(text[to])) to++;
    range = { from, to };
    if (atRule === "@spritesheet") wanted = property === "src" ? IMAGE_FILES : [];
    else if (atRule === "@font-face") wanted = property === "src" && fn === "url" ? FONT_FILES : [];
    else if (fn === "ninepatch") sprites = true;
    else if (fn === "image" || (fn == null ? void 0 : fn.startsWith("tiled-"))) {
      sprites = true;
      wanted = IMAGE_FILES;
    } else if (fn === "fill-image") wanted = IMAGE_FILES;
  } else {
    return [];
  }
  const items = /* @__PURE__ */ new Map();
  if (sprites) {
    const own = definedSprites(text, language, "this file");
    for (const [list, preferred] of [[own, true], [source.sprites, language === "rml"]]) {
      for (const sprite of list) {
        if (!items.has(sprite.name)) items.set(sprite.name, { label: sprite.name, kind: "sprite", range, detail: [sprite.from, sprite.rect].filter(Boolean).join("  "), preferred });
      }
    }
  }
  const files = wanted.includes(".rcss") ? [...SHIPPED, ...source.files] : source.files;
  for (const file of files) if (wanted.includes(extension(file)) && !items.has(file)) items.set(file, { label: file, kind: "file", range, preferred: false });
  return [...items.values()];
}
// Annotate the CommonJS export names for ESM import in node:
0 && (module.exports = {
  IMAGE_FILES,
  applyEdits,
  assetItems,
  definedSprites,
  followMoves,
  linksIn,
  namesFiles,
  renameSprites,
  sidecarOf,
  spriteSpans
});
