#!/usr/bin/env python3
"""Reduces a bench run to numbers: per case and run, then the median across runs.

Reads what the FolioBench host wrote under <host>/Saved/Bench/<label>/ (a .csv from the CSV profiler and a
.utrace per case) and the host's log, and writes results.json beside this script's --out.

Per case and run:
  csv_*      means over the measured frames from the CSV profiler: game, render and RHI thread ms, GPU ms,
             draw calls. The *_delta values subtract the same run's `empty` case, so they are what the UI
             adds to a frame.
  ins_*      per-frame ms from the Insights trace, limited to the FolioBenchMeasure region:
               slate_gt     Slate::Tick (Time and Widgets): every widget's tick and paint on the game
                            thread, which is where both a Folio canvas and a UMG tree do their work
               folio_gt     Folio's own scopes on the game thread (canvas tick, render, marker ticks)
               folio_worker Folio_AsyncUpdate on worker threads (the off-game-thread update)
               umg_apply    the UMG twin writing new values into its widgets, outside Slate's tick
               world        a world-space document's tick and FinishWorkerUpdates on the game thread
               ui_gt        slate_gt + umg_apply + marker ticks + world: all UI work on the game thread
               slate_rt     Slate::DrawWindow_RenderThread plus Folio's layer replays on the render thread
               slate_gpu    the SlateUI pass on the GPU
  *_delta    the same value minus the run's `empty` case (Slate's own cost of an empty viewport, for the ins_ ones)
  updates    for idle cases, how many times Folio updated a document in the window (folio.Invalidation.Trace)

Exports with UnrealInsights.exe run headless, one process per trace; FOLIO_INSIGHTS_EXE names it.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import csv
import json
import os
import pathlib
import re
import statistics
import subprocess
import sys

REGION = "FolioBenchMeasure"
# A world-space document's game thread work: its tick, and on the worker path the draw and next request after
# the actors tick, which includes any wait for the worker.
WORLD_TIMERS = ("FolioWorldDocument::TickComponent", "FolioWorldDocument::FinishWorkerUpdates")
CSV_COLUMNS = {
    "frame": "FrameTime",
    "gt": "GameThreadTime",
    "rt": "RenderThreadTime",
    "rhi": "RHIThreadTime",
    "gpu": "GPUTime",
    "draws": "RHI/DrawCalls",
    "slate_draws": "DrawCall/SlateUI",
    "prims": "RHI/PrimitivesDrawn",
}


def read_csv(path: pathlib.Path) -> dict[str, float]:
    with path.open(newline="", encoding="utf-8", errors="replace") as handle:
        rows = list(csv.reader(handle))
    header = rows[0]
    index = {name: header.index(column) for name, column in CSV_COLUMNS.items() if column in header}
    values: dict[str, list[float]] = {name: [] for name in index}
    frames = 0
    for row in rows[1:]:
        # The profiler appends metadata rows after the frames; a frame row has a number in FrameTime.
        try:
            float(row[index["frame"]])
        except (ValueError, IndexError, KeyError):
            continue
        frames += 1
        for name, column in index.items():
            try:
                values[name].append(float(row[column]))
            except (ValueError, IndexError):
                pass
    out = {f"csv_{name}": statistics.fmean(series) for name, series in values.items() if series}
    out["csv_frames"] = frames
    return out


THREAD_FILTERS = {
    # GPU rows ignore the thread filter, so a filter matching no thread returns exactly them.
    "gpu": "NO_SUCH_THREAD",
    "game": "GameThread",
    "render": "RenderThread*",
    "workers": "*Worker*",
}


MIN_FRAMES = 100


def export_stats(trace: pathlib.Path) -> dict[str, pathlib.Path]:
    """Runs UnrealInsights headless on one trace and exports timer statistics per thread filter, inside the
    measured region. One process per trace, so traces can be exported in parallel."""
    exe = os.environ.get("FOLIO_INSIGHTS_EXE")
    if not exe:
        raise RuntimeError("set FOLIO_INSIGHTS_EXE to UnrealInsights.exe")
    out_dir = trace.with_suffix("")
    out_dir.mkdir(exist_ok=True)
    outputs = {name: out_dir / f"{name}.csv" for name in THREAD_FILTERS}
    # A response file, because a command passed on the command line is cut at its first space.
    commands = "".join(
        f"TimingInsights.ExportTimerStatistics {outputs[name].as_posix()} -threads=\"{threads}\" "
        f"-region={REGION} -columns=Name,Count,TotalInclusiveTime -maxTimerCount=600\n"
        for name, threads in THREAD_FILTERS.items())
    response = out_dir / "export.rsp"
    response.write_text(commands, encoding="utf-8")
    for path in outputs.values():
        path.unlink(missing_ok=True)
    subprocess.run([exe, f"-OpenTraceFile={trace.as_posix()}", "-AutoQuit", "-NoUI",
                    f"-ExecOnAnalysisCompleteCmd=@={response.as_posix()}"],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
    return outputs


def stats_table(path: pathlib.Path) -> dict[str, tuple[int, float]]:
    """Name -> (count, inclusive seconds) from one exported statistics file."""
    table: dict[str, tuple[int, float]] = {}
    if not path.is_file():
        return table
    with path.open(newline="", encoding="utf-8", errors="replace") as handle:
        for row in csv.DictReader(handle):
            name = row.get("Name", "")
            try:
                count, incl = int(float(row["Count"])), float(row["Incl"])
            except (KeyError, ValueError, TypeError):
                # A timer name with a comma in it splits its row; none of those are ones this reads.
                continue
            # Identical names on several tracks: keep the larger, which is the one that is this thread's.
            if name not in table or incl > table[name][1]:
                table[name] = (count, incl)
    return table


def read_trace(path: pathlib.Path) -> dict[str, float]:
    files = export_stats(path)
    gpu = stats_table(files["gpu"])
    game = {k: v for k, v in stats_table(files["game"]).items() if k not in gpu}
    render = {k: v for k, v in stats_table(files["render"]).items() if k not in gpu}
    workers = {k: v for k, v in stats_table(files["workers"]).items() if k not in gpu}
    frames = game.get("FEngineLoop::Tick", (0, 0.0))[0]
    # Insights sometimes stops reading a large trace early and finds the region with a frame or two in it.
    if frames < MIN_FRAMES:
        print(f"  {path.parent.name}/{path.stem}: Insights read {frames} frames, case left out", file=sys.stderr)
        return {}

    def per_frame(table: dict[str, tuple[int, float]], *names: str) -> float:
        return sum(table.get(name, (0, 0.0))[1] for name in names) * 1000.0 / frames

    out = {
        "ins_frames": frames,
        "ins_slate_gt": per_frame(game, "Slate::Tick (Time and Widgets)"),
        "ins_folio_gt": per_frame(game, "Folio_CanvasTick", "Folio_Render", "FolioMarkerDocument", "Folio_AsyncFinish",
                                  *WORLD_TIMERS),
        "ins_folio_marker_tick": per_frame(game, "FolioMarkerDocument"),
        "ins_folio_world": per_frame(game, *WORLD_TIMERS),
        "ins_folio_worker": per_frame(workers, "Folio_AsyncUpdate"),
        "ins_umg_apply": per_frame(game, "BenchUmgParty::Apply"),
        "ins_slate_rt": per_frame(render, "Slate::DrawWindow_RenderThread", "Folio_ReplayLayer"),
        "ins_slate_gpu": per_frame(gpu, "SlateUI Title = %s"),
    }
    out["ins_ui_gt"] = out["ins_slate_gt"] + out["ins_umg_apply"] + out["ins_folio_marker_tick"] + out["ins_folio_world"]
    return out


def count_updates(log: pathlib.Path) -> dict[str, int]:
    """Case -> Folio document updates logged between that case's begin and end lines."""
    counts: dict[str, int] = {}
    current = None
    begin = re.compile(r"FOLIOBENCH begin (\S+)")
    end = re.compile(r"FOLIOBENCH end (\S+)")
    for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
        if match := begin.search(line):
            current = match.group(1)
            counts[current] = 0
        elif end.search(line):
            current = None
        elif current and "folio invalidation: updated" in line:
            counts[current] += 1
    return counts


