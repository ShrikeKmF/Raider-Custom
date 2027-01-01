# Testing: packages 4, 5, 10 and the SQF side of 11 and 12

Everything here needs a PC with Arma 3 2.22, BattlEye off, `-mod=@rtgRenderer`. Nothing in these
packages has run inside Arma yet. Two parts have been run outside Arma: the map database and asset
cache logic (add, dedupe, box query, change list, save, reload) and the LOD and meshlet builders, as
host-side tests with stand-in file and job code.

Log file: `<Arma profile>\rtg_renderer\rtg_renderer.log`. SQF messages go to the RPT with the prefix
`[RTG renderer]`. `call RTG_fnc_status` shows the DLL's status in a hint.

## Probe level

`["get", ["level"]] call RTG_fnc_ext` answers "probe" or "full". Anything but "full" is treated as
probe: the map is not scanned, the rescan near the camera and the object events are not installed, and
the capture trial refuses to start (nothing draws from them yet). The RPT says so once:
`[RTG renderer] probe level: no map scan, no rescan, no capture trial`. Packages 4 and 5 below need the
full level.

What the addon still does every frame at probe level is `RTG_fnc_frame` (camera, sun, view mode, one
extension call). Measure it in the debug console with `diag_codePerformance [{call RTG_fnc_frame}, [], 1000]`
and write the result down; it is expected to be well under 0.1 ms, but that has not been measured.

## Package 4: map database

The walk uses 50 m tiles and one engine query is one unit of work, so a frame goes over its budget by
at most one query of a 36 m circle (or one object). Check this at full level in thick jungle with the
probe's frame timings.

### One tile first

1. Start any mission on Altis in the editor. Stand in a village.
2. Debug console: `[] call RTG_fnc_scanTile`. The hint gives the tile's object counts and the time.
3. Check by eye that the counts make sense (walls and lamps are "other"). Check the returned entries:
   `(([] call RTG_fnc_scanTile) select 0) select 0` is `[model, "x", "y", "z", dir, up, scale, flags]`.
4. `[getPosWorld player, 100, true] call RTG_fnc_scanTile` sends the tile to the DLL. The object count
   the DLL reports (status, or the log) goes up by the same number; sending it twice must not change
   the count (objects are deduplicated by model and position to 1 cm).

### Whole map

1. Delete `<profile>\rtg_renderer\cache\Altis_*.mapdb`. Start the mission. The RPT says `full scan`.
2. Play or wait. At 1 ms a frame Altis takes tens of minutes (objects, then about 16.8 million
   terrain heights). "Build map cache now" on the settings page uses 8 ms a frame. Record the time
   and the frame-time cost while it runs.
3. A chat line says when it is finished. The log says `saved ...mapdb` with the size.
4. Restart the mission: the RPT says `state sweep (cached)` and the log gives the load time. Record it;
   it happens on Arma's script thread at mission start.
5. Change the mod list by a mod that touches the map (or fake it: rename the cache file): a scan must
   start again. A mod that only adds weapons must not start one.

### Overlay test (the gate for package 4)

Needs a debug overlay in the new renderer (request to engineer B, below). For each map object in view
within 300 m the overlay draws, in the new image, a small cross at the object's stored position and a
line along its stored direction, coloured by flags (vegetation green, building blue, rock grey, other
white, hidden or destroyed red). `MapDb::forEachInBox` gives the objects; the camera is the one the
probe recovered. F11 then flips between Arma's image and Arma's image with the overlay.

1. 50 fixed viewpoints per map (the package 1 baseline mission has a camera path; reuse its points, and
   add towns, forest edges, a harbour and an airfield). Altis first, then the other maps the group plays.
2. At each viewpoint take a screenshot with the overlay on.
3. Pass: no object in Arma's image without a cross, no cross without an object, and no cross more than
   0.1 m from the object's origin (judge on objects within 30 m, where 0.1 m is several pixels).
4. Fail cases to look for on purpose: objects on the map's edge, objects on steep slopes (direction and
   up vector), scaled objects, bridges and piers, objects a mission has hidden.

