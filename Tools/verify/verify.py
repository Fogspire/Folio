#!/usr/bin/env python3
"""Runs the Folio verification harness.

Three things, in order of how much they catch:

Parity. The HLSL and GLSL field shaders must agree, or the editor and the preview tool disagree about
text in a way no screenshot comparison would reveal.

Layout. Every test and example document is rendered under --strict and its text metrics written out.
Given a baseline, the reports are compared numerically: a moved line break is the symptom of an advance
that changed, which is the regression this system is most likely to cause and the least likely to be
noticed by eye.

Images. Screenshots of the scale, weight and typography documents. These are for a person to look at -
the distance field case is about how text reads at 8x magnification and at 10dp, and neither is a number.

Only a few shots are held to a committed reference, pixel for pixel within a driver's rounding. Comparing
against the engine is compare_renderers.sh --images.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import re
import shutil
import subprocess
import sys

# The dp ratio is pinned rather than derived from the window. A window larger than the display is
# silently clamped, so an unpinned run reports whatever ratio the desktop happened to allow and two
# machines would never agree.
# Spelled without a trailing .0 because that is what the harness has always written, and a
# baseline directory recorded before this was ported still has to compare against a new run.
RATIOS = ("1", "2")

SHOTS = (
    ("scale.rml", "1920x1080", "1"),
    ("weights.rml", "1920x1080", "1"),
    ("typography.rml", "1920x1080", "1"),
    ("typography.rml", "1920x1080", "2"),
    ("shaping.rml", "1280x820", "1"),
    ("borders.rml", "1000x620", "1"),
    ("effects.rml", "1920x1080", "1"),
    ("effect_edges.rml", "800x480", "1"),
    ("vector_stack.rml", "600x400", "1"),
    ("outside_blur.rml", "700x460", "1"),
    ("vector_strokes.rml", "620x700", "1"),
    ("textured_text.rml", "620x480", "1"),
    ("shader_decorator.rml", "640x620", "1"),
    ("path_edges.rml", "1340x700", "2"),
    ("path_paint.rml", "700x560", "1"),
    ("box_transform.rml", "700x520", "1"),
    ("shadow_clip.rml", "580x540", "1"),
    ("path_dash.rml", "640x540", "2"),
    ("path_styles.rml", "2040x1440", "2"),
    ("scale_styles.rml", "2040x1120", "2"),
    ("bidi.rml", "1400x760", "1"),
    ("small_text.rml", "1000x300", "1"),
    ("small_text.rml", "1000x300", "2"),
    ("ramp.rml", "500x400", "1"),
)

# Typed into tests/bidi_input.rml's right-to-left field, with the value and caret (in characters)
# expected after each key. The arrows move the way they point; backspace and delete stay logical.
BIDI_INPUT_STEPS = (
    ("home", "\u05e9\u05dc\u05d5\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "0-0"),
    ("delete", "\u05dc\u05d5\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "0-0"),
    ("left", "\u05dc\u05d5\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "1-1"),
    ("left", "\u05dc\u05d5\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "2-2"),
    ("backspace", "\u05dc\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "1-1"),
    ("end", "\u05dc\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "17-17"),
    ("shift+right", "\u05dc\u05dd 123 world \u05e2\u05d5\u05dc\u05dd", "16-17"),
)

DEVICE_CASES = (("keyboard", "south"), ("mouse", "south"), ("gamepad", "south"), ("gamepad", "east"))


class Harness:
    def __init__(self, preview: pathlib.Path, out: pathlib.Path) -> None:
        self.preview = preview
        self.out = out
        self.failures: list[str] = []

    def fail(self, message: str) -> None:
        print(f"  FAIL {message}")
        self.failures.append(message)

    @staticmethod
    def ok(message: str) -> None:
        print(f"  ok   {message}")

    def run(self, arguments: list[str]) -> subprocess.CompletedProcess:
        # uipreview reports on stderr by design, so its output is captured rather than treated as a
        # failure signal. The exit code is what says whether it worked.
        return subprocess.run([str(self.preview), *arguments], capture_output=True, encoding="utf-8", errors="replace")


def read_json(path: pathlib.Path):
    return json.loads(path.read_text(encoding="utf-8"))


def laid_out_text(report: pathlib.Path) -> list[str]:
    """Text of every element the report says was laid out.

    The metrics report only lists line boxes for text that was laid out, so an element hidden by a class
    rule or by data-if has none - which is what makes visibility checkable without comparing images.
    """
    parsed = read_json(report)
    return [entry["text"] for entry in parsed.get("text", []) if entry.get("lines")]


def all_lines(report_data) -> list[str]:
    return [line["text"] for entry in report_data.get("text", []) for line in entry.get("lines", [])]


def main() -> int:
    # Hebrew and Arabic reach the console in failure messages, which a Windows code page cannot print.
    sys.stdout.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", help="the Folio repository root")
    parser.add_argument("--out", help="where reports and screenshots are written")
    parser.add_argument("--baseline",
                        help="a previous --out directory; metrics reports are compared against it and "
                             "differences listed. Without it the run only records")
    parser.add_argument("--skip-shader-parity", action="store_true")
    parser.add_argument("--update-references", action="store_true",
                        help="copy each screenshot that has a reference over it; read the images before committing them")
    parser.add_argument("--visual-tests", action="store_true",
                        help="also run RmlUi's own visual test suite. Off by default: 109 documents take "
                             "longer than the rest of the harness put together")
    args = parser.parse_args()

    repo = pathlib.Path(args.repo).resolve() if args.repo else pathlib.Path(__file__).resolve().parents[2]
    candidates = [repo / "bin/win64/uipreview.exe", repo / "bin/win64/uipreview", repo / "bin/linux/uipreview",
                  repo / "bin/mac/uipreview"]
    preview = next((path for path in candidates if path.is_file()), candidates[0])
    if not preview.is_file():
        print(f"verify: {preview} not found. Run scripts/build.sh first.", file=sys.stderr)
        return 1

    out = pathlib.Path(args.out).resolve() if args.out else repo / "build/verify"
    out.mkdir(parents=True, exist_ok=True)

    harness = Harness(preview, out)
    tests_dir = repo / "Tools/uipreview/tests"
    # The examples are documents a game copies, so a regression in one is inherited rather
    # than contained. They are checked alongside the fixtures for that reason.
    document_dirs = [tests_dir, repo / "examples"]

    # What a document needs beyond the defaults, and what it is supposed to do. missing_assets.rml
    # exists to be caught, so a clean exit from it would mean the sprite checks had stopped working.
    hud_json = str(tests_dir / "hud.json")
    motion_json = str(tests_dir / "motion.json")
    ramp_json = str(tests_dir / "ramp.json")
    setup: dict[str, dict] = {
        "data_model": {"args": ["--data", hud_json]},
        "data_alias": {"args": ["--data", hud_json]},
        "hud": {"args": ["--data", hud_json]},
        "spring": {"args": ["--data", motion_json]},
        "stagger": {"args": ["--data", motion_json]},
        "exit": {"args": ["--data", motion_json]},
        "menu": {"args": ["--data", hud_json]},
        "layout_cache_swap": {"args": ["--data", str(tests_dir / "layout_cache_swap.json")]},
        "layout_cache_data_if": {"args": ["--data", str(tests_dir / "layout_cache_data_if.json")]},
        "ramp": {"args": ["--data", ramp_json]},
        "ramp_errors": {"args": ["--data", ramp_json], "expect": 5},
        "missing_assets": {"expect": 5},
        "effect_edges": {"expect": 5},
        "path_errors": {"expect": 5},
        "machine_errors": {"expect": 5},
    }

    # --- Shader parity ----------------------------------------------------------------------

    if not args.skip_shader_parity:
        print("Shader parity")
        parity = subprocess.run([sys.executable, str(repo / "Tools/shaderparity/check_parity.py"),
                                 "--repo", str(repo)], capture_output=True, text=True)
        if parity.returncode != 0:
            harness.fail("HLSL and GLSL field shaders disagree (run scripts/check_shader_parity.sh)")
        else:
            harness.ok("FolioMsdf.ush matches MsdfProgram.cpp")

    # --- Studio's committed renderer ---------------------------------------------------------
    #
    # Built from the same sources as the tool under test, and committed. Nothing else notices when it
    # falls behind them.
    print("Studio renderer")
    engine_hash = subprocess.run([sys.executable, str(repo / "Tools/studio/engine/source_hash.py"), "--check"],
                                 capture_output=True, text=True)
    if engine_hash.returncode != 0:
        harness.fail("Folio Studio's WebAssembly renderer is older than its sources (run scripts/studio.sh engine)")
    else:
        harness.ok("built from the current sources")

    # --- Documents --------------------------------------------------------------------------

    print("Layout")
    for document in sorted(d for directory in document_dirs for d in directory.glob("*.rml")):
        for ratio in RATIOS:
            name = f"{document.stem}@{ratio}"
            report = out / f"{name}.metrics.json"

            entry = setup.get(document.stem, {})
            extra = entry.get("args", [])
            expect = entry.get("expect", 0)

            result = harness.run([str(document), "--size", "1920x1080", "--dp-ratio", ratio,
                                  "--strict", "--no-assets-wanted", "--metrics-report", str(report),
                                  *extra])

            if result.returncode != expect:
                harness.fail(f"{name} exited {result.returncode}, expected {expect}")
                for line in (result.stdout + result.stderr).splitlines()[:5]:
                    print(f"    {line}")
                continue
            if not report.is_file():
                harness.fail(f"{name} wrote no metrics report")
                continue
            harness.ok(name)

    # --- Compare against a baseline ---------------------------------------------------------

    if args.baseline:
        print("Metrics diff")
        baseline = pathlib.Path(args.baseline)
        if not baseline.is_dir():
            harness.fail(f"baseline {baseline} does not exist")
        else:
            for current in sorted(out.glob("*.metrics.json")):
                before = baseline / current.name
                if not before.is_file():
                    print(f"  new  {current.stem}")
                    continue

                # Line text first. A box that resized is worth knowing about; a line that broke
                # somewhere new is what actually changes how a screen reads.
                lines_before = all_lines(read_json(before))
                lines_now = all_lines(read_json(current))

                if len(lines_before) != len(lines_now):
                    harness.fail(f"{current.stem}: {len(lines_before)} lines became {len(lines_now)}")
                    continue

                moved = 0
                for index, (was, now) in enumerate(zip(lines_before, lines_now)):
                    if was != now:
                        if moved < 5:
                            print(f"    line {index}")
                            print(f"      was: {was}")
                            print(f"      now: {now}")
                        moved += 1

                if moved:
                    if moved >= 5:
                        print(f"    ... and {moved - 5} more")
                    harness.fail(f"{current.stem}: {moved} lines wrapped differently")
                else:
                    harness.ok(f"{current.stem} unchanged")

    # --- Screenshots ------------------------------------------------------------------------

    print("Screenshots")
    for document_name, size, ratio in SHOTS:
        document = next((directory / document_name for directory in document_dirs
                         if (directory / document_name).is_file()), tests_dir / document_name)
        if not document.is_file():
            harness.fail(f"missing {document_name}")
            continue

        name = f"{document.stem}@{ratio}.png"
        png = out / name

        harness.run([str(document), "--size", size, "--dp-ratio", ratio,
                     "--no-assets-wanted", "--screenshot", str(png),
                     *setup.get(document.stem, {}).get("args", [])])
        if not png.is_file():
            harness.fail(f"no screenshot for {name}")
            continue
        # A screenshot with a reference must still match it, pixel for pixel: one renderer drew both, and a missing tick
        # is a handful of pixels. The tolerance absorbs a driver's rounding, not a moved edge.
        reference = tests_dir / "references" / name
        if not reference.is_file():
            harness.ok(name)
        elif args.update_references:
            shutil.copyfile(png, reference)
            harness.ok(f"{name} recorded as the reference")
        else:
            compared = subprocess.run([sys.executable, str(repo / "Tools/verify/compare_images.py"), str(reference),
                                       str(png), "--gate", "rgba", "--tolerance", "24",
                                       "--out", str(out / f"{document.stem}@{ratio}.diff.png")],
                                      capture_output=True, text=True)
            if compared.returncode == 0:
                harness.ok(f"{name} matches its reference")
            else:
                harness.fail(f"{name} differs from Tools/uipreview/tests/references/{name}: {(compared.stdout + compared.stderr).strip()}")

    # --- Input device -----------------------------------------------------------------------

    # Both routes the device reaches markup by, across every combination.
    print("Input device")
    device_doc = tests_dir / "input_device.rml"
    if not device_doc.is_file():
        harness.fail("missing input_device.rml")
    else:
        for device, confirm in DEVICE_CASES:
            label = f"{device}/{confirm}"
            report = out / f"input_device.{device}.{confirm}.json"

            result = harness.run([str(device_doc), "--strict", "--no-assets-wanted",
                                  "--input-device", device, "--confirm-button", confirm,
                                  "--metrics-report", str(report)])

            if result.returncode != 0:
                harness.fail(f"{label} exited {result.returncode}")
                continue
            if not report.is_file():
                harness.fail(f"{label} wrote no report")
                continue

            shown = laid_out_text(report)
            pad = device == "gamepad"
            expected = [
                (f"device={device}", True),
                (f"gamepad={'1' if pad else '0'}", True),
                (f"confirm={confirm}", True),
                (f"back={'south' if confirm == 'east' else 'east'}", True),
                ("the confirm button", pad),
                ("Enter", not pad),
                ("A / Cross", confirm == "south"),
                ("B / Circle", confirm == "east"),
                (f"a sprite name built from it: btn_{confirm}", pad),
            ]

            wrong = [f"'{text}' should{'' if want else ' not'} show"
                     for text, want in expected if (text in shown) != want]
            if wrong:
                harness.fail(f"{label} - {'; '.join(wrong)}")
            else:
                harness.ok(label)

    # --- Bidirectional text -----------------------------------------------------------------

    # Run order is a fact about positions, so it is checked from the metrics rather than the image.
    print("Bidirectional text")
    bidi_report = out / "bidi@1.metrics.json"
    if not bidi_report.is_file():
        harness.fail("missing bidi@1.metrics.json")
    else:
        entries = {}
        for entry in read_json(bidi_report)["text"]:
            entries.setdefault(entry["path"], []).append(entry)

        def pieces(path: str) -> list:
            return [line for entry in entries.get(path, []) for line in entry["lines"]]

        he = pieces("#he")
        if len(he) < 3 or not all(he[i]["x"] > he[i + 1]["x"] for i in (0,)):
            harness.fail(f"#he: a right-to-left paragraph should start at the right, got {[(l['text'], l['x']) for l in he]}")
        else:
            right = max(line["x"] + line["width"] for line in he)
            rect = entries["#he"][0]["rect"]
            if abs((rect[0] + rect[2]) - right) > 8:
                harness.fail(f"#he: text-align start should reach the right edge {rect[0] + rect[2]}, ends at {right}")
            else:
                harness.ok("a right-to-left paragraph runs from the right, numbers left of the words before them")

        mixed = pieces("#mixed")
        if [line["text"] for line in mixed][:3] != ["The title is ", "\u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd", " (Hello World), 2024."]:
            harness.fail(f"#mixed: Hebrew inside English should be one piece in place, got {[l['text'] for l in mixed]}")
        else:
            harness.ok("Hebrew inside English keeps its place")

        span = pieces("#cross > span:nth-of-type(1)")
        outside = [line for line in pieces("#cross") if line["text"] == " \u05d3\u05d4\u05d5"]
        hebrew_in_span = [line for line in span if line["text"] == "\u05d0\u05d1\u05d2"]
        if not outside or not hebrew_in_span or not hebrew_in_span[0]["x"] > outside[0]["x"]:
            harness.fail("#cross: the span's Hebrew should be drawn right of the Hebrew that follows the span")
        else:
            harness.ok("a run crossing an element reorders across it")

    input_doc = tests_dir / "bidi_input.rml"
    if not input_doc.is_file():
        harness.fail("missing bidi_input.rml")
    else:
        keys = ",".join(step for step, _, _ in BIDI_INPUT_STEPS)
        result = harness.run([str(input_doc), "--size", "700x480", "--dp-ratio", "1", "--no-assets-wanted", "--keys", keys])
        reported = re.findall(r'value="(.*?)" selection=(\d+-\d+)', result.stdout)
        expected = [(value, selection) for _, value, selection in BIDI_INPUT_STEPS]
        if reported != expected:
            harness.fail(f"right-to-left text input: expected {expected}, got {reported}")
        else:
            harness.ok("right-to-left text input: arrows, backspace, delete and selection")

    # Advances accumulate unrounded and opsz follows the size in dp, so a paragraph breaks into the same
    # lines at both ratios.
    for stem in ("typography", "bidi"):
        one, two = out / f"{stem}@1.metrics.json", out / f"{stem}@2.metrics.json"
        if not one.is_file() or not two.is_file():
            harness.fail(f"missing {stem} metrics at both ratios")
            continue
        lines_one = [[line["text"] for line in entry["lines"]] for entry in read_json(one)["text"]]
        lines_two = [[line["text"] for line in entry["lines"]] for entry in read_json(two)["text"]]
        moved = sum(1 for a, b in zip(lines_one, lines_two) if a != b)
        if moved:
            harness.fail(f"{stem}: {moved} elements break into different lines at dp ratio 1 and 2")
        else:
            harness.ok(f"{stem} breaks the same at dp ratio 1 and 2")

    # Right-aligned counts that fit draw the same with text-overflow: ellipsis as with clip.
    overflow_doc = tests_dir / "text_overflow_fit.rml"
    if not overflow_doc.is_file():
        harness.fail("missing text_overflow_fit.rml")
    else:
        ellipsis_png, clip_png = out / "text_overflow_fit.ellipsis.png", out / "text_overflow_fit.clip.png"
        for stale in (ellipsis_png, clip_png):
            stale.unlink(missing_ok=True)
        harness.run([str(overflow_doc), "--no-assets-wanted", "--size", "300x400", "--dp-ratio", "1",
                     "--bake", f"#ellipsis={ellipsis_png}", "--bake", f"#clip={clip_png}"])
        if not ellipsis_png.is_file() or not clip_png.is_file():
            harness.fail("text_overflow_fit: no bake")
        elif ellipsis_png.read_bytes() != clip_png.read_bytes():
            harness.fail("text-overflow: ellipsis cuts right-aligned text that fits")
        else:
            harness.ok("text-overflow: ellipsis leaves right-aligned text that fits whole")

    # --- Path hit testing -------------------------------------------------------------------

    # A path takes a click only where it is drawn, so its box centre lands on the path or falls through to what is under.
    print("Path hit testing")
    hit_doc = tests_dir / "path_hit.rml"
    if not hit_doc.is_file():
        harness.fail("missing path_hit.rml")
    else:
        for target, expected in (("ring", "under"), ("disc", "disc"), ("holed", "under")):
            result = harness.run([str(hit_doc), "--size", "800x400", "--dp-ratio", "2", "--no-assets-wanted",
                                  "--keys", f"click:#{target}"])
            if f"key=click:#{target} focus=#{expected} " in result.stdout:
                harness.ok(f"a click on #{target} lands on #{expected}")
            else:
                harness.fail(f"a click on #{target} should land on #{expected}")

    # --- High contrast -------------------------------------------------------------------------

    # Every library component under the high-contrast theme, held to the 7:1 that theme is for.
    print("High contrast")
    components_doc = tests_dir / "components.rml"
    if not components_doc.is_file():
        harness.fail("missing components.rml")
    else:
        result = harness.run([str(components_doc), "--root", str(repo), "--no-assets-wanted", "--size", "1920x1080",
                              "--theme", "high-contrast", "--a11y-contrast", "7"])
        findings = [line for line in result.stderr.splitlines() if "W-A11Y-CONTRAST" in line]
        if findings:
            harness.fail(f"{len(findings)} component text(s) under 7:1 in high contrast: {findings[0]}")
        else:
            harness.ok("every component's text is 7:1 or better")

    # --- Navigation into a scroll container ---------------------------------------------------

    # From outside, a direction press enters a scroll container on its nearest visible item, rather than skipping it.
    print("Scroll container navigation")
    scroll_doc = tests_dir / "nav_scroll.rml"
    if not scroll_doc.is_file():
        harness.fail("missing nav_scroll.rml")
    else:
        for label, keys, expected in (("down from above enters on the first item", "down", "focus-sequence: #one"),
                                      ("up from below enters on the nearest visible item", "click:#foot,up",
                                       "focus-sequence: #foot,#three")):
            result = harness.run([str(scroll_doc), "--no-assets-wanted", "--keys", keys])
            if expected in result.stdout:
                harness.ok(label)
            else:
                harness.fail(f"{label}: expected '{expected}'")

    # --- Data written back and confirm presses ----------------------------------------------

    # A two-way binding writes into the mock in the type the mock gave it, and confirm presses on the way
    # down and clicks on the way up. Both are read off the text the document lays out afterwards.
    print("Data written back")
    write_doc = tests_dir / "data_write.rml"
    if not write_doc.is_file():
        harness.fail("missing data_write.rml")
    else:
        cases = (
            ("a checkbox writes a bool", "click:#check", "state=on"),
            ("and unchecks again", "click:#check,click:#check", "state=off"),
            ("a number stays a number", "click:#add", "sum=3"),
            ("confirm presses, releases, then clicks", "enter", "log=down up click"),
        )
        for index, (label, keys, expected) in enumerate(cases):
            report = out / f"data_write.{index}.json"
            result = harness.run([str(write_doc), "--strict", "--no-assets-wanted", "--keys", keys,
                                  "--metrics-report", str(report)])
            shown = laid_out_text(report) if report.is_file() else []
            if result.returncode != 0:
                harness.fail(f"{label}: exited {result.returncode}")
            elif expected not in shown:
                harness.fail(f"{label}: expected '{expected}', laid out {shown}")
            else:
                harness.ok(label)

    # --- Stylesheets -------------------------------------------------------------------------

    # @import, @font-face and :disabled come from RmlUi patches, so a pin moved without them would
    # parse cleanly and quietly lose all three.
    print("Stylesheets")
    sheets_doc = tests_dir / "stylesheets.rml"
    sheets_report = out / "stylesheets@1.metrics.json"
    if not sheets_doc.is_file() or not sheets_report.is_file():
        harness.fail("missing stylesheets.rml or its metrics report")
    else:
        entries = {entry["path"]: entry for entry in read_json(sheets_report)["text"]}
        widths = {name: entries.get(f"#{name}", {}).get("rect", [0, 0, 0, 0])[2] for name in ("w", "p", "n")}
        if widths != {"w": 300, "p": 200, "n": 100}:
            harness.fail(f"@import cascade order is wrong: widths {widths}, expected 300, 200, 100")
        else:
            harness.ok("@import, nested and in cascade order")

        narrow, wide = (entries.get(f"#{name}", {}).get("lines", [{}])[0].get("width") for name in ("narrow", "wide"))
        if narrow is None or narrow != wide:
            harness.fail(f"@font-face did not load a monospace face: 'iiii' is {narrow} wide and 'WWWW' {wide}")
        else:
            harness.ok("@font-face")

        result = harness.run([str(sheets_doc), "--no-assets-wanted", "--keys", "down"])
        if "focus-sequence: #last" not in result.stdout:
            harness.fail("down from #first did not skip the disabled element")
        else:
            harness.ok(":disabled on a generic element leaves navigation")

    # --- Accessibility tree -----------------------------------------------------------------

    # What a screen reader is read out of, against a committed transcript. The engine builds its
    # Slate accessibility tree from this same walk, so a change in what this prints is a change in
    # what a player using NVDA hears - and that is not a thing anyone notices by looking.
    print("Accessibility tree")
    tree_doc = tests_dir / "a11y_tree.rml"
    expected_path = tests_dir / "a11y_tree.expected.txt"

    # The second one is about what is *not* in the tree: a dialog's background is inert, and a reader
    # that can still walk into it tells a player about buttons they are not allowed to press.
    for document, transcript in ((tree_doc, expected_path),
                                 (tests_dir / "a11y_modal.rml",
                                  tests_dir / "a11y_modal.expected.txt")):
        if not document.is_file() or not transcript.is_file():
            harness.fail(f"missing {document.name} or its expected transcript")
            continue

        result = harness.run([str(document), "--strict", "--no-assets-wanted", "--a11y",
                              "--a11y-tree"])

        if result.returncode != 0:
            harness.fail(f"{document.name} exited {result.returncode} - the fixture must stay clean")
            for line in (result.stdout + result.stderr).splitlines()[:5]:
                print(f"    {line}")
            continue

        produced = result.stdout.splitlines()
        expected = transcript.read_text(encoding="utf-8").splitlines()
        if produced != expected:
            harness.fail(f"the accessibility tree of {document.name} changed")
            for index in range(max(len(produced), len(expected))):
                was = expected[index] if index < len(expected) else "<end>"
                now = produced[index] if index < len(produced) else "<end>"
                if was != now:
                    print(f"    line {index}")
                    print(f"      was: {was}")
                    print(f"      now: {now}")
        else:
            harness.ok(f"{document.name}, {len(expected)} nodes, unchanged")

    # --- Flashing ---------------------------------------------------------------------------

    # A check that never fires is a check nobody knows is broken, so this is measured against a
    # document built to be over the limit. Three flashes a second is where WCAG puts a seizure risk,
    # and it is a question on a platform submission form.
    print("Flashing")
    strobe = tests_dir / "a11y_flash.rml"
    if not strobe.is_file():
        harness.fail("missing a11y_flash.rml")
    else:
        result = harness.run([str(strobe), "--no-assets-wanted", "--flash-check",
                              "--filmstrip-frames", "90", "--size", "320x240"])

        if "W-A11Y-FLASH" not in result.stdout + result.stderr:
            harness.fail("the flash check did not catch a document flashing ten times a second")
        else:
            harness.ok("a strobe is caught")

        # Measured by area: a strobe over part of the screen is caught, one too small to fill a quarter
        # of a ten-degree field is not, and a red flash with little luminance change is still a flash.
        for name, expected in (("a11y_flash_partial", True), ("a11y_flash_red", True), ("a11y_flash_small", False)):
            document = tests_dir / f"{name}.rml"
            if not document.is_file():
                harness.fail(f"missing {name}.rml")
                continue

            output = harness.run([str(document), "--no-assets-wanted", "--flash-check",
                                  "--filmstrip-frames", "90", "--size", "320x240"])
            caught = "W-A11Y-FLASH" in output.stdout + output.stderr
            if caught != expected:
                harness.fail(f"{name}.rml: expected {'a flash' if expected else 'no flash'}, got the opposite")
            else:
                harness.ok(f"{name} {'is caught' if expected else 'is not'}")

        # And the other half: the documents that do animate must not read as flashing.
        for name in ("menu", "effects"):
            document = tests_dir / f"{name}.rml"
            if not document.is_file():
                continue

            quiet = harness.run([str(document), "--no-assets-wanted", "--flash-check",
                                 "--filmstrip-frames", "90", "--size", "320x240"])

            if "W-A11Y-FLASH" in quiet.stdout + quiet.stderr:
                harness.fail(f"{name}.rml reads as flashing, which it is not")
            else:
                harness.ok(f"{name} does not")

    # A flipbook steps on the document clock: at 10 fps and a 50ms filmstrip each frame shows for exactly
    # two captures after the first, and eight frames repeat every sixteen. Reduced motion holds one frame.
    print("Flipbook")
    timing = tests_dir / "flipbook_timing.rml"
    if not timing.is_file():
        harness.fail("missing flipbook_timing.rml")
    else:
        def filmstrip_hashes(label: str, *flags: str) -> list[str]:
            directory = out / f"flipbook.{label}"
            harness.run([str(timing), "--no-assets-wanted", "--size", "160x120", "--dp-ratio", "1",
                         "--filmstrip", str(directory), "--filmstrip-frames", "20", "--dt", "50", *flags])
            return [hashlib.sha256(path.read_bytes()).hexdigest() for path in sorted(directory.glob("frame-*.png"))]

        played = filmstrip_hashes("play")
        if len(played) != 20:
            harness.fail(f"flipbook filmstrip wrote {len(played)} frames, expected 20")
        else:
            held = all(played[i] == played[i + 1] for i in range(1, 19, 2))
            stepped = all(played[i] != played[i + 1] for i in range(0, 19, 2))
            looped = played[1] == played[17] and played[0] != played[1]
            if held and stepped and looped:
                harness.ok("steps once per frame and loops")
            else:
                harness.fail("flipbook frames do not step at their fps")

        still = filmstrip_hashes("still", "--reduced-motion")
        if len(set(still)) == 1:
            harness.ok("reduced motion holds a frame")
        else:
            harness.fail("flipbook still plays under reduced motion")

    # --- Layout cache -----------------------------------------------------------------------

    # One panel hides as another shows in the same update, so the second has to be laid out again rather than
    # reused from while it was hidden. The two draw in the same place, so every frame is the same.
    print("Layout cache")
    swap_doc = tests_dir / "layout_cache_swap.rml"
    if not swap_doc.is_file():
        harness.fail("missing layout_cache_swap.rml")
    else:
        def swap_filmstrip(label: str, *flags: str) -> tuple[subprocess.CompletedProcess, list[str]]:
            directory = out / f"layout_cache_swap.{label}"
            result = harness.run([str(swap_doc), "--no-assets-wanted", "--size", "160x120", "--dp-ratio", "1", "--dt", "50",
                                  "--data", str(tests_dir / "layout_cache_swap.json"), "--filmstrip", str(directory),
                                  "--filmstrip-frames", "4", "--filmstrip-data", str(tests_dir / "layout_cache_swap_frames.json"),
                                  *flags])
            return result, [hashlib.sha256(path.read_bytes()).hexdigest() for path in sorted(directory.glob("frame-*.png"))]

        _, frames = swap_filmstrip("cached")
        if len(frames) != 4 or len(set(frames)) != 1:
            harness.fail("a panel shown as another hides in the same update is not drawn")
        else:
            harness.ok("a panel shown as another hides in the same update is drawn")

        checked, _ = swap_filmstrip("check", "--layout-cache-check")
        if checked.returncode != 0:
            harness.fail(f"the swap lays out differently without the layout cache: {checked.stderr.strip().splitlines()[-1:]}")
        else:
            harness.ok("the swap lays out the same without the layout cache")

    # data-if swaps two percent-sized paths in an absolutely positioned box, so a path shown at its hidden size draws nothing.
    data_if_doc = tests_dir / "layout_cache_data_if.rml"
    if not data_if_doc.is_file():
        harness.fail("missing layout_cache_data_if.rml")
    else:
        def data_if_last_frame(label: str, *flags: str) -> str:
            directory = out / f"layout_cache_data_if.{label}"
            shutil.rmtree(directory, ignore_errors=True)
            harness.run([str(data_if_doc), "--no-assets-wanted", "--size", "160x120", "--dp-ratio", "1", "--dt", "50",
                         "--data", str(tests_dir / "layout_cache_data_if.json"), "--filmstrip", str(directory),
                         "--filmstrip-frames", "4", "--filmstrip-data", str(tests_dir / "layout_cache_data_if_frames.json"),
                         *flags])
            last = directory / "frame-00003.png"
            return hashlib.sha256(last.read_bytes()).hexdigest() if last.is_file() else ""

        cached, uncached = data_if_last_frame("cached"), data_if_last_frame("uncached", "--no-layout-cache")
        if not cached or cached != uncached:
            harness.fail("a path data-if shows in a data-for row draws differently with the layout cache")
        else:
            harness.ok("a path data-if shows in a data-for row draws as it does without the layout cache")

    # --- State machines ---------------------------------------------------------------------

    # A machine is stepped on the document clock, so a filmstrip names the state each frame was drawn
    # in and the same command always gives the same sequence. Under reduced motion an `on end` must not
    # wait for an animation the theme has switched off.
    print("State machines")
    lamp = tests_dir / "machine_inline.rml"
    door = tests_dir / "machine.rml"
    mistakes = tests_dir / "machine_errors.rml"
    if not lamp.is_file() or not door.is_file() or not mistakes.is_file():
        harness.fail("missing machine_inline.rml, machine.rml or machine_errors.rml")
    else:
        def lamp_filmstrip(label: str, *flags: str) -> tuple[list[str], list[str]]:
            directory = out / f"machine.{label}"
            harness.run([str(lamp), "--no-assets-wanted", "--size", "160x120", "--dp-ratio", "1",
                         "--filmstrip", str(directory), "--filmstrip-frames", "16", "--dt", "50", *flags])
            manifest = read_json(directory / "filmstrip.json") if (directory / "filmstrip.json").is_file() else {}
            states = [entry.split("=", 1)[1] for entry in manifest.get("machines", [])]
            hashes = [hashlib.sha256(path.read_bytes()).hexdigest() for path in sorted(directory.glob("frame-*.png"))]
            return states, hashes

        states, hashes = lamp_filmstrip("play")
        expected = ["idle"] * 2 + ["warming"] * 3 + ["on"] * 4 + ["cooling"] * 3 + ["off"] * 4
        if states != expected:
            harness.fail(f"the lamp stepped {states}, expected {expected}")
        elif len(hashes) != 16 or hashes[0] != hashes[1] or hashes[2] == hashes[3] or hashes[6] != hashes[7]:
            harness.fail("the lamp's frames do not move only while it changes state")
        else:
            harness.ok("an inline machine steps through after and on end, frame by frame")

        reduced, _ = lamp_filmstrip("reduced", "--reduced-motion")
        if reduced[:4] != ["idle", "idle", "warming", "on"] or "off" not in reduced or reduced.index("off") >= expected.index("off"):
            harness.fail(f"under reduced motion the lamp stepped {reduced}; on end should not wait")
        else:
            harness.ok("reduced motion does not hold on end")

        result = harness.run([str(door), "--no-assets-wanted", "--size", "480x320", "--dp-ratio", "1", "--keys",
                              "wait:2,fire:open,fire:close,wait:6,click:#open-button,set:locked=true,fire:open,set:locked=false"])
        sequence = [line.split("machines=door=", 1)[1].split()[0] for line in result.stdout.splitlines() if "machines=door=" in line]
        wanted = ["closed", "closed", "open", "closed", "closed", "open", "jammed", "jammed", "closed"]
        if sequence != wanted:
            harness.fail(f"the door went {sequence}, expected {wanted}")
        elif "I-MACHINE-ANNOUNCE" not in result.stdout + result.stderr:
            harness.fail("the door's announce line was not said on entering jammed")
        else:
            harness.ok("triggers, folio-fire, inputs and announce drive a machine from a file")

        locked_data = out / "door.locked.json"
        locked_data.write_text('{ "locked": true }\n', encoding="utf-8")
        bound = harness.run([str(door), "--no-assets-wanted", "--size", "480x320", "--data", str(locked_data),
                             "--keys", "wait:2"])
        if "machines=door=jammed" not in bound.stdout:
            harness.fail("an input bound with data-attr-folio-input-locked did not reach the machine")
        else:
            harness.ok("a data-bound input reaches the machine")

        reported = harness.run([str(mistakes), "--no-assets-wanted", "--size", "160x120", "--frames", "1",
                                "--screenshot", str(out / "machine_errors.png")])
        text = reported.stdout + reported.stderr
        if not all(place in text for place in ("broken.fsm:5:", "broken.fsm:6:", "machine_errors.rml:15:")):
            harness.fail("machine mistakes were not reported at their file and line")
        else:
            harness.ok("mistakes are reported at their file and line, inline ones included")

    # Springs, staggers and exits each have to finish and let the document idle, and reduced motion has to
    # stop all three. next=never on a step means RmlUi asked for no further update.
    print("Motion")
    motion_runs = (
        ("spring settles", "spring.rml", ["--keys", "click:#flip,click:#hurt,click:#far,wait:4,click:#flip,wait:200"]),
        ("exits finish", "exit.rml", ["--keys", "data:motion_closed.json,wait:3,wait:60"]),
        ("a document exit finishes", "exit_document.rml", ["--keys", "hide,wait:60"]),
    )
    for label, name, flags in motion_runs:
        document = tests_dir / name
        result = harness.run([str(document), "--no-assets-wanted", "--size", "420x340", "--dp-ratio", "1", "--frames", "1",
                              "--data", motion_json, *flags])
        steps = [line for line in result.stdout.splitlines() if line.startswith("step=")]
        if not steps or not steps[-1].endswith("next=never"):
            harness.fail(f"{label}: {name} still asks for updates after its motion should have ended")
        else:
            harness.ok(label)

    still = out / "stagger.still"
    harness.run([str(tests_dir / "stagger.rml"), "--no-assets-wanted", "--size", "400x240", "--dp-ratio", "1",
                 "--data", motion_json, "--reduced-motion", "--filmstrip", str(still), "--filmstrip-frames", "3", "--dt", "50"])
    still_frames = {hashlib.sha256(path.read_bytes()).hexdigest() for path in still.glob("frame-*.png")}
    if len(still_frames) != 1:
        harness.fail("a staggered entry still moves under reduced motion")
    else:
        harness.ok("reduced motion holds a staggered entry still")

    # --- Presentation settings --------------------------------------------------------------

    # Larger text, less movement and a different colour vision change how a screen looks. None of
    # them may change what it means: the same controls, in the same order, with the same names. A
    # setting that quietly rewrote the accessibility tree would read differently to the one player
    # most likely to have turned it on.
    print("Presentation settings")
    if tree_doc.is_file() and expected_path.is_file():
        expected = expected_path.read_text(encoding="utf-8").splitlines()

        for label, flags in (
            ("text scale 1.5", ["--text-scale", "1.5"]),
            ("reduced motion", ["--reduced-motion"]),
            ("deuteranopia", ["--simulate", "deuteranopia"]),
        ):
            result = harness.run([str(tree_doc), "--no-assets-wanted", "--a11y-tree", *flags])
            if result.stdout.splitlines() != expected:
                harness.fail(f"{label} changed what the document means")
            else:
                harness.ok(label)

        # Text speed is its own setting rather than part of reduced motion, so it is checked on its
        # own terms: the same frame of the same line, typed at three speeds, has to differ.
        dialogue = repo / "rcss" / "recipes" / "dialogue.rml"
        if dialogue.is_file():
            shots = {}
            for label, extra in (("authored", []), ("fast", ["--text-speed", "4"]),
                                 ("instant", ["--instant-text"])):
                path = out / f"reveal.{label}.png"
                harness.run([str(dialogue), "--root", str(repo), "--frames", "12",
                             "--no-assets-wanted", "--screenshot", str(path), *extra])
                shots[label] = path.read_bytes() if path.is_file() else b""

            if not all(shots.values()):
                harness.fail("could not capture the reveal at three speeds")
            elif len(set(shots.values())) != 3:
                harness.fail("text speed changed nothing - the same frame typed at three speeds "
                             "should show three different amounts of the line")
            else:
                harness.ok("text speed and instant text differ from authored")

        # A reveal draws its own glyphs, so a fade on the panel around it has to reach them.
        fade = tests_dir / "reveal_fade.rml"
        fading = out / "reveal.fading.png"
        settled = out / "reveal.settled.png"
        for path, extra in ((fading, []), (settled, ["--reduced-motion"])):
            harness.run([str(fade), "--root", str(repo), "--size", "640x200", "--dp-ratio", "1", "--frames", "60",
                         "--no-assets-wanted", "--screenshot", str(path), *extra])
        if not fading.is_file() or not settled.is_file():
            harness.fail("could not capture the fading reveal")
        elif fading.read_bytes() != settled.read_bytes():
            harness.fail("text revealed inside a panel that faded in is not drawn at the panel's opacity")
        else:
            harness.ok("a reveal follows its panel's opacity")

        # The screen effect layers have to actually leave. This is the one setting whose whole job is
        # that a marked element stops being drawn, so a theme that silently stopped matching would be
        # invisible until a player with photosensitivity found it.
        edges = repo / "examples" / "screen_edge.rml"
        if edges.is_file():
            drawn = out / "effects.on.png"
            hidden = out / "effects.off.png"
            for path, extra in ((drawn, []), (hidden, ["--no-screen-effects"])):
                harness.run([str(edges), "--root", str(repo), "--size", "640x400", "--dp-ratio", "1",
                             "--no-assets-wanted", "--screenshot", str(path), *extra])

            if not drawn.is_file() or not hidden.is_file():
                harness.fail("could not capture the screen effect pair")
            elif drawn.read_bytes() == hidden.read_bytes():
                harness.fail("--no-screen-effects left the marked layers on screen")
            else:
                harness.ok("screen effects leave when turned off")

        # And the simulation has to actually do something, or it is a flag that reads as a pass.
        plain = out / "simulate.normal.png"
        seen = out / "simulate.deuteranopia.png"
        harness.run([str(tests_dir / "typography.rml"), "--size", "640x480", "--dp-ratio", "1",
                     "--no-assets-wanted", "--screenshot", str(plain)])
        harness.run([str(tests_dir / "typography.rml"), "--size", "640x480", "--dp-ratio", "1",
                     "--no-assets-wanted", "--screenshot", str(seen),
                     "--simulate", "deuteranopia"])

        if not plain.is_file() or not seen.is_file():
            harness.fail("could not capture the simulation pair")
        elif plain.read_bytes() == seen.read_bytes():
            harness.fail("--simulate deuteranopia produced the same image as no simulation")
        else:
            harness.ok("--simulate redraws the capture")

    # --- Texture reload ---------------------------------------------------------------------

    # What a hot reload does, done twice in one process: render, throw every texture away, render again.
    # The two images must be identical. They are not, if something releases a texture it does not own -
    # which is easy to do, because a glyph atlas and a baked sprite sheet reach the render interface
    # through the same call and only one of them belongs to RmlUi.
    print("Texture reload")
    for name in ("typography", "effects", "menu"):
        document = tests_dir / f"{name}.rml"
        if not document.is_file():
            continue

        plain = out / f"{name}.reload-before.png"
        after = out / f"{name}.reload-after.png"
        extra = setup.get(name, {}).get("args", [])

        harness.run([str(document), "--size", "1920x1080", "--dp-ratio", "1", "--no-assets-wanted",
                     "--screenshot", str(plain), *extra])
        harness.run([str(document), "--size", "1920x1080", "--dp-ratio", "1", "--no-assets-wanted",
                     "--reload-textures", "--screenshot", str(after), *extra])

        if not plain.is_file() or not after.is_file():
            harness.fail(f"{name}: reload comparison produced no image")
            continue

        digest_before = hashlib.sha256(plain.read_bytes()).hexdigest()
        digest_after = hashlib.sha256(after.read_bytes()).hexdigest()
        if digest_before != digest_after:
            harness.fail(f"{name} renders differently after releasing its textures")
        else:
            harness.ok(f"{name} survives a texture reload")

    # --- RmlUi's visual test suite ----------------------------------------------------------

    if args.visual_tests:
        print("Visual tests")
        visual = subprocess.run([sys.executable, str(repo / "Tools/verify/visual_tests.py"),
                                 "--repo", str(repo), "--out", str(out / "visual")])
        if visual.returncode != 0:
            harness.fail("RmlUi visual tests regressed (run scripts/visual_tests.sh)")
        else:
            harness.ok("RmlUi visual tests match their baseline")

    # --- Summary ----------------------------------------------------------------------------

    print("")
    if not harness.failures:
        print(f"Verification passed. Output in {out}")
        return 0

    print(f"Verification failed: {len(harness.failures)} problem(s).", file=sys.stderr)
    for message in harness.failures:
        print(f"  {message}", file=sys.stderr)
    print(f"Output in {out}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
