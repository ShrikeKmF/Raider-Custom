# Testing: probe, hooks, cut-over, safety (engineer A's parts)

Covers `src/core`, `ext`, `hook`, `capture`, `probe`, `cutover`, `safety`.

**Nothing here has run inside Arma 3.** The DLL compiles and links (clang-cl and the Windows SDK on
Linux); the JSON reader, the SQF argument reader, the pointer map, the snapshot pool and the frame
exchange were run natively under ThreadSanitizer. Every step below is the first real test of its part.

All files are under `<profile>\rtg_renderer\` (`Documents\Arma 3\` for the default profile,
`Documents\Arma 3 - Other Profiles\<name>\` otherwise, or the `-profiles=` folder).

## 0. Before the first run

1. BattlEye off (launcher: untick BattlEye). With BattlEye on the DLL either is blocked by BattlEye or
   refuses by itself; neither is a fault.
2. Put `rtg_renderer_x64.dll`, `supported_versions.txt` and the Agility SDK files next to each other in
   the mod folder.
3. Start the game once. `init` answers `off:this Arma 3 version is not in supported_versions.txt` and
   `rtg_renderer.log` has the line `game version a.b.c.d: not in supported_versions.txt`.
4. Add that exact version to `supported_versions.txt` as `a.b.c.d probe`. Restart.

A version marked `probe` can never run the renderer or cut-over, whatever the settings say.

## 1. Running the probe (package 2)

1. Start the baseline mission (`package1`), wait for the mission to load, then play the fixed route for
   at least five minutes: look around in every direction (the camera finder needs the view direction to
   change), walk, drive, use optics, open the map once.
2. Leave the mission normally. Files are also written every 10 s while playing, and on
   `"rtg_renderer" callExtension ["probeWrite", []]`.
3. Send back the whole `probe\` folder and `rtg_renderer.log`. The `probe\shaders\*.dxbc` files are
   Arma's compiled shaders as it handed them to Direct3D; they are only for the person correcting the
   table and stay within the group.

### What the files say

| File | Read it for |
|---|---|
| `summary.txt` | everything on one page: start here |
| `probe_<date>.csv` | one row per frame: draw counts, passes, command lists, draws per pass kind; on sampled frames (every 30th) the CPU times |
| `passes_<date>.csv` | sampled frames: GPU milliseconds per span of draws, with the size and kind of the target the span starts in |
| `shaders.json` | the draft of `shader_table.json`: one entry per shader seen drawing, most used first |
| `readbacks.csv` | everything Arma read back from the GPU: which query type or texture, how often |

Lines of `summary.txt` that decide what happens next:

- **draws using a shader created BEFORE the hooks went in.** These draws have shader key 0 and can never
  be identified. If this is more than a few percent, the extension loads too late: it has to be called
  earlier (a `preStart` function), or level 1 cannot see those shaders at all. This is the first number
  to look at.
- **recorded on deferred contexts / command lists per frame.** Tells whether Arma records on worker
  threads. Coverage cannot be measured for those draws (the line "coverage was measured for ... %").
- **first interface draw found in ... % of frames.** Below about 95 % the structural guess is not good
  enough and the interface shaders must be marked `"role": "ui"` in the table.
- **with camera data from SQF.** Zero means the `frame` command is not arriving.

### From `shaders.json` to `shader_table_<version>.json`

Each entry has what Direct3D reports as fact (`inputs`, `reflection` with Arma's own buffer and variable
names if the shaders carry them, `seen`) and the probe's guesses (`cb.world`, `cb.bones`, `cb.view`,
`cb.proj`, `cb.viewProj`, each explained in `notes`). The probe never guesses `role`, `material` or
`textures`; a person fills those in, checks the guesses, sets `"confirmed": true`, and saves the file as
`<profile>\rtg_renderer\shader_table_<game version>.json`. `callExtension ["reloadTable", []]` reads it
again without a restart.

Matrix kinds: `float3x4` (axes in rows, translation in the 4th column), `float4x4` (translation in the
4th row), `float4x4t` (translation in the 4th column).

How the guesses are made, so they can be judged:
- camera: a 4x4 whose rotation rows or columns match the SQF camera direction and up vector (`view`), or
  whose diagonal matches the field of view and aspect (`proj`), or with a unit row/column equal to the
  view direction (`viewProj`). Needs three sampled frames; "camera direction did not change, weak" means
  the tester did not look around.
- object matrix: a place in a vertex shader's constant buffer that holds a rotation with uniform scale
  and whose value differs between draws of the same frame. Non-uniformly scaled objects fail this test.
- bones: four or more such matrices in a row.

## 2. Gate 2

Gate 2 number = `summary.txt`, "all three identified": the share of 3D draws (before the first interface
draw, not full-screen) in sampled frames where the loaded table gives
1. a role for the vertex or pixel shader,
2. the object position: `cb.world`, `cb.bones` or `instanceWorld` on the vertex shader (not needed for
   sky, clouds, post-process),
3. material inputs: a `material` other than `unknown`, or at least one named texture, on the pixel shader
   (depth-only draws need none).

On the very first run the table is empty, so the number is 0 %; that run produces the draft. The gate is
measured on a second run with the corrected table. "position found by the probe's own guess" on the
first run shows how far the automatic part got. The "confirmed only" figure is the one to report.

## 3. Hook overhead (Gate 3: under 0.3 ms on Arma's main thread)

Three measurements, in this order:

1. **Whole-game cost.** Run the package 1 benchmark three times each with (a) the mod not loaded,
   (b) probe mode, (c) `enabled = 0` in `settings.ini` (DLL loaded, no hooks). Compare average and 1 % low
   frame times. (a) against (c) must be equal within noise. (a) against (b) is the cost of hooks plus
   counting.
2. **Per-call cost.** `summary.txt`: "of which our hooks: X ms (N ns per call)" for the immediate context.
   This is measured on sampled frames, which also record every draw in full and time every call, so it is
   an upper bound for probe mode. The timing itself adds four counter reads per call, part of which lands
   in the figure.
3. **Full recording cost** (what the renderer needs every frame): on a version marked `full`, with the
   renderer running, repeat the benchmark and compare with (a). The recorder's cost grows with draws and
   with constant-buffer uploads per frame; `probe_*.csv` gives both counts (`draws`, `buffer_writes`).

If (3) is over budget, the first things to try are in the report to the lead: recording constant buffers
only for slots the table names, and not recording passes the renderer does not use.

Also check once: `rtg_renderer.log` line "context methods: N use the same function for immediate and
deferred contexts, M have their own", and that no "shares its function with another method" error is
logged (that would mean the hooks refused to install on this Windows build).

## 4. Cut-over (package 11)

Needs: a version marked `full`, a confirmed table, the renderer drawing at least one pass kind.

1. `settings.ini`: `cutOver = 1` (or the settings page). The log says "cut-over on" and the file
   `cutover_active.marker` appears.
2. Blocking is per pass kind and is switched by the renderer (`cutover::setPassBlocked`) only for kinds it
   draws. `status` → `cutOver.drawsSkipped` rises; `probe`-style counts show Arma's draw count falling.
3. For each blocked kind check: Arma's objects of that kind are gone from the original image (F11), the
   new image has them, the interface is intact.
4. Readbacks: compare `readbacks.csv` from before. With the default (draws inside occlusion queries are
   kept) `cutOver.queriesAnswered` stays 0. Look for: lens flares and the sun glare behaving, AI spotting
   unchanged over ten minutes, no popping objects.
5. Exposure: go from a dark building into sunlight. If brightness is stuck, Arma's luminance readback is a
   texture larger than 64x64 or not a staging texture; `readbacks.csv` shows which, and the limit is in
   `cutover/policy.cpp`.
6. Switch cut-over off in the settings page: Arma draws everything again within a frame, the marker file
   is gone, the object view distance is the player's own.
7. Kill the game from Task Manager while cut-over is on. Start again: the log says "the last session ended
   while cut-over was on", `get crashedLastTime` answers `1`, and SQF puts the view distance back.

Not built yet: an image with some kinds blocked and others (sky, water, particles) still drawn by Arma
needs the new image put under those passes. The call point exists (`cutover::setInjectFunction`); the
copy itself is the shell's and is not written.

## 5. Safety (package 12)

| Test | Expected |
|---|---|
| Start with BattlEye on | DLL not loaded, or `init` → `off:BattlEye is running...`; no `hooks installed` line in the log |
| Version not listed | `off:this Arma 3 version is not in supported_versions.txt`; no hooks |
| `supported_versions.txt` missing | same, plus a warning in the log |
| `enabled = 0` | `get state` → `off:switched off in the settings`; no hooks |
| Corrupt `shader_table_*.json` | error with a line number in the log; renderer draws nothing; original image |
| Graphics card without feature level 12_0 (or rename `D3D12Core.dll`) | `off:Direct3D 12 could not be started` (or the feature message); hooks removed; game plays normally |
| Alt-tab, change resolution, windowed ↔ fullscreen, several times | keeps working; log shows no error |
| Join a BattlEye server from a non-BattlEye session | within 2 s: `off:BattlEye is running`, hooks removed |
| `callExtension ["shutdown", []]` | log "hooks removed"; frame time equals the unmodded game |
| Any trip while playing | chat line from SQF, original image from the next frame, `get state` gives the reason, the game does not stutter or crash |

After any "off", the session stays off until the game is restarted; that is intended.

With ReShade, the Steam overlay, OBS or MSI Afterburner running, repeat "start" and "alt-tab": these also
hook Present, and the combination is untested.
