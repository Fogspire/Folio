# Benchmarks

This harness runs Folio and UMG twins of the same screens in a `-game` process, captures each case with Unreal Insights and the CSV profiler, and writes the tables and charts.

## Run it

You need Windows, a source or installed UE 5.8 with Development editor binaries, the RmlUi libraries staged (see [docs/building.md](../../docs/building.md)), and Python 3 with `matplotlib`. Close other heavy programs first, because they change the numbers.

```bash
./scripts/bench.sh --host X:/FolioHosts/FolioBench
```

`--host` is a project directory outside this checkout. The script creates it on the first run, with `Plugins/Folio`, `Source`, `UI/mock` and `UI/recipes` linked back here, builds `FolioBenchEditor`, then runs the steps. With three runs it takes about an hour. The results are written to `Tools/bench/results/` and the charts to `docs/images/bench_*.png`.

Run part of it with `--steps` and fewer runs with `--runs`:

```bash
./scripts/bench.sh --host X:/FolioHosts/FolioBench --no-build --runs 1 --steps capture,analyze,report
```

The steps are `capture`, `shots`, `load`, `memory`, `uipreview`, `analyze` and `report`. `analyze` exports each trace with `UnrealInsights.exe` run headless, eight at a time, and writes the exports beside the traces.

## If something goes wrong

- **A run times out, or `results.json` lacks a resolution.** Open `<host>/Saved/Logs/<label>.log`, for example `1080_r2.log`. The bench logs `FOLIOBENCH begin <case>` and `FOLIOBENCH end <case>` around each measurement, and `FOLIOBENCH done` at the end.
- **The party frames show no members.** The model's properties have to be `BlueprintReadOnly`, or Folio's reflection cannot see them, and the log says `Could not find variable name 'Members'`.
- **A case has no Insights numbers in `results.json`.** Its export failed. The four CSV files are in a folder named after the trace, beside it; an empty one means Insights found no `FolioBenchMeasure` region, usually because the run was cut short.
- **Numbers jump between runs.** Something else was using the CPU or GPU. Compare the `empty` case across runs in `results.json`. It is the same scene with no UI, and it should barely move.

## What it measures

`Host/Source/FolioBench` is the game module. `bench.Run <label> <cases> [seconds] [settle]` puts each case up, waits for it to settle, then records the measured window as a trace region and a CSV capture, and takes a screenshot. The cases:

| Case | What is on screen |
|---|---|
| `empty` | An empty viewport, the baseline frame |
| `folio_pause`, `umg_pause` | The `pause.rml` recipe, and `UBenchUmgPause`, its twin built in C++ |
| `folio_party`, `umg_party` | The `party_frames.rml` recipe with 20 members whose health, heal and resource change every frame, and `UBenchUmgParty` |
| `..._gi`, `..._worker`, `..._still`, `..._perdraw` | The same with `Slate.EnableGlobalInvalidation` on, with Folio's Update Thread set to Worker, with the reduced-motion theme on, or with `folio.Paint.SingleElement 0` |
| `umg_party_tween` | The UMG party twin with its bars easing over 0.15 s, as the recipe's transition does |
| `markers_idle_N`, `markers_busy_N` | N `nameplate.rml` markers (`UFolioMarkerDocument`), with health still or changing every frame |
| `shot_<recipe>` | Any recipe with its mock data, for screenshots |

`bench.Load <label> [repeats]` times creating, loading and laying out every recipe with `FFolioDocumentHost`. `bench.Memory <label> [count] [recipe]` measures committed memory growth per live document, for every recipe or only the one named, between the trace bookmarks `FolioMemoryA` and `FolioMemoryB`. `analyze.py` describes each number it reports at the top of the file.
