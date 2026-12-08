# Benchmarks

What Folio costs per frame, next to the same screens built in UMG, measured on one machine in a packaged-style `-game` run.

![Game thread cost of the pause menu and the party frames, Folio and UMG, at 1080p and 4K](images/bench_screens.png)

## Results

Game thread milliseconds per frame above an empty viewport, the median of 3 runs at 1920x1080. At 4K each screen is within 0.07 ms of these.

| Screen | Folio | Folio, global invalidation | UMG | UMG, global invalidation |
|---|---|---|---|---|
| Pause menu, idle | 0.021 | 0.000 | 0.071 | 0.000 |
| Party frames, 20 members changing every frame | 0.450 | 0.450 | 0.426 | 0.215 |
| Party frames, Folio's **Update Thread** set to **Worker** | 0.266, plus 0.224 on a worker | | | |

- A settled Folio screen costs less than the same UMG screen. With `Slate.EnableGlobalInvalidation` on, both cost close to zero.
- A Folio screen that changes each frame costs about the same as UMG on the game thread, 0.02 ms more. With its update on a worker, it costs less than UMG.
- Global invalidation doesn't help a busy Folio screen, because Folio redraws a document when any part of it changes. It halves the cost of the busy UMG screen.
- Folio hands Slate one element per document and draws it on the render thread. The busy party frames cost 0.005 ms of render thread against UMG's 0.027, and 0.033 ms of GPU against 0.008.

Each Folio screen is a shipped recipe in `rcss/recipes`, and each UMG twin is a `UUserWidget` built in C++ in `Tools/bench/Host/Source/FolioBench/BenchScreens.cpp` with the same layout, colours and text. The UMG party frames move their bars with render transforms and set a text only when it changes. The Folio party frames bind their values through a data model and run the recipe's 0.15 s transition on the health and resource bars.

Both party screens draw the same nine parts for each member, from the plate to the resource bar's fill. They differ in a few details. UMG rounds both ends of each fill, while the recipe clips the fill to its rounded track. The role marks are squares in UMG and vector paths in Folio. Folio draws a focus border on the first member, and the fonts differ.

The animation is not where the difference comes from. A second UMG twin eases its bars over 0.15 s the same way, restarting from the shown value each time the target moves, and the Folio recipe can drop its transition with the reduced-motion theme. Median of 3 runs at 1920x1080:

| Party frames | Folio (ms) | UMG (ms) | UMG, global invalidation (ms) |
|---|---|---|---|
| Bars set to each new value | 0.470 | 0.426 | 0.215 |
| Bars easing over 0.15 s | 0.450 | 0.434 | 0.220 |

The UMG twin steps its tween in the per-frame update it already has. A `UWidgetAnimation` is not measured, because it plays authored keys and cannot follow a value that changes every frame.

Most of a busy Folio frame is the data binding. When the bars' transforms are set from C++ with [`SetElementTransform`](performance_profiling.md#set-a-value-that-changes-every-frame-from-c) and the text stays bound, the party frames cost 0.388 ms.

### Nameplates

![Game thread cost of 1 to 100 nameplate markers, changing and still](images/bench_markers.png)

`nameplate.rml` as `UFolioMarkerDocument` markers following actors, at 1920x1080:

| Markers | Still (ms) | Health changing each frame (ms) |
|---|---|---|
| 1 | 0.022 | 0.058 |
| 10 | 0.032 | 0.210 |
| 50 | 0.070 | 0.860 |
| 100 | 0.118 | 1.773 |
| 100, **Update Thread** set to **Worker** | | 1.254, plus 0.591 on a worker |

A still nameplate costs about 1 µs a frame and one that changes each frame costs about 18 µs. All of them together cost under 0.01 ms of render thread.

### One Slate element per document

`folio.Paint.SingleElement` is on by default: Folio records each screen document, and all the markers together, and draws them on the render thread as one Slate element. Set it to `0` to hand Slate one element per draw instead. The pictures agree: on each of the 40 recipes, fewer than 0.3% of pixels differ by more than 4 of 255. The cost of the two at 1920x1080:

| Case | Single element (ms) | Per draw (ms) | Render thread, single element (ms) | Render thread, per draw (ms) |
|---|---|---|---|---|
| Party frames, busy | 0.450 | 0.602 | 0.005 | 0.124 |
| Pause menu, idle | 0.021 | 0.034 | 0.003 | 0.024 |
| 100 nameplates, still | 0.118 | 0.775 | 0.004 | 0.264 |
| 100 nameplates, changing | 1.773 | 2.446 | 0.007 | 0.379 |

See [`folio.Paint.SingleElement`](console.md) for when a document draws per draw anyway.

### Load and memory

Over the 40 recipes, with their mock data, at 1920x1080:

| | Median | Range |
|---|---|---|
| Create, load and lay out a document, first time (ms) | 3.1 | 1.4 to 17.3 |
| The same document again (ms) | 1.9 | 1.2 to 11.2 |

The per-recipe numbers, and `uipreview`'s update and render times for each, are in `Tools/bench/results/summary.md` after a run.

### What the memory is

A memory trace of 50 party frames documents, loaded and laid out but not drawn, found 624 KB of heap per document still live at the end. Fonts, images and stylesheets are loaded once and shared between documents, so they are not in it.

| Part | KB per document |
|---|---|
| Elements, with their style state and decorator state | 370 |
| Data binding: views and their addresses (compiled expressions are shared) | 188 |
| Layout results kept for reuse | 42 |
| Layout | 5 |
| The document's stylesheet | 4 |
| Allocations with no RmlUi or Folio frame | 15 |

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
- Load times are from `FFolioDocumentHost` creating each recipe 15 times.
- Each number is the median of 3 runs. Between runs, the empty case moved by less than 0.01 ms.

Machine: AMD Ryzen 9 5950X (16 cores), NVIDIA RTX 5080 (driver 610.88), 128 GB RAM, Windows 11 Pro, Unreal Engine 5.8 built from source.

## Run it yourself

The harness is in `Tools/bench`. [Its README](../Tools/bench/README.md) covers running it, its cases and what to check when a number looks wrong. The suite takes about an hour:

```bash
./scripts/bench.sh --host X:/FolioHosts/FolioBench
```
