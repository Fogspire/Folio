#!/usr/bin/env python3
"""Runs the Folio benchmarks end to end. scripts/bench.sh is the usual way in; see Tools/bench/README.md.

Steps, in order (pick with --steps):
  capture    one game process per resolution and run, each going through every case with bench.Run
  shots      the speedometer recipe at each resolution, for the sharpness image
  load       bench.Load in fresh processes: load and first layout of every recipe
  memory     bench.Memory: heap per live document for every recipe
  large      bench.Large: opening one document of about 50,000 elements, and a class change on it
  stress     bench.Stress: costs that should not grow with a document, leaks, and extremes
  uipreview  load, update and render timings for every recipe in uipreview, outside Unreal
  analyze    reduces the captures to results.json, exporting each trace with headless UnrealInsights
  report     tables and charts from results.json
"""

from __future__ import annotations

import argparse
import csv
import os
import pathlib
import re
import shutil
import statistics
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[1]

CASES = [
    "empty",
    "folio_pause", "folio_pause_gi", "umg_pause", "umg_pause_gi",
    "folio_party", "folio_party_gi", "folio_party_still", "folio_party_still_gi", "folio_party_worker",
    "umg_party", "umg_party_gi",
    "markers_idle_1", "markers_idle_10", "markers_idle_50", "markers_idle_100",
    "markers_busy_1", "markers_busy_10", "markers_busy_50", "markers_busy_100", "markers_busy_100_worker",
    "folio_pause_perdraw", "folio_party_perdraw", "markers_idle_100_perdraw", "markers_busy_100_perdraw",
    "world_busy", "world_busy_worker",
    "tiles_transform", "tiles_size", "tiles_transform_worker", "tiles_size_worker",
    "effects_shadow_500", "effects_filter_500", "world_effects_500", "gradients_20", "gradients_200", "stress_worker", "large_idle", "scroll_large",
]
RESOLUTIONS = {"1080": (1920, 1080), "2160": (3840, 2160)}
# A dial of the speedometer recipe, in 1080p pixels.
SHARPNESS_CROP = "1390,800,200,140"
MEASURE_SECONDS = 20
SETTLE_SECONDS = 4


