#!/usr/bin/env python3
"""Holds the preview tool and the engine to each other: where text landed, and what the pixels are.

The preview's entire value is showing what Unreal will show, so the two renderers agreeing is not a
nicety - it is the thing the preview *is*. And they have diverged before without anyone noticing:
`transform` was applied on one path and not the other for weeks, and every gradient decorator was a
white rectangle in the engine while the preview drew it correctly.

**Layout, by default.** Both sides emit the same schema, `uipreview --metrics-report` and
`folio.Metrics.Report`, and the boxes, font sizes and line positions are compared exactly. A failure
names the element rather than a pixel count.

**Pixels, with --images.** The preview draws with Slate's colour pipeline (vertex colour and art
decoded to linear, layers holding linear values, the screen blending encoded ones), so a screen
document's picture is comparable. Each document is drawn by `uipreview --screenshot` and by
`folio.Screen.Shot`, which draws it on the real game viewport over black and reads the backbuffer, and
the two are diffed per pixel against a tolerance, with a heat map beside each pair. The engine is
launched once for every document. Layer effects (box-shadow, filter, backdrop-filter, mask-image,
gradients) are what this is for: the layout comparison cannot see them.

The size and dp ratio are pinned on both, because the preview's ratio follows its viewport by default and
an unmatched ratio makes every length differ - which reads as a rendering fault rather than a settings one.
"""

from __future__ import annotations

import argparse
import json
import pathlib
import subprocess
import sys

import compare_images

SIZE = (1280, 720)
DP_RATIO = 1
SECONDS = 90


def discover_documents(root: pathlib.Path) -> list[str]:
    """Every document the project ships under UI/: a divergence only a test document provokes is one
    nobody meets. Templates are skipped, since they only load linked from a document."""
    documents = []
    for path in sorted((root / "UI").rglob("*.rml")):
        if path.read_text(encoding="utf-8-sig", errors="replace").lstrip().startswith("<rml"):
            documents.append(path.relative_to(root).as_posix())
    return documents


def run_preview(uipreview: pathlib.Path, root: pathlib.Path, document: str,
                out: pathlib.Path) -> str | None:
    arguments = [
        str(uipreview), document, "--root", str(root),
        "--size", f"{SIZE[0]}x{SIZE[1]}", "--dp-ratio", str(DP_RATIO),
        "--metrics-report", str(out),
    ]
    result = subprocess.run(arguments, capture_output=True, text=True, timeout=SECONDS, cwd=root)
    if not out.is_file():
        return f"uipreview wrote no report: {result.stdout.strip() or result.stderr.strip()}"
    return None


