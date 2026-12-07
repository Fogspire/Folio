# Benchmarks

What Folio costs per frame, next to the same screens built in UMG, measured on one machine in a packaged-style `-game` run.

![Game thread cost of the pause menu and the party frames, Folio and UMG, at 1080p and 4K](images/bench_screens.png)

## Results

Game thread milliseconds per frame above an empty viewport, the median of 3 runs at 1920x1080. At 4K each screen is within 0.06 ms of these.

| Screen | Folio | Folio, global invalidation | UMG | UMG, global invalidation |
|---|---|---|---|---|
| Pause menu, idle | 0.022 | 0.000 | 0.071 | 0.000 |
| Party frames, 20 members changing every frame | 0.649 | 0.660 | 0.454 | 0.236 |
| Party frames, Folio's **Update Thread** set to **Worker** | 0.391, plus 0.323 on a worker | | | |

- A settled Folio screen costs less than the same UMG screen. With `Slate.EnableGlobalInvalidation` on, both cost close to zero.
- A Folio screen that changes each frame costs more than UMG: about 0.2 ms more on the game thread. With its update on a worker, it costs less than UMG on the game thread.
- Global invalidation doesn't help a busy Folio screen, because Folio redraws a document when any part of it changes.
- Folio hands Slate one element per document and draws it on the render thread. The busy party frames cost 0.005 ms of render thread against UMG's 0.027, and 0.034 ms of GPU against 0.008.

Each Folio screen is a shipped recipe in `rcss/recipes`, and each UMG twin is a `UUserWidget` built in C++ in `Tools/bench/Host/Source/FolioBench/BenchScreens.cpp` with the same layout, colours and text. The UMG party frames move their bars with render transforms and set a text only when it changes. The Folio party frames bind their values through a data model and run the recipe's 0.15 s transition on the health and resource bars.

The animation is not where the difference comes from. A second UMG twin eases its bars over 0.15 s the same way, restarting from the shown value each time the target moves, and the Folio recipe can drop its transition with the reduced-motion theme. Measured together in one session, median of 3 runs at 1920x1080:

| Party frames | Folio (ms) | UMG (ms) | UMG, global invalidation (ms) |
|---|---|---|---|
| Bars set to each new value | 0.702 | 0.497 | 0.242 |
| Bars easing over 0.15 s | 0.667 | 0.444 | 0.236 |

The UMG twin steps its tween in the per-frame update it already has. A `UWidgetAnimation` is not measured, because it plays authored keys and cannot follow a value that changes every frame.

### Nameplates

![Game thread cost of 1 to 100 nameplate markers, changing and still](images/bench_markers.png)

`nameplate.rml` as `UFolioMarkerDocument` markers following actors, at 1920x1080:

| Markers | Still (ms) | Health changing each frame (ms) |
|---|---|---|
| 1 | 0.025 | 0.069 |
| 10 | 0.039 | 0.295 |
| 50 | 0.093 | 1.298 |
| 100 | 0.158 | 2.786 |
| 100, **Update Thread** set to **Worker** | | 2.171, plus 0.937 on a worker |

A still nameplate costs about 2 µs a frame and one that changes each frame costs about 28 µs. All of them together cost under 0.01 ms of render thread.

### One Slate element per document

`folio.Paint.SingleElement` is on by default: Folio records each screen document, and all the markers together, and draws them on the render thread as one Slate element. Set it to `0` to hand Slate one element per draw instead. The pictures agree: on each of the 40 recipes, fewer than 0.3% of pixels differ by more than 4 of 255. The cost of the two, in one session at 1920x1080:

| Case | Single element (ms) | Per draw (ms) | Render thread, single element (ms) | Render thread, per draw (ms) |
|---|---|---|---|---|
| Party frames, busy | 0.649 | 0.754 | 0.005 | 0.129 |
| Pause menu, idle | 0.023 | 0.033 | 0.004 | 0.026 |
| 100 nameplates, still | 0.165 | 0.915 | 0.005 | 0.264 |
| 100 nameplates, changing | 3.166 | 3.194 | 0.008 | 0.383 |

The last three rows come from an earlier session than the first. See [`folio.Paint.SingleElement`](console.md) for when a document draws per draw anyway.

### Load and memory

Over the 40 recipes, with their mock data, at 1920x1080:

| | Median | Range |
|---|---|---|
| Create, load and lay out a document, first time (ms) | 3.0 | 1.3 to 17.3 |
| The same document again (ms) | 1.9 | 1.1 to 11.6 |
| Memory per live document (KB) | 943 | 776 to 1931 |

The per-recipe numbers, and `uipreview`'s update and render times for each, are in `Tools/bench/results/summary.md` after a run.

### What the memory is

A memory trace of 50 party frames documents, loaded and laid out but not drawn, found 886 KB of heap per document still live at the end. Fonts, glyph atlas pages, images and the theme's files are loaded once and shared, so they are not in it.

| Part | KB per document |
|---|---|
| Elements, with their style state and decorator state | 369 |
| Data binding: views, their compiled expressions and addresses | 258 |
| The document's own copy of its stylesheet | 184 |
| Layout results kept for reuse | 42 |
| Layout, and allocations with no RmlUi or Folio frame | 33 |

Drawing a document adds its geometry. The party frames are about 4,800 vertices and 15,000 indices, which is roughly 270 KB of compiled geometry. With `folio.Paint.SingleElement` on, each recording is about another 210 KB.

To trace a recipe yourself, run `bench.Memory <label> 50 <recipe>` with `-trace=memory,bookmark` and export the allocations live between the `FolioMemoryA` and `FolioMemoryB` bookmarks with `MemoryInsights.ExportAllocs -Rule=AaBf`.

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
