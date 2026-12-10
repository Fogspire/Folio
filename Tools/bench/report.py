#!/usr/bin/env python3
"""Turns Tools/bench/results/ into summary.md (the tables docs/benchmarks.md quotes) and the charts in docs/images/."""

from __future__ import annotations

import argparse
import csv
import json
import pathlib
import statistics

HERE = pathlib.Path(__file__).resolve().parent
IMAGES = HERE.parents[1] / "docs/images"

# The reference categorical slots: Folio is always slot 1, UMG always slot 2, whatever is on the chart.
FOLIO = "#257de0"
UMG = "#f47230"
FOLIO_GI = "#00b894"
UMG_GI = "#f2a600"
TEXT = "#191919"
MUTED = "#666666"
GRID = "#e6e6e6"

SCREEN_CASES = [
    ("folio_pause", "Pause menu, Folio"),
    ("folio_pause_gi", "Pause menu, Folio, global invalidation"),
    ("umg_pause", "Pause menu, UMG"),
    ("umg_pause_gi", "Pause menu, UMG, global invalidation"),
    ("folio_party", "Party frames, Folio"),
    ("folio_party_gi", "Party frames, Folio, global invalidation"),
    ("folio_party_still", "Party frames, Folio, reduced motion"),
    ("folio_party_still_gi", "Party frames, Folio, reduced motion, global invalidation"),
    ("folio_party_worker", "Party frames, Folio, update on a worker"),
    ("umg_party", "Party frames, UMG"),
    ("umg_party_gi", "Party frames, UMG, global invalidation"),
    ("folio_pause_perdraw", "Pause menu, Folio, folio.Paint.SingleElement 0"),
    ("folio_party_perdraw", "Party frames, Folio, folio.Paint.SingleElement 0"),
    ("world_busy", "Party frames, world-space document"),
    ("world_busy_worker", "Party frames, world-space document, update on a worker"),
    ("tiles_transform", "1000 tiles animating transform"),
    ("tiles_transform_worker", "1000 tiles animating transform, update on a worker"),
    ("tiles_size", "1000 tiles animating width, height and padding"),
    ("tiles_size_worker", "1000 tiles animating width, height and padding, update on a worker"),
    ("effects_shadow_500", "500 tiles with a blurred box-shadow"),
    ("effects_filter_500", "500 tiles with a drop-shadow filter"),
    ("world_effects_500", "500 box-shadow tiles, world-space document"),
    ("gradients_20", "20 gradients made again every frame"),
    ("gradients_200", "200 gradients made again every frame"),
    ("stress_worker", "Screen, 50 markers and a world document, worker switched every frame"),
    ("large_idle", "50,000 elements on screen, still"),
    ("scroll_large", "50,000 elements on screen, scrolled every frame"),
]
COUNTS = (1, 10, 50, 100)


def fmt(value: float | None, digits: int = 3) -> str:
    return "" if value is None else f"{value:.{digits}f}"


def screen_table(median: dict, resolution: str) -> str:
    cases = median.get(resolution, {})
    lines = [
        "| Case | Game thread (ms) | In Folio's scopes (ms) | On a worker (ms) | Render thread (ms) | GPU (ms) | Slate draw calls |",
        "|---|---|---|---|---|---|---|",
    ]
    for key, name in SCREEN_CASES:
        result = cases.get(key)
        if not result:
            continue
        folio = not key.startswith("umg")
        lines.append("| {} | {} | {} | {} | {} | {} | {} |".format(
            name, fmt(result.get("ins_ui_gt_delta")),
            fmt(result.get("ins_folio_gt")) if folio else "",
            fmt(result.get("ins_folio_worker")) if key.endswith("_worker") else "",
            fmt(result.get("ins_slate_rt_delta")), fmt(result.get("ins_slate_gpu_delta")),
            fmt(result.get("csv_slate_draws"), 0)))
    return "\n".join(lines)


