# Testing: probe, hooks, cut-over, safety (engineer A's parts)

Covers `src/core`, `ext`, `hook`, `capture`, `probe`, `cutover`, `safety`.

**Nothing here has run inside Arma 3.** The DLL compiles and links (clang-cl and the Windows SDK on
Linux); the JSON reader, the SQF argument reader, the pointer map, the snapshot pool and the frame
exchange were run natively under ThreadSanitizer. Every step below is the first real test of its part.

All files are under `<profile>\rtg_renderer\` (`Documents\Arma 3\` for the default profile,
`Documents\Arma 3 - Other Profiles\<name>\` otherwise, or the `-profiles=` folder).

## 0. Before the first run

1. BattlEye off (launcher: untick BattlEye). **Never start the game with BattlEye while this mod is
   loaded, and never join a BattlEye server from a session that has it loaded: unload the mod first.**
   The DLL refuses to start when BattlEye's client module is in the process, when the game was started by
   `arma3battleye.exe`, or when the command line names BattlEye, and it takes its hooks out within half a
   second if BattlEye's module appears later. That is a last line of defence, not a licence to try: the
   half second is real, and what BattlEye makes of a hooked game in that time is not ours to decide.
2. Lay the mod folder out as `docs/BUILD.md` lists it: `rtg_renderer_x64.dll` and
   `supported_versions.txt` side by side, the compiled shaders in `shaders\`, and the Agility SDK in its
   own subfolder `D3D12\D3D12Core.dll` (not next to the DLL).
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

With the renderer running, only the constant buffers the shader table names a field in are copied per
draw (none while the table is empty); probe samples still copy every declared slot.

In probe mode constant-buffer contents are kept only on sampled frames (and the frame before each).
A buffer Arma fills once and never again (a static per-material buffer, say) was last written on a frame
that was not kept, so it can be **absent from a sampled frame's draws**; the probe then finds no matrix
candidates in it. That is a limit of the cheap probe, not a fault in the table. `probe_*.csv` has
`cb_bytes_copied` per frame: 0 on plain frames, and on kept frames the bytes carried for Arma's uploads.

On kept frames Arma's DISCARD maps of constant buffers are handed our memory and copied forward at Unmap.
If that were ever wrong it would show as geometry flickering or jumping on exactly the sampled frames
(every 30th in probe mode): report it with the log.

After `shutdown` the log says "hooks removed, except the ones that note what Arma creates": between
missions the device's Create* hooks stay in so the next mission can identify shaders made meanwhile.
`set enabled 0`, any safety "off" and BattlEye appearing take those out too, within half a second.
Windows also tells the DLL the moment a `BEClient*.dll` is loaded: every hook passes straight through
from that instant, and the hooks are taken out of Arma's functions straight after by a separate thread
(the log then has "BEClient was loaded during the session" followed by "hooks removed"). This has never
run: we know no way to make BattlEye load into a game that was started without it. If the log has
"Windows would not report module loads", only the half-second check is working.

Columns for finding stalls, in every row of `probe_*.csv`: `present_ms` (our own work at the start of
the Present call before that frame), `ext_calls` and `ext_ms` (Arma's calls into the extension since the
last Present, and how long they took). A long `frame_ms` with all three small was not spent in our code
on the render thread or in an extension call. Timed rows also have calls and our time per kind of call
(`calls_upload`, `hook_ms_upload`, ... : upload = Map, Unmap, UpdateSubresource) and `timing_ms_estimate`,
what the timing itself adds: measured by timing a hook that does nothing, so it is a low estimate.
`summary.txt` has the same per kind, and our time with that estimate taken off.

`instanced_draws` and `instanced_with_data` (recorded frames): draws whose vertex shader, by the shader
table, takes per-instance data from a vertex buffer, and how many of them got those bytes. They are only
had when Arma fills that buffer whole (UpdateSubresource without a box) or through a DISCARD map, and the
buffer is at most 256 KB, for draws the renderer itself draws (not shadow or depth passes), and up to
4 MB of such buffer contents per frame. If the second number stays well under the first, Arma fills the buffer another
way and instanced objects will be missing from the new image: report both numbers.

In every mode some frames are timed call by call (probe: the samples and one plain frame in 256;
renderer: one frame in 32), and `status` → `timings.hookMsMainThread`
(`hookMsOtherThreads`, `hookTimedFrame`) gives our own time inside Arma's D3D11 calls for the newest such
frame. It includes part of the timing's own cost (four counter reads per call), so it is an upper bound;
timing every frame would cost more than the hooks do. `counts.recordsMadeAtBind` counts objects first seen
when bound (made while the hooks were out); it should stop rising a few seconds after `init`.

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

8. What `status` → `cutOver` must show: `active` (the same as `get cutOverActive`) is 1 only while Arma's
   draws are really being skipped. It needs three injected frames in a row first, and goes to 0 when F11
   shows Arma's image, when the view is one the renderer does not handle, or when an image is not ready;
   through such stand-downs shorter than two seconds it stays 1 so the view distance is not flipped.
   `injectFailures` must stay 0. Each failure is a log line "draws were skipped but the new image was not
   injected"; the third unblocks every pass, the eighth switches the renderer off for the session.
9. Hold F11 down, tap it quickly, open and close the map, look through optics: at no time may anything be
   missing from the screen. Blocked draws into the main view are only dropped after that frame's image
   went in; what can still be wrong for one frame after a failure is shadows (shadow-map draws are dropped
   from the start of the frame).

Known limits, by design until measured: draws Arma records on deferred contexts are never skipped, and
with Arma's render scale not at 100 % nothing is recognised as the main view, so cut-over stays inactive.

## 5. Safety (package 12)

| Test | Expected |
|---|---|
| Start with BattlEye on (do this once, on purpose, offline) | DLL not loaded, or `init` → `off:BattlEye is running...` with "started by the BattlEye launcher" or "BEClient is loaded" in the log; no `hooks installed` line |
| Version not listed | `off:this Arma 3 version is not in supported_versions.txt`; no hooks |
| `supported_versions.txt` missing | same, plus a warning in the log |
| `enabled = 0` at start | `get state` → `off:switched off in the settings`; no hooks |
| `set enabled 0` while running, then `1` | log "stopped: hooks out, renderer released", frame time equals the unmodded game; then "hooks installed" and "renderer started" again |
| `force [["enabled","0"]]`, then `force []` | the same stop and start; `settings.ini` unchanged; `force [["enabled","1"]]` is ignored with a warning |
| Profile name with `\`, `/`, `:` or `..`, or a profile whose folder is not found | `init` → `off:could not find the profile folder`; no file is written anywhere |
| Default profile that was renamed in the game (its name is no longer the Windows user's name, its files are still in `Documents\Arma 3`) | `init` → `off:could not find the profile folder`. Expected: start with `-profiles=<folder>` or use a named profile |
| Join a BattlEye server from a non-BattlEye session (once, on purpose) | hooks out within 0.5 s: `off:BattlEye is running`, log "hooks removed"; no `hooks installed` line after the mission starts there |
| `shutdown`, then `set` or `force` anything | nothing starts: no `hooks installed` line until the next `init` |
| Corrupt `shader_table_*.json` | error with a line number in the log; renderer draws nothing; original image |
| Graphics card without feature level 12_0 (or rename `D3D12Core.dll`) | `off:Direct3D 12 could not be started` (or the feature message); hooks removed; game plays normally |
| Alt-tab, change resolution, windowed ↔ fullscreen, several times | keeps working; log shows no error |
| `callExtension ["shutdown", []]` at any time, also twice, also before `init` | log "stopped: hooks out, renderer released"; frame time equals the unmodded game |
| Ten missions in a row (`shutdown` at each end, `init` at each start) | every start logs "hooks installed"; memory does not climb from mission to mission |
| Quit the game from the menu, with Alt+F4, and from the mission, each with the renderer running | the process ends at once: no hang, no crash dialog, no `cutover_active.marker` left |
| Any trip while playing | chat line from SQF, original image from the next frame, `get state` gives the reason, the game does not stutter or crash |

After a safety "off" (anything but `enabled = 0` or a forced off), the session stays off until the game is
restarted; that is intended.

The log never holds an absolute path or the profile's name; `get logPath` answers
`(profile folder)\rtg_renderer\rtg_renderer.log` for the same reason.

With ReShade, the Steam overlay, OBS or MSI Afterburner running, repeat "start" and "alt-tab": these also
hook Present, and the combination is untested.

## Video options (`fx.*` keys and presets)

None of this has run in the game. From the debug console, with the extension initialised:

| Do | Expect |
|---|---|
| `"rtg_renderer" callExtension ["get", ["fxKeys"]]` | `smaa:1,reversedDepth:1,terrainToEdge:1` |
| `set preset 0`, then `get fx.smaa`, `get fx.terrainToEdge` | `0`, `0` (Low); with preset 2 both `1` |
| `set fx.smaa 1`, then `get preset` | `-1`; settings.ini now has `preset = -1` and one `fx.` line per key |
| `set preset 1`, look at settings.ini | `preset = 1` and no `fx.` lines |
| `force [["fx.smaa", 0]]`, then `set fx.smaa 1`, `get fx.smaa`, `get fx.smaa.max` | `0`, `0`: forced off cannot be raised |
| `force [["fx.terrainToEdge", 1]]` with the key at 0, `get fx.terrainToEdge` | `1`: the forced level applies |
| then `set fx.terrainToEdge 0`, `get fx.terrainToEdge` | `0`: lower than forced is allowed; sending the same force again keeps it at 0 |
| `force [["preset", 0]]`, `get fx.smaa.forced` | `0` for every key at its Low level |
| `force []`, `get fx.smaa` | the player's own level again; settings.ini never held a forced value |
| `set enabled 0`, `get fx.smaa` | `0`: with the renderer off nothing of it is in effect, forced or not |
