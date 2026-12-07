# Benchmarks

What Folio costs per frame, next to the same screens built in UMG, measured on one machine in a packaged-style `-game` run.

![Game thread cost of the pause menu and the party frames, Folio and UMG, at 1080p and 4K](images/bench_screens.png)

## Results

Game thread milliseconds per frame above an empty viewport, the median of 3 runs at 1920x1080. 4K is within 0.07 ms of these for each screen.

| Screen | Folio | Folio, global invalidation | UMG | UMG, global invalidation |
|---|---|---|---|---|
| Pause menu, idle | 0.034 | 0.000 | 0.066 | 0.000 |
| Party frames, 20 members changing every frame | 0.742 | 0.796 | 0.451 | 0.232 |
| Party frames, Folio's **Update Thread** set to **Worker** | 0.455, plus 0.350 on a worker | | | |

- A settled Folio screen costs less than the same UMG screen. With `Slate.EnableGlobalInvalidation` on, both cost close to zero.
- A Folio screen that changes each frame costs more than UMG: about 0.3 ms more on the game thread, or about the same as UMG when its update runs on a worker.
- Global invalidation doesn't help a busy Folio screen, because Folio redraws a document when any part of it changes.
- Folio draws more. The party frames take 172 Slate draw calls against UMG's 97, 0.13 ms on the render thread against 0.03, and 0.037 ms of GPU against 0.008.

Each Folio screen is a shipped recipe in `rcss/recipes`, and each UMG twin is a `UUserWidget` built in C++ in `Tools/bench/Host/Source/FolioBench/BenchScreens.cpp` with the same layout, colours and text. The UMG party frames move their bars with render transforms and set a text only when it changes. The Folio party frames bind their values through a data model and run the recipe's 0.15 s transition on the health bar.

### Nameplates

![Game thread cost of 1 to 100 nameplate markers, changing and still](images/bench_markers.png)

`nameplate.rml` as `UFolioMarkerDocument` markers following actors, at 1920x1080:

| Markers | Still (ms) | Health changing each frame (ms) |
|---|---|---|
| 1 | 0.030 | 0.070 |
| 10 | 0.101 | 0.309 |
| 50 | 0.423 | 1.452 |
| 100 | 0.878 | 3.108 |
| 100, **Update Thread** set to **Worker** | | 2.444, plus 1.054 on a worker |

A still marker costs about 9 µs a frame and a marker that changes each frame costs about 31 µs.

### Load and memory

Over the 40 recipes, with their mock data, at 1920x1080:

| | Median | Range |
|---|---|---|
| Create, load and lay out a document, first time (ms) | 3.0 | 1.4 to 17.6 |
| The same document again (ms) | 1.9 | 1.1 to 11.4 |
| Memory per live document (KB) | 914 | 688 to 1796 |

The per-recipe numbers, and `uipreview`'s update and render times for each, are in `Tools/bench/results/summary.md` after a run.

### Sharpness

![The speedometer dial at 1080p with its pixels doubled, beside the same dial at 4K](images/bench_sharpness.png)

The same document at 1080p and at 4K. Text and vector art are drawn from distance fields at the output resolution, so the 4K frame has twice the detail with no new art.

## How it was measured

- `UnrealEditor.exe -game -RenderOffscreen` with Development binaries, at `-ResX`/`-ResY` with `-ForceRes`.
- Each case is put on screen, left for 4 s to settle, then measured for 20 s as an Unreal Insights region and a CSV profiler capture.
- The game thread number is `Slate::Tick`, plus the UMG twin's update or the markers' tick, minus the same in the empty case of that run. It includes Folio's update, layout and paint, and Slate's own cost for the widget.
- Render thread and GPU numbers are Slate's drawing above the empty case. Draw calls are from the CSV profiler.
- Load times are from `FFolioDocumentHost` creating each recipe 15 times. Memory is the growth in committed memory per live document, with 50 open.
- Each number is the median of 3 runs. Between runs, the empty case moved by less than 0.01 ms.

Machine: AMD Ryzen 9 5950X (16 cores), NVIDIA RTX 5080 (driver 610.88), 128 GB RAM, Windows 11 Pro, Unreal Engine 5.8 built from source.

## Run it yourself

The harness is in `Tools/bench`. [Its README](../Tools/bench/README.md) covers running it, its cases and what to check when a number looks wrong. The suite takes about an hour:

```bash
./scripts/bench.sh --host X:/FolioHosts/FolioBench
```