def per_marker(result: dict, count: int) -> str:
    value = result.get("ins_ui_gt_delta")
    return "" if value is None else fmt(value / count, 4)


def marker_table(median: dict, resolution: str) -> str:
    cases = median.get(resolution, {})
    lines = [
        "| Markers | Idle: game thread (ms) | Idle: per marker (ms) | Changing every frame: game thread (ms) | Per marker (ms) | Slate draw calls |",
        "|---|---|---|---|---|---|",
    ]
    for count in COUNTS:
        idle = cases.get(f"markers_idle_{count}", {})
        busy = cases.get(f"markers_busy_{count}", {})
        if not idle and not busy:
            continue
        lines.append("| {} | {} | {} | {} | {} | {} |".format(
            count, fmt(idle.get("ins_ui_gt_delta")), per_marker(idle, count),
            fmt(busy.get("ins_ui_gt_delta")), per_marker(busy, count), fmt(busy.get("csv_slate_draws"), 0)))
    idle_perdraw = cases.get("markers_idle_100_perdraw", {})
    busy_perdraw = cases.get("markers_busy_100_perdraw", {})
    if idle_perdraw or busy_perdraw:
        lines.append("| 100, folio.Paint.SingleElement 0 | {} | {} | {} | {} | {} |".format(
            fmt(idle_perdraw.get("ins_ui_gt_delta")), per_marker(idle_perdraw, 100), fmt(busy_perdraw.get("ins_ui_gt_delta")),
            per_marker(busy_perdraw, 100), fmt(busy_perdraw.get("csv_slate_draws"), 0)))
    worker = cases.get("markers_busy_100_worker")
    if worker:
        lines.append("| 100, Update Thread Worker | | | {} (+{} on the worker) | {} | {} |".format(
            fmt(worker.get("ins_ui_gt_delta")), fmt(worker.get("ins_folio_worker")),
            per_marker(worker, 100), fmt(worker.get("csv_slate_draws"), 0)))
    return "\n".join(lines)


def read_rows(paths: list[pathlib.Path]) -> list[list[dict]]:
    out = []
    for path in paths:
        with path.open(newline="") as handle:
            out.append(list(csv.DictReader(handle)))
    return out


def per_recipe_median(runs: list[list[dict]], column: str) -> dict[str, float]:
    values: dict[str, list[float]] = {}
    for rows in runs:
        for row in rows:
            try:
                values.setdefault(row["recipe"], []).append(float(row[column]))
            except (KeyError, ValueError):
                pass
    return {recipe: statistics.median(series) for recipe, series in values.items() if series}


def load_tables(results: pathlib.Path) -> str:
    runs = read_rows(sorted(results.glob("load_r*_load.csv")))
    if not runs:
        return ""
    first = per_recipe_median(runs, "first_total_ms")
    warm = per_recipe_median(runs, "warm_total_ms")
    memory = per_recipe_median(read_rows(sorted(results.glob("memory_r*_memory.csv"))), "committed_bytes_per_doc")
    uipreview_rows = read_rows([results / "uipreview.csv"]) if (results / "uipreview.csv").is_file() else []
    preview = {row["recipe"]: row for row in uipreview_rows[0]} if uipreview_rows else {}

    lines = [
        "| Recipe | First load to layout (ms) | Again (ms) | Memory per document (KB) | uipreview update (ms) | uipreview render (ms) |",
        "|---|---|---|---|---|---|",
    ]
    for recipe in sorted(warm):
        row = preview.get(recipe, {})
        mem = memory.get(recipe)
        lines.append("| {} | {} | {} | {} | {} | {} |".format(
            recipe, fmt(first.get(recipe), 1), fmt(warm.get(recipe), 2),
            "" if mem is None else f"{mem / 1024:.0f}", row.get("update_ms", ""), row.get("render_ms", "")))

    summary = [
        f"- First load to layout, median over recipes: {statistics.median(first.values()):.1f} ms "
        f"(range {min(first.values()):.1f} to {max(first.values()):.1f}).",
        f"- Again, median over recipes: {statistics.median(warm.values()):.2f} ms "
        f"(range {min(warm.values()):.2f} to {max(warm.values()):.2f}).",
    ]
    if memory:
        summary.append(f"- Memory per document, median over recipes: {statistics.median(memory.values()) / 1024:.0f} KB "
                       f"(range {min(memory.values()) / 1024:.0f} to {max(memory.values()) / 1024:.0f}).")
    return "\n".join(summary) + "\n\n" + "\n".join(lines)


