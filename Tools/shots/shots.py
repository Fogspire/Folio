#!/usr/bin/env python3
"""Renders a set of Folio screens in parallel, then lays them out to look at and diffs them against a baseline.

  shots.py UI/screens/*.rml --root .                    # every screen, one picture each
  shots.py --manifest UI/shots.json                     # screens x states x variants, from a file
  shots.py --manifest UI/shots.json --baseline Saved/FolioShots/before
  shots.py --manifest UI/shots.json --watch             # render again whenever a UI file is saved

Writes <out>/<screen>/<variant>.png, results.json, index.html and, with Pillow installed, contact.png:
one image holding every shot, or with --baseline only the changed ones as before, after and heat map.

Exits 1 when a shot failed to render, 5 under --strict when one has warnings, and with --fail-on-change 6
when a shot differs from the baseline.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import fnmatch
import glob
import html
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time

FOLIO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(FOLIO / "Tools/verify"))

import compare_images  # noqa: E402

try:
    from PIL import Image, ImageDraw
except ImportError:
    Image = None

DIAGNOSTIC = re.compile(r"^(?P<file>[^\s].*?):(?P<line>\d+):(?P<col>\d+): (?P<severity>error|warning): (?P<message>.*)$")
WATCHED = {".rml", ".rcss", ".json", ".fsm", ".terms", ".png", ".tga", ".jpg"}


class Shot:
    def __init__(self, screen: str, variant: str, document: str, args: list[str]):
        self.screen = screen
        self.variant = variant
        self.document = document
        self.args = args
        self.png: pathlib.Path | None = None
        self.exit_code = 0
        self.diagnostics: list[dict] = []
        self.seconds = 0.0
        self.change: dict | None = None

    @property
    def key(self) -> str:
        return f"{self.screen}/{self.variant}"


def find_uipreview(given: str | None) -> pathlib.Path:
    if given:
        return pathlib.Path(given)
    for name in ("bin/win64/uipreview.exe", "bin/linux/uipreview", "bin/win64/uipreview"):
        candidate = FOLIO / name
        if candidate.exists():
            return candidate
    raise SystemExit(f"error: no uipreview under {FOLIO / 'bin'}; build it or pass --uipreview")


def screen_name(document: str) -> str:
    return pathlib.PurePath(document).stem


def expand(pattern: str, root: pathlib.Path) -> list[str]:
    """A document or a glob, relative to the root. Returned relative to the root, forward slashed."""
    matches = sorted(glob.glob(str(root / pattern), recursive=True)) if any(c in pattern for c in "*?[") \
        else [str(root / pattern)]
    return [pathlib.Path(m).resolve().relative_to(root).as_posix() for m in matches]


def load_plan(arguments, root: pathlib.Path) -> list[Shot]:
    """The manifest (or the command line) as one Shot per screen and variant."""
    manifest = {}
    if arguments.manifest:
        manifest = json.loads(arguments.manifest.read_text(encoding="utf-8"))

    common = ["--size", arguments.size or manifest.get("size", "1920x1080")] + list(manifest.get("args", []))
    if arguments.strict:
        common.append("--strict")
    if arguments.exact:
        common.append("--no-font-cache")
    common += arguments.extra

    variants: dict[str, list[str]] = dict(manifest.get("variants") or {"default": []})
    for given in arguments.variant:
        name, _, flags = given.partition("=")
        variants[name] = flags.split()

    entries = list(manifest.get("screens", [])) + list(arguments.documents)
    if not entries:
        raise SystemExit("error: no screens given; pass documents or a --manifest with \"screens\"")

    shots: list[Shot] = []
    seen: set[str] = set()
    for entry in entries:
        if isinstance(entry, str):
            entry = {"document": entry}

        for document in expand(entry["document"], root):
            screen = entry.get("name") if "name" in entry and not any(c in entry["document"] for c in "*?[") \
                else screen_name(document)
            if screen in seen:
                raise SystemExit(f"error: two screens are named '{screen}'; give one a \"name\"")
            seen.add(screen)

            own = list(entry.get("args", []))
            if "keys" in entry:
                own += ["--keys", entry["keys"]]
            if "data" in entry:
                own += ["--data", entry["data"]]
            if "size" in entry:
                own += ["--size", entry["size"]]

            for variant, flags in variants.items():
                if entry.get("variants") and variant not in entry["variants"]:
                    continue
                shots.append(Shot(screen, variant, document, common + own + flags))

    if arguments.only:
        shots = [s for s in shots if fnmatch.fnmatch(s.key, arguments.only)]
    return shots


def render(shot: Shot, uipreview: pathlib.Path, root: pathlib.Path, out: pathlib.Path) -> Shot:
    shot.png = out / shot.screen / f"{shot.variant}.png"
    shot.png.parent.mkdir(parents=True, exist_ok=True)
    if shot.png.exists():
        shot.png.unlink()

    command = [str(uipreview), str(root / shot.document), "--root", str(root),
               "--screenshot", str(shot.png)] + shot.args

    started = time.perf_counter()
    result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")
    shot.seconds = time.perf_counter() - started
    shot.exit_code = result.returncode

    for line in result.stderr.splitlines():
        match = DIAGNOSTIC.match(line)
        if match:
            shot.diagnostics.append(match.groupdict())

    if not shot.png.exists():
        shot.png = None
        if not shot.diagnostics:
            shot.diagnostics.append({"file": shot.document, "line": "0", "col": "0", "severity": "error",
                                     "message": (result.stderr.strip() or "no picture written")[-400:]})
    return shot


def compare(shot: Shot, out: pathlib.Path, baseline: pathlib.Path, tolerance: int, allow: float) -> None:
    before = baseline / shot.screen / f"{shot.variant}.png"
    if not before.exists():
        shot.change = {"status": "new"}
        return
    if shot.png is None:
        shot.change = {"status": "failed"}
        return

    width, height, channels, a = compare_images.read_png(before)
    other_width, other_height, other_channels, b = compare_images.read_png(shot.png)
    if (width, height) != (other_width, other_height):
        shot.change = {"status": "resized", "before": f"{width}x{height}", "after": f"{other_width}x{other_height}"}
        return

    delta = compare_images.FDelta(compare_images.widen(a, channels), compare_images.widen(b, other_channels),
                                  width, height, tolerance)
    over = delta.over("rgba")
    percent = 100.0 * over / (width * height)
    if percent <= allow:
        shot.change = {"status": "same"}
        return

    heat = out / "diff" / shot.screen / f"{shot.variant}.png"
    heat.parent.mkdir(parents=True, exist_ok=True)
    compare_images.write_png(heat, width, height, compare_images.heat_map(delta, "rgba"))
    shot.change = {"status": "changed", "percent": round(percent, 4), "max": max(delta.max_rgb, delta.max_alpha),
                   "box": delta.bounds("rgba"), "heat": heat.relative_to(out).as_posix(),
                   "before": os.path.relpath(before, out).replace("\\", "/")}


def thumbnail(path: pathlib.Path, width: int):
    image = Image.open(path).convert("RGB")
    return image.resize((width, max(1, round(image.height * width / image.width))))


def contact_sheet(shots: list[Shot], out: pathlib.Path, baseline: pathlib.Path | None, width: int) -> pathlib.Path | None:
    """Everything on one image, which is one read for whoever looks, person or agent."""
    if Image is None:
        return None

    label = 18
    gap = 6
    if baseline:
        rows = [(s.key, [baseline / s.screen / f"{s.variant}.png", s.png, out / s.change["heat"]])
                for s in shots if s.change and s.change["status"] == "changed"]
        header = ["before", "after", "difference"]
    else:
        screens = list(dict.fromkeys(s.screen for s in shots))
        header = list(dict.fromkeys(s.variant for s in shots))
        lookup = {(s.screen, s.variant): s.png for s in shots}
        rows = [(screen, [lookup.get((screen, v)) for v in header]) for screen in screens]

    if not rows:
        return None

    cells = [[thumbnail(p, width) if p and p.exists() else None for p in paths] for _, paths in rows]
    cell_height = max((c.height for row in cells for c in row if c), default=width * 9 // 16)
    columns = len(header)
    sheet = Image.new("RGB", (columns * (width + gap) + gap, label + len(rows) * (cell_height + label + gap) + gap),
                      (24, 24, 28))
    draw = ImageDraw.Draw(sheet)

    for column, name in enumerate(header):
        draw.text((gap + column * (width + gap), 3), name, fill=(200, 200, 210))

    for row, ((name, _), images) in enumerate(zip(rows, cells)):
        y = label + row * (cell_height + label + gap)
        draw.text((gap, y + 3), name, fill=(235, 235, 240))
        for column, image in enumerate(images):
            x = gap + column * (width + gap)
            if image:
                sheet.paste(image, (x, y + label))
            else:
                draw.rectangle((x, y + label, x + width - 1, y + label + cell_height - 1), outline=(200, 60, 60))
                draw.text((x + 8, y + label + 8), "failed", fill=(220, 80, 80))

    path = out / ("contact_changed.png" if baseline else "contact.png")
    sheet.save(path)
    return path


def write_index(shots: list[Shot], out: pathlib.Path, baseline: pathlib.Path | None) -> pathlib.Path:
    parts = ["<!doctype html><meta charset=utf-8><title>Folio shots</title><style>",
             "body{background:#18181c;color:#ddd;font:13px system-ui;margin:16px}",
             "figure{display:inline-block;margin:0 12px 16px 0;vertical-align:top}",
             "img{max-width:480px;display:block;border:1px solid #333}",
             ".changed img{border-color:#e0a030}.failed{color:#e05050}.warn{color:#d0b040}</style>"]
    for screen in dict.fromkeys(s.screen for s in shots):
        parts.append(f"<h2>{html.escape(screen)}</h2>")
        for shot in (s for s in shots if s.screen == screen):
            status = shot.change["status"] if shot.change else ""
            parts.append(f"<figure class='{status}'>")
            if shot.png:
                parts.append(f"<img src='{html.escape(shot.png.relative_to(out).as_posix())}'>")
            if status == "changed":
                parts.append(f"<img src='{html.escape(shot.change['heat'])}'>")
            caption = f"{shot.variant} {status}"
            if status == "changed":
                caption += f" {shot.change['percent']}%"
            parts.append(f"<figcaption>{html.escape(caption)}")
            for d in shot.diagnostics:
                css = "failed" if d["severity"] == "error" else "warn"
                parts.append(f"<div class={css}>{html.escape(d['file'])}:{d['line']}: {html.escape(d['message'])}</div>")
            parts.append("</figcaption></figure>")
    path = out / "index.html"
    path.write_text("".join(parts), encoding="utf-8")
    return path


def run_once(arguments, root: pathlib.Path, out: pathlib.Path, uipreview: pathlib.Path) -> int:
    shots = load_plan(arguments, root)
    out.mkdir(parents=True, exist_ok=True)
    if arguments.baseline and arguments.baseline.resolve() == out.resolve():
        raise SystemExit("error: --baseline is the output directory; render into another --out")

    started = time.perf_counter()
    with concurrent.futures.ThreadPoolExecutor(max_workers=arguments.jobs) as pool:
        list(pool.map(lambda s: render(s, uipreview, root, out), shots))

    if arguments.baseline:
        for shot in shots:
            compare(shot, out, arguments.baseline, arguments.tolerance, arguments.allow)

    failed = [s for s in shots if s.png is None]
    warned = [s for s in shots if any(d["severity"] == "warning" for d in s.diagnostics)]
    changed = [s for s in shots if s.change and s.change["status"] in ("changed", "resized", "new")]

    for shot in shots:
        flag = "FAIL" if shot.png is None else "warn" if shot in warned else "ok"
        line = f"{flag:4} {shot.key}"
        if shot.change and shot.change["status"] != "same":
            line += f"  {shot.change['status']}"
            if shot.change["status"] == "changed":
                line += f" {shot.change['percent']}% box={shot.change['box']}"
        print(line)
        for d in shot.diagnostics:
            print(f"       {d['file']}:{d['line']}: {d['severity']}: {d['message']}")

    sheet = contact_sheet(shots, out, arguments.baseline, arguments.thumb)
    index = write_index(shots, out, arguments.baseline)
    results = [{"screen": s.screen, "variant": s.variant, "document": s.document, "args": s.args,
                "png": s.png.relative_to(out).as_posix() if s.png else None, "exit_code": s.exit_code,
                "seconds": round(s.seconds, 2), "diagnostics": s.diagnostics, "change": s.change} for s in shots]
    (out / "results.json").write_text(json.dumps(results, indent=1), encoding="utf-8")

    summary = f"{len(shots)} shots in {time.perf_counter() - started:.1f}s: {len(failed)} failed, {len(warned)} with warnings"
    if arguments.baseline:
        summary += f", {len(changed)} changed"
    print(summary)
    if sheet:
        print(f"contact sheet: {sheet}")
    elif arguments.baseline and not changed:
        print("contact sheet: none, nothing changed")
    else:
        print("contact sheet: install Pillow for one")
    print(f"index: {index}")

    if failed:
        return 1
    if arguments.strict and warned:
        return 5
    if arguments.fail_on_change and changed:
        return 6
    return 0


def snapshot(root: pathlib.Path, out: pathlib.Path) -> dict[str, float]:
    stamps = {}
    for directory, folders, files in os.walk(root):
        folders[:] = [f for f in folders if not f.startswith(".") and f not in ("Saved", "Intermediate", "Binaries", "build")
                      and pathlib.Path(directory, f).resolve() != out.resolve()]
        for name in files:
            if pathlib.Path(name).suffix.lower() in WATCHED:
                path = os.path.join(directory, name)
                try:
                    stamps[path] = os.stat(path).st_mtime
                except OSError:
                    pass
    return stamps


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("documents", nargs="*", help="Documents or globs, relative to the root.")
    parser.add_argument("--manifest", type=pathlib.Path, help="A shots JSON file; see Docs/screenshots.md.")
    parser.add_argument("--root", type=pathlib.Path, help="Project directory. Default: the manifest's \"root\", else the current one.")
    parser.add_argument("--out", type=pathlib.Path, help="Default <root>/Saved/FolioShots/latest.")
    parser.add_argument("--baseline", type=pathlib.Path, help="An earlier --out to diff against.")
    parser.add_argument("--variant", action="append", default=[], metavar="NAME=FLAGS",
                        help="Add a variant, e.g. hc=\"--theme high-contrast\". Repeatable.")
    parser.add_argument("--only", help="Only shots whose screen/variant matches this glob.")
    parser.add_argument("--size", help="WxH for every shot. Default the manifest's, else 1920x1080.")
    parser.add_argument("--strict", action="store_true", help="Pass --strict, and exit 5 if any shot warns.")
    parser.add_argument("--exact", action="store_true",
                        help="Skip the glyph cache, whose packing order can move a text pixel by a level between runs. Slower.")
    parser.add_argument("--tolerance", type=int, default=2, help="Per-channel difference still counted as equal.")
    parser.add_argument("--allow", type=float, default=0.0, help="Percent of pixels that may differ before a shot counts as changed.")
    parser.add_argument("--fail-on-change", action="store_true", help="Exit 6 when anything differs from the baseline.")
    parser.add_argument("--watch", action="store_true", help="Render again whenever a UI file under the root is saved.")
    parser.add_argument("--jobs", "-j", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    parser.add_argument("--thumb", type=int, default=480, help="Contact sheet cell width.")
    parser.add_argument("--uipreview", help="Path to uipreview. Default the one beside this script.")
    parser.epilog = "Flags after -- go to every uipreview run."

    argv = sys.argv[1:]
    split = argv.index("--") if "--" in argv else len(argv)
    arguments = parser.parse_args(argv[:split])
    arguments.extra = argv[split + 1:]

    if arguments.root:
        root = arguments.root.resolve()
    elif arguments.manifest:
        manifest_root = json.loads(arguments.manifest.read_text(encoding="utf-8")).get("root", ".")
        root = (arguments.manifest.parent / manifest_root).resolve()
    else:
        root = pathlib.Path.cwd().resolve()

    out = (arguments.out or root / "Saved/FolioShots/latest").resolve()
    uipreview = find_uipreview(arguments.uipreview)

    if not arguments.watch:
        return run_once(arguments, root, out, uipreview)

    stamps = snapshot(root, out)
    run_once(arguments, root, out, uipreview)
    print("watching; Ctrl+C to stop", flush=True)
    try:
        while True:
            time.sleep(0.3)
            current = snapshot(root, out)
            if current != stamps:
                # Let a save-all finish before rendering.
                time.sleep(0.2)
                stamps = snapshot(root, out)
                print(flush=True)
                run_once(arguments, root, out, uipreview)
                sys.stdout.flush()
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