def run_engine(editor: pathlib.Path, uproject: pathlib.Path, document: str,
               out: pathlib.Path) -> str | None:
    # Relative to the project, because that is what the console command resolves against.
    relative = out.relative_to(uproject.parent) if out.is_absolute() else out
    arguments = [
        str(editor), str(uproject), "-game", "-windowed", "-resx=400", "-resy=300",
        "-nosplash", "-unattended",
        f"-ExecCmds=folio.Metrics.Report {document} {relative.as_posix()} "
        f"{SIZE[0]} {SIZE[1]} {DP_RATIO},quit",
        "-log=FolioCompare.log",
    ]

    try:
        subprocess.run(arguments, timeout=SECONDS, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        # The report is written before the quit, so a game that hangs on the way out still has one.
        pass

    if not out.is_file():
        return "the engine wrote no report"
    return None


def run_preview_shot(uipreview: pathlib.Path, root: pathlib.Path, document: str,
                     out: pathlib.Path) -> str | None:
    arguments = [
        str(uipreview), document, "--root", str(root),
        "--size", f"{SIZE[0]}x{SIZE[1]}", "--dp-ratio", str(DP_RATIO),
        "--no-assets-wanted", "--no-font-cache", "--screenshot", str(out),
    ]
    result = subprocess.run(arguments, capture_output=True, text=True, timeout=SECONDS, cwd=root)
    if not out.is_file():
        return f"uipreview wrote no screenshot: {result.stdout.strip() or result.stderr.strip()}"
    return None


def run_engine_shots(editor: pathlib.Path, uproject: pathlib.Path,
                     shots: list[tuple[str, pathlib.Path]]) -> None:
    """One launch for every document: each shot takes a few frames, and starting the engine takes most of a
    minute. The viewport's size is the picture's, so the window is launched at the comparison size."""
    commands = [f"folio.Screen.Shot {document} {out.relative_to(uproject.parent).as_posix()} {DP_RATIO}"
                for document, out in shots]
    commands.append("folio.Screen.QuitWhenDone")

    arguments = [
        str(editor), str(uproject), "-game", "-windowed", f"-resx={SIZE[0]}", f"-resy={SIZE[1]}",
        "-nosplash", "-unattended", "-nosound",
        "-ExecCmds=" + ",".join(commands),
        "-log=FolioCompareImages.log",
    ]

    try:
        subprocess.run(arguments, timeout=SECONDS + 10 * len(shots), stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        # Each shot is written as it is taken, so whatever finished before a hang is still compared.
        pass


def compare_shots(engine: pathlib.Path, preview: pathlib.Path, heat_map: pathlib.Path,
                  tolerance: int) -> tuple[str | None, float, str]:
    """Returns an error, the percentage of pixels past the tolerance, and a one-line summary."""
    try:
        width, height, channels, first = compare_images.read_png(engine)
        other_width, other_height, other_channels, second = compare_images.read_png(preview)
    except (compare_images.FormatError, OSError) as error:
        return str(error), 100.0, ""

    if (width, height) != (other_width, other_height):
        return (f"the engine drew {width}x{height} and the preview {other_width}x{other_height}; "
                "the window did not open at the size asked for"), 100.0, ""

    delta = compare_images.FDelta(compare_images.widen(first, channels),
                                  compare_images.widen(second, other_channels), width, height, tolerance)
    compare_images.write_png(heat_map, width, height, compare_images.heat_map(delta, "rgb"))

    percent = 100.0 * delta.over("rgb") / (width * height)
    summary = f"max {delta.max_rgb:3d}, mean {delta.mean_rgb:6.3f}, {percent:7.4f}% past {tolerance}"
    box = delta.bounds("rgb")
    if box:
        summary += f", within ({box[0]}, {box[1]}) to ({box[2]}, {box[3]})"
    return None, percent, summary


def compare_images_mode(args, editor: pathlib.Path, uproject: pathlib.Path, uipreview: pathlib.Path,
                        documents: list[str]) -> int:
    root = uproject.parent
    shots_dir = root / "Saved" / "FolioCompare" / "images"
    shots_dir.mkdir(parents=True, exist_ok=True)

    selected = [document for document in documents if not args.filter or args.filter in document]
    shots: list[tuple[str, pathlib.Path]] = []
    for document in selected:
        stem = document.replace("/", "_").replace(".rml", "")
        engine_path = shots_dir / f"{stem}.engine.png"
        engine_path.unlink(missing_ok=True)
        shots.append((document, engine_path))

    print(f"  drawing {len(shots)} document(s) in the engine ... ", end="", flush=True)
    run_engine_shots(editor, uproject, shots)
    print("done")

    failures = 0
    for document, engine_path in shots:
        stem = engine_path.name[:-len(".engine.png")]
        preview_path = shots_dir / f"{stem}.preview.png"
        preview_path.unlink(missing_ok=True)

        print(f"  {document} ... ", end="", flush=True)

        if not engine_path.is_file():
            print("FAIL the engine wrote no screenshot (see Saved/Logs/FolioCompareImages.log)")
            failures += 1
            continue

        if error := run_preview_shot(uipreview, root, document, preview_path):
            print(f"FAIL {error}")
            failures += 1
            continue

        error, percent, summary = compare_shots(engine_path, preview_path, shots_dir / f"{stem}.diff.png",
                                                args.tolerance)
        if error:
            print(f"FAIL {error}")
            failures += 1
        elif percent > args.allow:
            print(f"FAIL {summary}")
            failures += 1
        else:
            print(f"ok   {summary}")

    print("")
    print(f"Pictures and heat maps are in {shots_dir}.", flush=True)
    if failures:
        print(f"Image comparison failed: {failures} document(s) past {args.allow}% of pixels.",
              file=sys.stderr)
        return 1

    print("Image comparison passed.")
    return 0


def compare(engine: dict, preview: dict) -> list[str]:
    problems: list[str] = []

    by_path_engine = {entry["path"]: entry for entry in engine["text"]}
    by_path_preview = {entry["path"]: entry for entry in preview["text"]}

    missing = sorted(set(by_path_preview) - set(by_path_engine))
    extra = sorted(set(by_path_engine) - set(by_path_preview))
    for path in missing[:5]:
        problems.append(f"the engine has no text at {path}")
    for path in extra[:5]:
        problems.append(f"the preview has no text at {path}")

    for path in sorted(set(by_path_engine) & set(by_path_preview)):
        a, b = by_path_engine[path], by_path_preview[path]

        if a["rect"] != b["rect"]:
            problems.append(f"{path}: box {a['rect']} against {b['rect']}")

        if a["font"]["size"] != b["font"]["size"]:
            problems.append(
                f"{path}: font size {a['font']['size']} against {b['font']['size']}")

        if len(a["lines"]) != len(b["lines"]):
            problems.append(
                f"{path}: {len(a['lines'])} line(s) against {len(b['lines'])}")
            continue

        for index, (line_a, line_b) in enumerate(zip(a["lines"], b["lines"])):
            if line_a["text"] != line_b["text"]:
                problems.append(f"{path} line {index}: {line_a['text']!r} against {line_b['text']!r}")
            elif (line_a["x"], line_a["y"]) != (line_b["x"], line_b["y"]):
                problems.append(
                    f"{path} line {index}: at ({line_a['x']}, {line_a['y']}) against "
                    f"({line_b['x']}, {line_b['y']})")

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", required=True, help="path to UnrealEditor")
    parser.add_argument("--project", required=True, help="path to the .uproject")
    parser.add_argument("--uipreview", required=True, help="path to uipreview")
    parser.add_argument("documents", nargs="*",
                        help="documents relative to the project (default: every one under UI/)")
    parser.add_argument("--filter", default="", help="run only documents whose path contains this")
    parser.add_argument("--images", action="store_true",
                        help="compare the pictures rather than where text landed")
    parser.add_argument("--tolerance", type=int, default=4,
                        help="with --images: levels out of 255 a channel may differ by and still agree")
    parser.add_argument("--allow", type=float, default=0.5,
                        help="with --images: percentage of pixels allowed past the tolerance")
    args = parser.parse_args()

    editor = pathlib.Path(args.editor)
    uproject = pathlib.Path(args.project).resolve()
    uipreview = pathlib.Path(args.uipreview)
    root = uproject.parent

    for name, path in (("editor", editor), ("project", uproject), ("uipreview", uipreview)):
        if not path.is_file():
            print(f"compare_renderers: no {name} at {path}", file=sys.stderr)
            return 2

    reports = root / "Saved" / "FolioCompare"
    reports.mkdir(parents=True, exist_ok=True)

    documents = args.documents or discover_documents(root)
    if not documents:
        print(f"compare_renderers: no documents under {root / 'UI'}", file=sys.stderr)
        return 2

    if args.images:
        return compare_images_mode(args, editor, uproject, uipreview, documents)

    failures = 0
    for document in documents:
        if args.filter and args.filter not in document:
            continue

        stem = document.replace("/", "_").replace(".rml", "")
        engine_path = reports / f"{stem}.engine.json"
        preview_path = reports / f"{stem}.preview.json"
        engine_path.unlink(missing_ok=True)
        preview_path.unlink(missing_ok=True)

        print(f"  {document} ... ", end="", flush=True)

        if error := run_preview(uipreview, root, document, preview_path):
            print(f"FAIL {error}")
            failures += 1
            continue

        if error := run_engine(editor, uproject, document, engine_path):
            print(f"FAIL {error}")
            failures += 1
            continue

        engine = json.loads(engine_path.read_text(encoding="utf-8"))
        preview = json.loads(preview_path.read_text(encoding="utf-8"))

        problems = compare(engine, preview)
        if problems:
            print(f"FAIL {len(problems)} difference(s)")
            for problem in problems[:8]:
                print(f"      {problem}")
            failures += 1
        else:
            print(f"ok   {engine['totals']['text_elements']} text element(s), "
                  f"{engine['totals']['lines']} line(s) agree")

    print("")
    if failures:
        print(f"Renderer comparison failed: {failures} document(s).", file=sys.stderr)
        return 1

    print("Renderer comparison passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