def style_axes(axes) -> None:
    for side in ("top", "right", "left"):
        axes.spines[side].set_visible(False)
    axes.spines["bottom"].set_color(GRID)
    axes.tick_params(colors=MUTED, length=0)
    axes.xaxis.grid(True, color=GRID, linewidth=1)
    axes.set_axisbelow(True)


def chart_screens(median: dict) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    groups = [("Pause menu (idle)", "pause"), ("Party frames (changing every frame)", "party")]
    variants = [("folio", "", "Folio", FOLIO), ("folio", "_gi", "Folio, global invalidation", FOLIO_GI),
                ("umg", "", "UMG", UMG), ("umg", "_gi", "UMG, global invalidation", UMG_GI)]
    figure, panes = plt.subplots(2, 2, figsize=(10, 5.4), dpi=150, sharex="col")
    for column, resolution in enumerate(("1080", "2160")):
        cases = median.get(resolution, {})
        for row, (title, stem) in enumerate(groups):
            axes = panes[row][column]
            names, values, colours = [], [], []
            for prefix, suffix, label, colour in variants:
                case = cases.get(f"{prefix}_{stem}{suffix}")
                if case:
                    names.append(label)
                    values.append(max(0.0, case.get("ins_ui_gt_delta", 0.0)))
                    colours.append(colour)
            positions = range(len(values))
            axes.barh(list(positions), values, color=colours, height=0.6)
            axes.set_yticks(list(positions), names, color=TEXT, fontsize=8)
            axes.invert_yaxis()
            for position, value in zip(positions, values):
                axes.text(value, position, f"  {value:.2f} ms", va="center", color=TEXT, fontsize=8)
            style_axes(axes)
            axes.set_title(f"{title}, {'1920x1080' if resolution == '1080' else '3840x2160'}",
                           loc="left", color=TEXT, fontsize=9)
            axes.margins(x=0.25)
    figure.supxlabel("Game thread ms per frame above an empty viewport (median of 3 runs)", color=MUTED, fontsize=8)
    figure.tight_layout()
    figure.savefig(IMAGES / "bench_screens.png", facecolor="white")
    plt.close(figure)


def chart_markers(median: dict) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    figure, axes = plt.subplots(figsize=(7, 3.6), dpi=150)
    cases = median.get("1080", {})
    for prefix, label, colour in (("markers_busy", "Health changing every frame", FOLIO),
                                  ("markers_idle", "Nothing changing", UMG)):
        points = [(count, cases[f"{prefix}_{count}"]["ins_ui_gt_delta"]) for count in COUNTS
                  if "ins_ui_gt_delta" in cases.get(f"{prefix}_{count}", {})]
        if not points:
            continue
        xs, ys = zip(*points)
        axes.plot(xs, ys, color=colour, linewidth=2, marker="o", markersize=5, label=label)
        axes.annotate(f"{ys[-1]:.2f} ms", (xs[-1], ys[-1]), textcoords="offset points", xytext=(6, -3),
                      color=TEXT, fontsize=8)
    style_axes(axes)
    axes.yaxis.grid(True, color=GRID, linewidth=1)
    axes.set_xticks(list(COUNTS))
    axes.set_xlabel("Nameplate marker documents on screen", color=MUTED, fontsize=8)
    axes.set_ylabel("Game thread ms per frame, above empty", color=MUTED, fontsize=8)
    axes.set_title("Folio nameplates (UFolioMarkerDocument), 1920x1080, median of 3 runs", loc="left",
                   color=TEXT, fontsize=9)
    axes.legend(frameon=False, fontsize=8, labelcolor=TEXT)
    axes.set_xlim(0, 110)
    figure.tight_layout()
    figure.savefig(IMAGES / "bench_markers.png", facecolor="white")
    plt.close(figure)


