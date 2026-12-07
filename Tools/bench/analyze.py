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
               ui_gt        slate_gt + umg_apply + marker ticks: all UI work on the game thread
               slate_rt     Slate::DrawWindow_RenderThread plus Folio's layer replays on the render thread
               slate_gpu    the SlateUI pass on the GPU
  *_delta    the same value minus the run's `empty` case (Slate's own cost of an empty viewport, for the ins_ ones)
  updates    for idle cases, how many times Folio updated a document in the window (folio.Invalidation.Trace)

Needs Unreal Insights' MCP server (UnrealInsights.exe -NoUI -Mcp) on localhost:8010.
"""

from __future__ import annotations

import argparse
import csv
import io
import json
import pathlib
import re
import statistics
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import insights_mcp  # noqa: E402

REGION = "FolioBenchMeasure"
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


def stats_table(threads: str) -> dict[str, tuple[int, float]]:
    """Name -> (count, inclusive seconds) for one thread filter, inside the measured region."""
    text = insights_mcp.call("timer_stats", threads=threads, region=REGION, maxRows=600,
                             columns="Name,Count,TotalInclusiveTime")
    body = text.split("\n", 1)[1] if "\n" in text else ""
    table: dict[str, tuple[int, float]] = {}
    for row in csv.DictReader(io.StringIO(body)):
        name = row.get("Name", "")
        try:
            count, incl = int(float(row["Count"])), float(row["Incl"])
        except (KeyError, ValueError):
            continue
        # Identical names on several tracks: keep the larger, which is the one that is this thread's.
        if name not in table or incl > table[name][1]:
            table[name] = (count, incl)
    return table


def read_trace(path: pathlib.Path) -> dict[str, float]:
    insights_mcp.call("open_trace", path=str(path))

    # GPU rows ignore the thread filter, so a filter matching no thread returns exactly them.
    gpu = stats_table("NO_SUCH_THREAD")
    game = {k: v for k, v in stats_table("GameThread").items() if k not in gpu}
    render = {k: v for k, v in stats_table("RenderThread*").items() if k not in gpu}
    workers = {k: v for k, v in stats_table("*Worker*").items() if k not in gpu}

    frames = game.get("FEngineLoop::Tick", (0, 0.0))[0]
    if frames == 0:
        return {}

    def per_frame(table: dict[str, tuple[int, float]], *names: str) -> float:
        return sum(table.get(name, (0, 0.0))[1] for name in names) * 1000.0 / frames

    out = {
        "ins_frames": frames,
        "ins_slate_gt": per_frame(game, "Slate::Tick (Time and Widgets)"),
        "ins_folio_gt": per_frame(game, "Folio_CanvasTick", "Folio_Render", "FolioMarkerDocument", "Folio_AsyncFinish"),
        "ins_folio_marker_tick": per_frame(game, "FolioMarkerDocument"),
        "ins_folio_worker": per_frame(workers, "Folio_AsyncUpdate"),
        "ins_umg_apply": per_frame(game, "BenchUmgParty::Apply"),
        "ins_slate_rt": per_frame(render, "Slate::DrawWindow_RenderThread", "Folio_ReplayLayer"),
        "ins_slate_gpu": per_frame(gpu, "SlateUI Title = %s"),
    }
    out["ins_ui_gt"] = out["ins_slate_gt"] + out["ins_umg_apply"] + out["ins_folio_marker_tick"]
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
    for csv_path in sorted(run_dir.glob("*.csv")):
        if csv_path.stem in ("load", "memory"):
            continue
        case = csv_path.stem
        result = read_csv(csv_path)
        trace = csv_path.with_suffix(".utrace")
        if trace.is_file():
            result.update(read_trace(trace))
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