def launch(engine: pathlib.Path, host: pathlib.Path, label: str, size: tuple[int, int], sequence: str,
           extra: list[str], timeout: float) -> bool:
    """One -game process. True when the log says the bench finished."""
    log = host / "Saved/Logs" / f"{label}.log"
    log.unlink(missing_ok=True)
    arguments = [
        str(engine / "Binaries/Win64/UnrealEditor.exe"), str(host / "FolioBench.uproject"),
        "-game", "-RenderOffscreen", f"-ResX={size[0]}", f"-ResY={size[1]}", "-ForceRes",
        "-nosplash", "-unattended", "-nosound", f"-log={label}.log", f"-Sequence={sequence}", *extra,
    ]
    print(f"  {label}: {size[0]}x{size[1]}", flush=True)
    process = subprocess.Popen(arguments, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        # Only this process, by its own handle: other sessions may have editors open.
        process.kill()
        process.wait()
        print(f"  {label}: timed out", file=sys.stderr)
        return False
    text = log.read_text(encoding="utf-8", errors="replace") if log.is_file() else ""
    return any(f"FOLIOBENCH {done}" in text for done in ("done", "load written", "memory written", "large written", "stress written"))


def capture(engine: pathlib.Path, host: pathlib.Path, runs: int, resolutions: list[str], cases: list[str]) -> list[str]:
    labels = []
    for run in range(1, runs + 1):
        # Resolutions alternate within a run, so drift over the session lands on both.
        for resolution in resolutions:
            label = f"{resolution}_r{run}"
            shutil.rmtree(host / "Saved/Bench" / label, ignore_errors=True)
            sequence = f"wait;wait;wait;bench.Run {label} {','.join(cases)} {MEASURE_SECONDS} {SETTLE_SECONDS}"
            budget = 300 + len(cases) * (MEASURE_SECONDS + SETTLE_SECONDS + 3)
            if launch(engine, host, label, RESOLUTIONS[resolution], sequence, [], budget):
                labels.append(label)
    return labels


def shots(engine: pathlib.Path, host: pathlib.Path, resolutions: list[str]) -> None:
    """The speedometer recipe with its mock data at each resolution, for the sharpness comparison."""
    for resolution in resolutions:
        label = f"shots_{resolution}"
        launch(engine, host, label, RESOLUTIONS[resolution], f"wait;wait;wait;bench.Run {label} shot_speedometer 2 4",
               [], 600)


def load(engine: pathlib.Path, host: pathlib.Path, runs: int) -> None:
    for run in range(1, runs + 1):
        label = f"load_r{run}"
        launch(engine, host, label, RESOLUTIONS["1080"], f"wait;wait;bench.Load {label} 15;quit", [], 900)


def memory(engine: pathlib.Path, host: pathlib.Path) -> None:
    launch(engine, host, "memory", RESOLUTIONS["1080"], "wait;wait;bench.Memory memory_r1 50;bench.Memory memory_r2 50;bench.Memory memory_r3 50;quit", [], 1200)


def large(engine: pathlib.Path, host: pathlib.Path, runs: int) -> None:
    for run in range(1, runs + 1):
        label = f"large_r{run}"
        launch(engine, host, label, RESOLUTIONS["1080"], f"wait;wait;bench.Large {label} 7142 5;quit", [], 900)


def stress(engine: pathlib.Path, host: pathlib.Path) -> None:
    launch(engine, host, "stress", RESOLUTIONS["1080"], "wait;wait;bench.Stress stress;quit", [], 1800)


def recipe_model(path: pathlib.Path) -> str | None:
    match = re.search(r'<body[^>]*data-model="([^"]+)"', path.read_text(encoding="utf-8"))
    return match.group(1) if match else None


def uipreview(out: pathlib.Path, runs: int) -> None:
    """Per recipe and run: ms per call of load, update and render, over 300 frames at 1080p."""
    exe = REPO / "bin/win64/uipreview.exe"
    scope = re.compile(r"^\s*(uipreview/\w+)\s+([\d.]+) ms\s+(\d+) calls\s+([\d.]+) ms/call")
    shots = out / "uipreview"
    shots.mkdir(parents=True, exist_ok=True)
    rows = []
    for recipe in sorted((REPO / "rcss/recipes").glob("*.rml")):
        model = recipe_model(recipe)
        mock = REPO / "UI/mock" / f"{model}.json" if model else None
        samples: dict[str, list[float]] = {}
        for _ in range(runs):
            arguments = [str(exe), str(recipe), "--font-report", "--frames", "300", "--no-watch",
                         "--no-assets-wanted", "--screenshot", str(shots / f"{recipe.stem}.png")]
            if mock and mock.is_file():
                arguments += ["--data", str(mock)]
            result = subprocess.run(arguments, capture_output=True, text=True, cwd=REPO)
            for line in result.stdout.splitlines():
                if match := scope.match(line):
                    samples.setdefault(match.group(1), []).append(float(match.group(4)))
        row = {"recipe": recipe.stem}
        for name in ("uipreview/LoadDocument", "uipreview/Update", "uipreview/Render"):
            row[name.split("/")[1].lower() + "_ms"] = statistics.median(samples[name]) if name in samples else ""
        rows.append(row)
        print(f"  uipreview {recipe.stem}: {row}", flush=True)

    with (out / "uipreview.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(rows[0].keys()))
        writer.writeheader()
        writer.writerows(rows)


def ensure_insights(engine: pathlib.Path) -> None:
    """analyze.py exports with this, headless, one process per trace."""
    os.environ["FOLIO_INSIGHTS_EXE"] = str(engine / "Binaries/Win64/UnrealInsights.exe")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--engine", required=True, help="the Engine directory")
    parser.add_argument("--host", required=True, help="the bench host project directory")
    parser.add_argument("--out", default=str(HERE / "results"), help="where results land")
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--resolutions", default="1080,2160")
    parser.add_argument("--cases", default=",".join(CASES))
    parser.add_argument("--steps", default="capture,shots,load,memory,large,stress,uipreview,analyze,report")
    args = parser.parse_args()

    engine, host, out = pathlib.Path(args.engine), pathlib.Path(args.host), pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    steps = args.steps.split(",")
    resolutions = args.resolutions.split(",")
    labels = [f"{res}_r{run}" for run in range(1, args.runs + 1) for res in resolutions]

    if "capture" in steps:
        print("capture", flush=True)
        labels = capture(engine, host, args.runs, resolutions, args.cases.split(","))
    if "shots" in steps:
        print("shots", flush=True)
        shots(engine, host, resolutions)
    if "load" in steps:
        print("load", flush=True)
        load(engine, host, args.runs)
    if "memory" in steps:
        print("memory", flush=True)
        memory(engine, host)
    if "large" in steps:
        print("large", flush=True)
        large(engine, host, args.runs)
    if "stress" in steps:
        print("stress", flush=True)
        stress(engine, host)
    if "uipreview" in steps:
        print("uipreview", flush=True)
        uipreview(out, args.runs)
    if "analyze" in steps:
        print("analyze", flush=True)
        ensure_insights(engine)
        subprocess.run([sys.executable, str(HERE / "analyze.py"), "--host", str(host), "--labels", ",".join(labels),
                        "--out", str(out / "results.json")], check=True)
        for name in ([f"load_r{run}/load.csv" for run in range(1, args.runs + 1)]
                     + [f"large_r{run}/large.csv" for run in range(1, args.runs + 1)]
                     + [f"memory_r{run}/memory.csv" for run in range(1, 4)] + ["stress/stress.csv"]):
            source = host / "Saved/Bench" / name
            if source.is_file():
                shutil.copy(source, out / name.replace("/", "_"))
    if "report" in steps:
        print("report", flush=True)
        subprocess.run([sys.executable, str(HERE / "report.py"), "--results", str(out), "--host", str(host),
                        "--crop", SHARPNESS_CROP], check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