Known limits to check during this test:
- Positions cross from SQF as text with 3 decimals of a single-precision number: about 2 mm at 30 km.
- Objects outside the map square are not scanned.
- `nearestTerrainObjects` types decide the flags; anything not in the plant, rock or building lists is
  "other". The flags do not affect where the object is.

### Destroyed, hidden and replaced objects

1. Destroy a house with a charge. Expect in the log a change for the old object and an added object
   (the ruin). Write down whether `BuildingChanged` fired, and whether `EntityKilled` fired as well.
2. Knock a tree over with a vehicle, and a wall, and a street lamp. Write down which of them
   `EntityKilled` reports (this is the unknown listed in `fn_events.sqf`), and how long the rescan near
   the camera takes to report the rest (a round of the rescan is 144 cells of 50 m, one query every
   fourth frame: about 10 s at 60 fps, within about 300 m). Check with the probe's timings that no frame in the round stands out.
3. `hideObjectGlobal` on a house from the debug console: reported within a couple of seconds near the camera.
4. A mission using the Eden "hide terrain objects" module far from the player: the state sweep after a
   cached start must report those objects; time how long the sweep takes to reach them.
5. Restart the mission: every change is forgotten (the cache file never stores mission state).

## Package 5: asset cache and the capture trial

### What the trial has to prove

After each model the log has one JSON line from `trial` and four plain lines:

| Proof | Log line | Pass |
|---|---|---|
| 1. A draw can be matched to its model | `1 draw-to-model` | `yes`, `drawsPerStep` above zero at every step, and the same piece count when the same model is run twice |
| 2. Every detail level can be got | `2 detail levels` | `piecesPerStep` / `trianglesPerStep` change with distance (Arma's LODs seen). If they do not, the trial distances need changing, or LODs are generated |
| 3. Full-resolution textures | `3 textures` | sizes `settled before the end`, and `largestTexture` equals the size of the model's texture as an artist tool shows it for a non-encrypted vanilla model |
| 4. Data loaded before the hooks | `4 loaded before the hooks` | the "read back" counts equal the totals |

Also in the JSON:
- `framesWithRanges` against `framesGuessed`: guessed means the frame recorder's snapshot did not line up
  with the trial's draws, and the whole index buffer was taken as one piece. It should be zero.
- `keyAgree`, `keyDisagree`, `keyMissing`: whether the hash of a buffer read back from the GPU equals the
  content key the frame recorder made when the buffer was created. `keyDisagree` above zero means the
  two sides hash different bytes, and the renderer could not find a cached mesh from a live draw.
- `positionLayoutKnown`: zero until `shader_table.json` names the position input of the model's
  vertex shader. Until then meshes have no bounds, no generated LODs, and meshlets by index order only.

### Steps

1. Probe (package 2) has run and `shader_table.json` exists; without it the trial still runs but
   proof 2's generated LODs and the bounds are skipped.
2. Scan Altis (package 4) so the DLL knows which models the map uses, most used first.
3. Editor, Altis, clear weather, midday. Settings page, "Capture models". The camera goes to the sky off
   the map corner. First run one model only: `[1] spawn RTG_fnc_assetTrial`, and read its log lines.
4. Run the same model again after deleting `<profile>\rtg_renderer\cache\assets`: the piece count and
   the mesh keys in the log must be the same (content keys are stable).
5. Things to try if a proof fails:
   - proof 1 fails with zero draws: the model is not being drawn (too far, or the camera is wrong);
   - proof 1 gives hundreds of pieces: something else appeared after the baseline (clouds, a bird, the
     terrain loading); raise the baseline frames or move the camera;
   - proof 3 says `STILL CHANGING`: raise the 120 frames of the nearest step in `fn_assetTrial.sqf`.
6. Check a terrain tree and the same model made by `createSimpleObject` use the same buffers: with the
   frame recorder running in a forest, `meshKeyForDraw` for the forest's draws should hit meshes cached
   by the trial. If terrain objects are drawn from different buffers than simple objects, the trial's
   idea does not hold and the capture has to be done in place instead. This is the biggest open risk.

### The 200 most-used Altis models

1. `[200] spawn RTG_fnc_assetTrial` (the settings button does the same). About 4 seconds a model.
2. Afterwards `status` gives models, meshes, textures and bytes on disk. Record them.
3. Count how many of the 200 passed all four proofs. List the ones that did not, by reason.
4. Restart the game: the cache index loads, no model is asked for twice, failed models are not retried
   (delete `cache\assets\index.bin` to retry them).
5. Record the frame time during the trial's copy and readback frames (the log has the trial times; use
   the probe's frame timings). The copies are budgeted at 64 MB and the readback at 16 MB a frame, and
   `Map` is always called with "do not wait"; there should be no frame over twice the normal time.

Not done yet: flat billboards (impostors) for distant trees. There is a TODO in
`assets/capture_trial.cpp`; it needs the renderer to draw a cached model first.

### Encrypted content

The rule: nothing from an encrypted (EBO) addon is captured or cached, and the mod stays off on maps
built from such content. What is actually checked, and the gap:

- Level 1 cannot see which file a model came from: SQF has no command for it, and Arma's files and
  memory are not read. The DLL holds a list of model path prefixes of Creator DLC known to ship
  encrypted (`assets/blocklist.cpp`), extended by `<profile>\rtg_renderer\ebo_blocklist.txt`. SQF has
  no prefix list of its own. For the models it samples at mission start, and for every model the map
  walk meets, it makes two checks the first time it sees the model: the path is put to the DLL
  (`mapCheck`), and the object is put to `getAssetDLCInfo`, whose app id is compared with the Creator
  DLC app ids in `fn_init.sqf` (`RTG_eboAppIds`). Either hit switches the renderer off for the session.
- The DLL enforces it by itself as well: the map database drops objects with a listed model path
  (never stored, never written to the cache file, and left out when an older cache file is loaded);
  the asset cache refuses to bind such a model, and at every start deletes the mesh and texture files
  of models that have since been listed; the capture trial refuses to start for one and checks again
  before it stores anything.
- **Textures are judged by model path only.** A texture has no path at the Direct3D level. It counts
  as encrypted when the model it was captured with is. A texture file shared by a listed and an
  unlisted model is kept, for the unlisted one.
- The built-in list was written from memory of each DLC's folder names and has not been checked against
  an installed game. An encrypted addon with a prefix not on the list would be captured. That is the gap.
- To close it by hand: in the game folder list every `*.ebo` file (`dir /s /b *.ebo`). For each DLC
  folder that has any, load one of its objects in the editor, run `getModelInfo cursorObject`, and
  compare the start of the path with the list. Add missing prefixes to `ebo_blocklist.txt` (one prefix a
  line, read at each mission start) and to `assets/blocklist.cpp`.

Tests:
1. With S.O.G. Prairie Fire loaded, start a mission on Cam Lao Nam: chat says the renderer is off until
   the game is restarted; no models are queued for the trial; `cache\assets` gets no new files and no
   `.mapdb` file is written.
2. On Altis with the DLC loaded, place a Prairie Fire building in the editor: the log's object count does
   not include it, and `"vn\..." call RTG_fnc_isEncrypted` is true.
3. In the log, `refused: encrypted content` appears if a trial is started by hand for such a model:
   `["assetBegin", ["vn\some\model.p3d"]] call RTG_fnc_ext`.
4. Purge: capture a vanilla model, note its files in `cache\assets`, add its path prefix to
   `ebo_blocklist.txt`, start a mission. The log says one model dropped and how many files were deleted;
   the files are gone; the map log says how many cached objects were left out, and the `.mapdb` file is
   written again without them. Remove the line afterwards.

## Package 10: view modes

Only the plain first/third-person view is handled by the new renderer for now. Every other mode must
show Arma's own image, with no black frame when switching. Status shows the mode the DLL sees; the log
has a line for each change (`viewmode: world -> map`).

| Do this | Mode the log should show | New image shown |
|---|---|---|
| Walk around, first and third person | `world` | yes |
| Right mouse button zoom, no optics | `world`, and the field of view in status gets smaller | yes |
| Aim down any sight (iron sights too), binoculars, a vehicle gunner sight | `optics` | no |
| Night vision goggles | `nightVision` | no |
| Thermal sight (vehicle or handheld) | `thermal` | no |
| Open the map (M) | `map` | no |
| Briefing screen before the mission | `briefing` | no |
| Zeus interface (Y) | `zeus` | no |
| Eden editor | `eden` | no |
| Virtual arsenal (BIS) | `arsenal` | no |
| Spectator (EG spectator; ACE spectator if loaded) | `spectator` | no |
| Loading screen, respawn screen, main menu | `loading` | no |
| UAV terminal camera, remote-controlled unit | `unknown` | no |
| The capture trial | `unknown` | no |

Aiming counts as `optics` even with iron sights, because `cameraView` is "GUNNER" for both. That is
on the safe side; it means the new image drops out whenever the player aims until the optics mode is
finished and switched on (`setModeReady`).

Things SQF cannot see, to check by eye:
- Picture-in-picture (vehicle screens, mirrors): SQF has no per-frame signal. The frame recorder labels
  those passes; the main image is still `world`. Check screens and mirrors still show Arma's image.
- ACE arsenal and other mods' full-screen cameras: not detected; they report `world`. Note any that
  look wrong so a check can be added.
- Vehicle gunner with thermal on: confirm `currentVisionMode player` reports 2 there; if not, the mode
  will read `optics`, which still falls back.

Field of view check: stand still, note `fovY` from status, then compare with the value from the probe's
recovered projection matrix. They should agree within 1 percent, at normal view, zoomed, and in third
person. The SQF value is measured with `worldToScreen` (see `fn_frame.sqf`); if it is off by a constant
factor on triple-screen or unusual interface-size settings, note the settings.

Sun check: status sun direction against the shadow of a tall pole at noon, sunrise and 16:00, and at
night against the DLL's value from Arma's constants once known. The SQF value is a formula, not Arma's own.

## Package 11 (SQF side): object view distance

The distance is lowered only while the DLL answers `"1"` to `["get", ["cutOverActive"]] call RTG_fnc_ext`
(renderer running, view handled, Arma's draws really being skipped). The cut-over setting alone does
not lower it. It is checked about once a second.

1. Note your object view distance (video options). Turn cut-over on while the new image is NOT in
   effect (F11 on Arma's image, or no shader table yet): `getObjectViewDistance` must stay your own value.
2. With cut-over really in effect (`cutOverActive` is `"1"`): within a second the RPT says
   `object distance 2500 -> 800 (saved for restore)`.
3. Each of these must bring your own value back within about a second: F11 to Arma's image; opening the
   map; looking through a scope (a view the renderer does not handle); switching cut-over off;
   switching the renderer off. Going back the other way lowers it again.
4. End the mission normally: restored. Repeat with abort from the Esc menu, with a multiplayer mission
   ending, and with being kicked from a server.
5. **Crash case.** With the distance lowered, kill `arma3_x64.exe` from Task Manager. Start the game,
   start any mission: a chat line says the object view distance was restored, and the value is your own.
6. Fallback: force a fallback (engineer A's test switch). Within a second the distance is restored and
   a chat line says the renderer fell back.
7. Collision: with the distance lowered, drive into a house 1500 m from where you started. It must stop
   the car (nothing is ever hidden with `hideObject`).

## Package 12 (SQF side): settings, forced settings, shutdown, BattlEye

Settings page:
1. Esc menu has an "RTG RENDERER" button at the bottom left; Ctrl+Shift+F11 opens the same page.
2. Each box and the quality list change the DLL's value (`["get", ["quality"]] call RTG_fnc_ext`), and
   the values are still there after restarting the game.
3. "Status" shows the JSON. The page shows the log path.

Video menu (stage 3.1):
1. The page fits on screen at every interface size. It has one row per key in `["get", ["fxKeys"]]`,
   and "Renderer quality" is a separate row.
2. Each selector changes the DLL's value: `["get", ["fx.smaa"]] call RTG_fnc_ext`.
3. Choose Low, Medium, High in turn: every selector moves to the preset's level and `get preset`
   answers 0, 1, 2. Change one selector: the preset shows Custom (`get preset` is -1).
4. Values are still there after restarting the game.
5. With "Renderer on" unticked the selectors show Off (the DLL reports the level in effect). Write down
   whether that reads well, or whether the page should show the saved level instead.
6. Server: `[[["fx.smaa", 0]]] remoteExec ["RTG_fnc_forced", 0, true];` greys that selector with "set by
   the server" on every client, an open page included; the others stay free. Forced to 1 instead: the
   row is marked but the player can still choose Off, never more than the forced level.
7. `[[["preset", 1]]]` from the server: the preset row is marked and offers Low, Medium and Custom only;
   every video row is marked, each offering levels up to Medium's. With `[[["preset", 0]]]` the preset
   row is greyed.
8. `[[["fx.nothing", 1]]]` from the server: nothing is marked, no chat line, and the RPT has
   `forced settings the DLL did not accept: fx.nothing`.
9. Remove a line from `fn_fxKeys.sqf`: the row is still there, labelled with the key's name.

Main menu: start the game and stay in the main menu for a minute. The DLL log has no `init` and no
hooks-installed line (the menu's background world has no mission display, so SQF never calls the DLL).

Shutdown and restart:
1. End a mission (and separately: abort it, get kicked). The RPT says `shutdown sent` once; the DLL log
   shows it unhooking. The main menu runs at Arma's normal frame rate.
2. Start another mission in the same game session: `init` answers `ok` again, the map comes from the
   cache, and the new image works as before. Repeat five times and watch memory use for a leak.
3. End a mission in the middle of a capture trial and of a map scan: no crash, and both can be started
   again in the next mission.

Admin forced settings (only the server can force):
1. On a dedicated server (or host), run
   `[[["cutOver", false], ["quality", 1]]] remoteExec ["RTG_fnc_forced", 0, true];`
2. Every client gets a chat line naming the forced settings; those controls are greyed out;
   `["cutOver", true] call RTG_fnc_set` returns false; `["get", ["cutOver"]] call RTG_fnc_ext` is `"0"`.
3. A client that joins later (JIP) gets the same values at start.
4. From a **client**, run the same `remoteExec` line (and `[[["quality", 2]]] call RTG_fnc_forced`):
   nothing changes on any machine, the host included (a call remote-executed onto the host by a client
   is refused there too), and the receiving machines' RPT says
   `forced settings ignored: not from the server`.
5. Run the mission with its own `CfgRemoteExec` in `description.ext` and without the `RTG_fnc_forced`
   entry: the server's call does not arrive. Add the entry from `addon/README.md`: it does.
6. `[[["enabled", true]]]` from the server changes nothing (the DLL only accepts forcing it off);
   `[[["enabled", false]]]` switches the mod off on every client.
7. `[[]] remoteExec ["RTG_fnc_forced", 0, true];` lifts them: the controls are free again.
8. **Forced values do not persist.** Leave the server, start a single-player mission: the player's own
   values are back (`get` shows them, the page is not greyed out), and `settings.ini` in the profile's
   `rtg_renderer` folder never contained the forced values.

BattlEye:
1. Start the game with BattlEye on. Expect one chat line: the renderer is off because the DLL did not
   load. Nothing else happens: no frame handler, no scan, no settings key.
2. If BattlEye lets the DLL load (a whitelisted build) but its client module is in the process, the
   DLL answers `off:` with the BattlEye reason and the chat line shows it.
3. In both cases the frame rate and image are exactly Arma's own.

Unknown game version: change the supported version list (engineer A) so the current build is not on
it; expect `RTG renderer is off: ...` and nothing else.