def analyse_run(run_dir: pathlib.Path, log: pathlib.Path | None) -> dict[str, dict[str, float]]:
    updates = count_updates(log) if log and log.is_file() else {}
    cases: dict[str, dict[str, float]] = {}
    csv_paths = [path for path in sorted(run_dir.glob("*.csv")) if path.stem not in ("load", "memory")]
    traces = [path.with_suffix(".utrace") for path in csv_paths]
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        trace_results = list(pool.map(lambda trace: read_trace(trace) if trace.is_file() else {}, traces))
    for csv_path, trace_result in zip(csv_paths, trace_results):
        case = csv_path.stem
        result = read_csv(csv_path)
        result.update(trace_result)
        if case in updates:
            result["updates"] = updates[case]
        cases[case] = result
        print(f"  {run_dir.name}/{case}: gt {result.get('csv_gt', 0):.3f} ms, ui_gt {result.get('ins_ui_gt', 0):.3f} ms",
              flush=True)

    # Against the run's own empty frame, so machine drift between runs cancels.
    baseline = {key: value for key, value in cases.get("empty", {}).items()}
    if baseline:
        for result in cases.values():
            for key in ("csv_gt", "csv_rt", "csv_rhi", "csv_gpu", "csv_draws", "csv_slate_draws", "csv_frame",
                        "ins_ui_gt", "ins_slate_rt", "ins_slate_gpu"):
                if key in result and key in baseline:
                    result[key + "_delta"] = result[key] - baseline[key]
    return cases


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", required=True, help="the bench host project directory")
    parser.add_argument("--labels", required=True, help="comma-separated run labels, e.g. 1080_r1,1080_r2")
    parser.add_argument("--out", required=True, help="results.json to write")
    args = parser.parse_args()

    host = pathlib.Path(args.host)
    runs: dict[str, dict[str, dict[str, float]]] = {}
    for label in args.labels.split(","):
        run_dir = host / "Saved/Bench" / label
        if not run_dir.is_dir():
            print(f"analyze: no run at {run_dir}", file=sys.stderr)
            continue
        runs[label] = analyse_run(run_dir, host / "Saved/Logs" / f"{label}.log")

    # Median across runs of the same resolution: labels are <resolution>_r<n>.
    grouped: dict[str, dict[str, dict[str, list[float]]]] = {}
    for label, cases in runs.items():
        resolution = label.split("_r")[0]
        for case, result in cases.items():
            bucket = grouped.setdefault(resolution, {}).setdefault(case, {})
            for key, value in result.items():
                bucket.setdefault(key, []).append(value)

    medians = {resolution: {case: {key: statistics.median(values) for key, values in metrics.items()}
                            | {"runs": max(len(values) for values in metrics.values())}
                            for case, metrics in cases.items()}
               for resolution, cases in grouped.items()}

    pathlib.Path(args.out).write_text(json.dumps({"runs": runs, "median": medians}, indent=1), encoding="utf-8")
    print(f"analyze: wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