def sharpness(host: pathlib.Path, crop: tuple[int, int, int, int]) -> None:
    """The same region of shot_speedometer from 1080p (pixels doubled) and from 4K, side by side."""
    from PIL import Image, ImageDraw

    low = host / "Saved/Bench/shots_1080/shot_speedometer.png"
    high = host / "Saved/Bench/shots_2160/shot_speedometer.png"
    if not low.is_file() or not high.is_file():
        return
    x, y, w, h = crop
    left = Image.open(low).convert("RGB").crop((x, y, x + w, y + h)).resize((w * 2, h * 2), Image.NEAREST)
    right = Image.open(high).convert("RGB").crop((x * 2, y * 2, (x + w) * 2, (y + h) * 2))
    gap, band = 8, 28
    out = Image.new("RGB", (w * 4 + gap, h * 2 + band), "white")
    out.paste(left, (0, band))
    out.paste(right, (w * 2 + gap, band))
    draw = ImageDraw.Draw(out)
    draw.text((4, 8), "1920x1080, pixels doubled", fill=TEXT)
    draw.text((w * 2 + gap + 4, 8), "3840x2160, same document and data", fill=TEXT)
    out.save(IMAGES / "bench_sharpness.png")


def large_table(results: pathlib.Path) -> str:
    rows = [row for run in read_rows(sorted(results.glob("large_r*_large.csv"))) for row in run]
    if not rows:
        return ""

    def median(column: str) -> str:
        return fmt(statistics.median(float(row[column]) for row in rows), 1)

    return "\n".join([
        f"One document of {rows[0]['elements']} elements, median of {len(rows)} opens:",
        "",
        "| Load (ms) | First layout (ms) | Open, load to layout (ms) | Class change on the body (ms) |",
        "|---|---|---|---|",
        f"| {median('load_ms')} | {median('layout_ms')} | {median('open_ms')} | {median('class_change_ms')} |",
    ])


def stress_table(results: pathlib.Path) -> str:
    path = results / "stress_stress.csv"
    if not path.is_file():
        return ""
    lines = ["| Test | Measure | Value |", "|---|---|---|"]
    with path.open(newline="") as handle:
        for row in csv.DictReader(handle):
            lines.append(f"| {row['test']} | {row['metric']} | {float(row['value']):.3f} |")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", default=str(HERE / "results"))
    parser.add_argument("--host", help="the bench host, for the sharpness crop")
    parser.add_argument("--crop", default="", help="x,y,w,h of the sharpness crop in 1080p pixels")
    args = parser.parse_args()

    results = pathlib.Path(args.results)
    median = json.loads((results / "results.json").read_text(encoding="utf-8"))["median"]

    parts = []
    for resolution in ("1080", "2160"):
        if resolution in median:
            parts.append(f"## Screens, {resolution}p\n\n{screen_table(median, resolution)}\n")
            parts.append(f"## Markers, {resolution}p\n\n{marker_table(median, resolution)}\n")
    parts.append(f"## Load, memory and uipreview\n\n{load_tables(results)}\n")
    parts.append(f"## A large document\n\n{large_table(results)}\n")
    parts.append(f"## Stress\n\n{stress_table(results)}\n")
    (results / "summary.md").write_text("\n".join(parts), encoding="utf-8")

    IMAGES.mkdir(parents=True, exist_ok=True)
    chart_screens(median)
    chart_markers(median)
    if args.host and args.crop:
        sharpness(pathlib.Path(args.host), tuple(int(v) for v in args.crop.split(",")))
    print(f"report: wrote {results / 'summary.md'} and charts in {IMAGES}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
