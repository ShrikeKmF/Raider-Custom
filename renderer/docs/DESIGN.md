# Level 1 renderer: design

Code for packages 2 to 12. Level 1 uses public interfaces only: Direct3D 11 calls Arma makes,
script commands, and files Arma writes. Nothing reads or patches Arma's own memory or code.
Level 2, which does, is planned separately in `LEVEL_2.md`; stages 2 and 3 in `STAGES_2_3.md`.

Built before the package 1 results and before the probe has run on a real game. Parts that depend on
what the probe finds are data-driven: they read `shader_table.json`, which the probe writes and a person
corrects. Until that table exists, the renderer draws nothing and the original image is shown.

## Pieces

| Folder | Package | Does |
|---|---|---|
| `src/core` | all | logging, settings, hashing, job system (all cores) |
| `src/ext` | 2, 12 | `RVExtension*` exports: the SQF ↔ DLL commands below |
| `src/hook` | 2 | MinHook on D3D11/DXGI vtables, immediate and deferred contexts |
| `src/probe` | 2 | draw counts, timings, shader list and `shader_table.json`, camera finder, readback list |
| `src/capture` | 2, 8, 9 | records each frame's draws into a `FrameSnapshot` |
| `src/d3d12` | 3 | D3D12 device on Arma's adapter, shared textures and fences, compose before the UI, F11 switch |
| `src/world` | 4 | map database and its cache |
| `src/assets` | 5 | meshes, LODs and textures captured from draws, cached per PC |
| `src/render` + `src/shaders` | 6, 7, 8, 9 | the renderer: GPU culling, ExecuteIndirect, materials, lighting, moving world, sky, water, particles |
| `src/viewmodes` | 10 | which view is on screen; fallback for modes not ready |
| `src/cutover` | 11 | stopping Arma's 3D draws per pass, answering readbacks |
| `src/safety` | 12 | version and BattlEye checks, fallback, crash marker |
| `addon/rtg_renderer` | 4, 5, 10, 11, 12 | SQF: map scan, per-frame state, capture trial, object distance with restore, settings page |

Interfaces between them are the headers in each folder. Change a header only with every user of it.

## One frame

1. Arma's threads issue D3D11 calls. `hook` sees each one, `capture` records it into the frame being written.
2. SQF's `EachFrame` handler calls `"rtg_renderer" callExtension ["frame", [...]]` with the camera,
   view mode, sun, weather and `diag_frameNo`.
3. At Present, the snapshot is handed over (`FrameExchange`, triple buffered, never blocks Arma).
4. Our render thread picks up the latest snapshot. Jobs on all spare cores prepare instance data, stream
   assets and record command lists. The GPU culls and draws into the shared colour texture, then signals.
5. On Arma's next frame, at the first interface draw, `interop::composeBeforeUi` waits on the fence
   (GPU side only) and copies our image over Arma's 3D image, if the switch is on and the view is handled.
   The interface then draws on top as usual. Arma keeps its own swap chain, so alt-tab, resizing and
   fullscreen keep working as they do now.

This is one frame of latency for the 3D image. Package 11 removes it by rendering from the current
frame's snapshot once Arma's 3D draws are stopped and the snapshot is ready earlier.

Plan change: the plan said the shell takes over presenting. Keeping Arma's swap chain and composing
before the UI gives the same result with less risk. Taking over presenting stays possible later.

## Threads and cores

- Arma's threads: hooks only record. Target: under 0.3 ms main-thread cost (Gate 3).
- Our render thread: one, owns the D3D12 queue submissions.
- Job workers: logical cores minus two. Culling prep, streaming, decompression, LOD generation,
  command list recording (one list per worker, then one ExecuteCommandLists).
- The GPU does per-instance and per-cluster culling, so CPU cost doesn't grow with object count.

## SQF ↔ DLL commands

`"rtg_renderer" callExtension [command, [args]]` returns a string. Batches stay under 10 kB per call.

| Command | Args | Returns |
|---|---|---|
| `init` | profile name, `productVersion`, `worldName`, map version hash | `ok` or `off:<reason>` |
| `status` | | JSON: state, reason, fps, timings, counts |
| `frame` | camera pos ASL (3), dir (3), up (3), fovY, view mode, sun dir (3), overcast, fog, rain, dayTime, frameNo | `` |
| `mapBegin` | world, version | `cached` or `scan` |
| `mapBatch` | `[[model, x, y, z, dx, dy, dz, ux, uy, uz, scale, flags], ...]` | count stored |
| `terrain` | cell size, samples, first sample index, up to 400 heights | `` |
| `mapEnd` | | `ok` |
| `mapChange` | model, x, y, z, flags | `` |
| `assetNext` | | model path for the capture trial, or `` |
| `assetBegin` / `assetEnd` | model path (`assetBegin` once for the baseline, then once per distance step) | `` |
| `mapCheck` | model paths | `ok` or `encrypted:<path>` |
| `set` / `get` | key, value (`get cutOverActive`: `1` only while cut-over is really in effect) | value |
| `force` | `[key, value]` pairs from the server: `quality`, `cutOver`, `newImage`, `enabled` (off only), any `fx.<name>` at any of its levels, `preset` 0..2 (every fx key at that preset's level). A forced fx level is what the player gets and also their ceiling: they can set the key lower, never higher. Memory only, never saved; no pairs clears it | `ok` |
| `set` / `get` `fx.<name>` | level 0..highest of one optional part of the new image. Now: `fx.smaa` (0/1), `fx.reversedDepth` (0/1), `fx.terrainToEdge` (0/1). `get` gives the level in effect (0 while `enabled` is 0) | level |
| `set` / `get` `preset` | 0 Low, 1 Medium, 2 High: sets every fx key to the preset's level. `get` gives the preset in effect (the forced one while the server forces a preset), -1 when the levels in effect are no preset's; `get preset.forced`: the forced preset or -1 | preset |
| `get fx.<name>.max`, `get fx.<name>.forced`, `get fxKeys` | highest level the player can have now; forced level or -1; `name:highest,...` for the settings page | text |
| `shutdown` | | `ok`; unhooks and frees everything; `init` works again afterwards |
| `version` | | DLL version |
| `probeWrite` | | `ok`; writes the probe's files now |
| `reloadTable` | | `ok` after a person edited `shader_table_<version>.json` |
| `mapOff` | model path that was found encrypted | `ok`; off until the game restarts |

The DLL reports back through `ExtensionCallback` (name `rtg_renderer`, function `state`, data `off:<reason>`) for state changes.

The addon calls `shutdown` when the mission ends or the main display closes, so the hooks are never left
in place in the menus or the server browser.

## What is honest about this build

- Nothing here has run inside Arma yet. It compiles; the first real test is package 2 on a member's PC.
- Package 6 (materials) and 9 (sky, water, grass, particles) start as pass-through: draws the renderer
  doesn't understand are left to Arma. Coverage grows as `shader_table.json` grows.
- Gates still apply. Each package has its test in `docs/TESTING_A.md`, `TESTING_B.md` and `TESTING_C.md`. Passing a gate needs a member's PC.
