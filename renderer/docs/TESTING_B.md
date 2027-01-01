# Testing: shell and renderer (packages 3, 6, 7, 8, 9)

Nothing here has run inside Arma yet. These are the tests to run on a member's PC, in order.
Each one says what to do, what to read, and what counts as a pass.

## Before you start

- BattlEye off, the addon loaded, `rtg_renderer_x64.dll` with its `shaders` folder next to it.
  Optional: a `D3D12` folder next to the DLL holding `D3D12Core.dll` from the Agility SDK.
- The log is `<Arma profile>/rtg_renderer/rtg_renderer.log`. Every 5 seconds the renderer writes
  three lines there: GPU time per stage, CPU time per thread, what was drawn and why the new image
  was or was not shown, and the shell's cost on Arma's thread.
- Keys (only while Arma's window has the keyboard):

| Key | Does |
|---|---|
| F11 | switch between the original image and the new one |
| Ctrl+Shift+F9 | keep Arma's current image as the reference |
| Ctrl+Shift+F10 | compare. Switch off: Arma's image with the reference. Switch on: new image with Arma's |

A comparison writes one line: `imagediff: mean … max … over-limit …%`. Values are 0 to 1
(1 = black against white). `over-limit` is the share of pixels above `imageDiffLimit` in settings.

- Use the package 1 mission (`RTG_Baseline.Altis`) for fixed views: it places the camera exactly and
  can freeze time, weather and simulation.

## Gate 3: the shell (package 3)

Pass means: with the shell running and drawing nothing of its own, the game looks and costs the
same as without it.

1. **Start-up.** Load the mission. The log must show `D3D12 device ready` with the runtime used
   (own Agility SDK or Windows), shader model 6.6 or higher and binding tier 3, then
   `shared textures WxH`. If it shows `off:` with a reason, that PC fails the feature check: note the
   graphics card, driver and Windows version.
2. **Agility SDK.** Note which runtime the log names. With the `D3D12` folder present and the log
   saying `Windows runtime`, copy the line that says why. This answers the open question of whether a
   DLL inside Arma can bring its own D3D12 runtime without Developer Mode.
3. **The image-difference limit.** Fixed view, time and weather frozen, simulation paused, switch
   off. Ctrl+Shift+F9, wait 2 seconds, Ctrl+Shift+F10. Do this at 5 views. Then restart Arma, load
   the same views, and compare a screenshot pair if you want a second opinion. Take the largest
   `mean` and `max` seen: Arma against itself. Set `imageDiffLimit` to twice that `max`
   (`"rtg_renderer" callExtension ["set", ["imageDiffLimit", "<value>"]]`).
   If two captures of a frozen view differ by more than about 0.02 mean, something still animates
   (grass, clouds, film grain): freeze it or pick another view.
4. **Pass-through.** Leave the shader table empty (or the map database empty). Press F11 on and off
   20 times while moving. Pass: no change on screen at all, no flicker, the log's `new image shown`
   count stays 0, and the report line says `not shown: shader table is empty`.
5. **Cost.** Run the package 1 benchmark route three ways: without the DLL, with the DLL and
   `probeOnly`, with the DLL fully on and an empty table. Read `compose on Arma's thread` in the log.
   Pass: CPU average under 0.3 ms, GPU average under 0.7 ms, and average FPS within the run-to-run
   spread measured in package 1.
6. **Window changes.** Alt-tab away for 30 seconds and back, switch windowed/fullscreen, change the
   resolution and the 3D resolution slider. Pass: no crash, no hang, `shared textures` is logged
   again with the new size, the original image is never disturbed.
7. **Exit.** Quit Arma from the main menu and with Alt+F4 while in a mission. Pass: Arma closes
   within its normal time both ways.

Known limit to check in step 4 or later: if the log says `composeBeforeUi called on a deferred
context`, Arma records its interface on a worker thread. The hook then has to call
`composeBeforeUi` on the immediate context just before it executes that command list.

## Package 6: materials and lighting

Needs a corrected `shader_table.json`, a complete map database and a filled asset cache.
Until sky, water and effects are covered, the new image is only shown with partial images allowed
(`Renderer::setAllowPartialImage`, development only); compare ground and objects, not the sky.

1. Pick 20 fixed views: 5 towns, 5 forests, 5 open terrain, 5 interiors or vehicles close up.
2. For each view, at noon, dusk (sun 5° up), night (full moon and no moon) and overcast 1.0:
   freeze, switch on, Ctrl+Shift+F10. Record `mean`, `max` and `over-limit`.
3. Pass: at every view and time `over-limit` is under 2 % of pixels and `mean` is under the limit
   from Gate 3. No view is brighter at night than the original (darkness must hide as much).
4. Read the report line `unknown materials`: every one of them is listed once in the log by its
   pixel shader key. None may be left for a pass; each needs a family in the table.
5. Tuning order when a view fails: sun colour and strength, ambient, exposure, then fog. The values
   come from Arma's own constant buffers when the table names `sunColor`, `ambient`,
   `ambientGround`, `fogColor`, `exposure`; anything not named is an approximation in
   `render/lighting.cpp` and `shaders/common.hlsli` and is expected to be off until fitted.

## Package 7: the static world

1. Altis, view distance 10 km, object view distance set by the mod, camera at 300 m above Kavala
   looking east, then on the ground in Kavala, then flying the package 1 route.
2. Read the report lines. Pass:
   - `GPU` total under 4 ms at 1080p on the group's typical PC,
   - `dropped` is 0 (a full list would mean clusters were left out),
   - `models N of N ready` and the image marked `complete` or failing only for sky/effects,
   - Arma's main thread: FPS not lower than the original at the same settings.
3. Occlusion: stand behind a large building facing it. `visible` and `clusters drawn` must fall to
   a small fraction of the open-field numbers. Step sideways quickly: nothing may pop in late
   (the second pass exists to prevent that).
4. Detail levels: walk towards a building from 1 km. No visible snap larger than the original's.
   If our switch is earlier or later than Arma's, adjust `lodBasePixels` / `lodErrorPixels`
   (`render/renderer.cpp`); far objects must not show less than the original (a bush that vanishes
   early is a visibility advantage).
5. Destroy a building and hide one by script: both must change in the new image within a frame or two.
6. Multicore: the report shows how many threads worked and the busiest one. While the map and assets
   load, all job workers should show time; in a steady frame most CPU time is small by design
   (the GPU does the culling). Note the numbers.

## Package 8: the moving world

Switch on, partial images allowed if needed.

1. **Two identical soldiers crossing.** Same class, same loadout, walking through each other's
   path at 5 m from the camera, then running. Pass: no trails, no swap of pose between them, no
   single-frame smear at the crossing.
2. **Spinning rotor.** Helicopter on the ground, engine on, camera 10 m away, then in flight.
   Pass: the rotor is drawn once, no ghost copies, the body is steady.
3. **Recoiling weapon.** First person and third person, full-auto fire. Pass: weapon and hands
   stay together, no trailing copy of the weapon.
4. **Vehicles.** Drive a car past the camera at 100 km/h; a tank turning its turret.
5. Read `not understood` and `loading` in the report: both 0 for a pass. `not understood` draws are
   ones the table does not explain (no `world` field, no cached mesh, instanced without an array);
   they are never drawn wrongly, they keep the frame on Arma's image.
6. Motion vectors have no visible effect yet (TAA is stage 2). Check them in a GPU capture (PIX):
   target `rtg motion` must be zero for a still camera and still scene, and smooth across a moving soldier.

## Package 9: sky, water, grass, particles, decals

At level 1 these stay Arma's. The rule: smoke, grass, fog and darkness hide as much as in the original.

1. **Default behaviour.** With these passes not in the table, the report says
   `sky, water or effects are still drawn by Arma` and the new image is not shown. Pass: that is
   what happens; nothing of ours replaces them.
2. **Side by side, when an effect is switched over.** Two PCs or two runs, same fixed view:
   a soldier target at 50, 100 and 200 m behind (a) a smoke grenade at full bloom, (b) tall grass
   with the camera prone, (c) fog 0.6, (d) night with no moon.
   Screenshot original and new. In an image editor, measure how many pixels of the target differ
   from the background by more than the Gate 3 limit. Pass: the new image shows no more of the
   target than the original in all four cases.
3. Captured particle or decal draws are only taken over when both of their shaders are marked
   `"confirmed": true` in the table and the pixel shader's material is `particle_alpha`,
   `particle_additive` or `decal`. Anything else stays Arma's.

## Injection: Arma's sky, water and effects on top of the new world (with package 11)

Off by default. It only runs when the cut-over setting is on, cut-over is enabled, and at least one
pass kind is stopped while another 3D kind is still Arma's. The new colour and depth are then drawn
into Arma's own targets just before Arma's first remaining 3D draw, and Arma draws the rest on top.

Nothing here has run on a GPU yet. These are the things to check, in this order:

1. **It stays off.** Cut-over off: the log has no `inject` lines; behaviour is as in Gate 3.
2. **First injection.** Stop one covered kind (for example opaque) on a daylight view with sky.
   The log prints one `inject` line with Arma's target size, formats and sample count. Write that
   line down: it is the probe data this step was missing. If it prints a refusal instead, the
   reason is in plain words and Arma's targets were not touched.
3. **Depth.** Stand behind a wall with smoke or water beyond it. Pass: Arma's smoke and water are
   hidden by our wall exactly where the wall is, and visible beside it. If Arma's effects show
   through everything or are hidden everywhere, Arma's depth at that point does not use the
   projection the camera finder recovered (range or direction): report it, do not use injection.
4. **Brightness.** Compare with the original using the Gate 3 image difference. If Arma's target is
   a floating-point format, our image is converted to linear light but Arma's exposure and tone
   curve are not undone, so a brightness difference is expected until the probe has measured them.
5. **Anti-aliasing.** With Arma's AA on, the target has several samples; every sample of a pixel
   gets the same colour and depth, so our edges are not smoothed there. Pass: no crash, no holes.
6. **3D resolution.** Set Arma's sampling to 50 % and 150 %. Pass: the image still lines up.
7. **State.** After a minute with injection on, Arma's remaining passes look as they do without
   it (no missing textures, no wrong blending): everything the draw changes is put back.

Known limits: the image is one frame old (as with composing); the recorder calls the injection once
per frame, so if Arma's first remaining 3D draw is for another view (picture-in-picture, a
reflection) the call is refused and that frame has no injection; a frame is refused if any draw
the renderer does not cover comes before the injection point.

## What the renderer reads from shader_table.json

| Where | Name | Meaning |
|---|---|---|
| shader `role` | `opaque`, `terrain`, `vegetation` | drawn by the new renderer |
| | `transparent`, `particles` | drawn only if confirmed and of an effect or glass material |
| | `water`, `sky`, `clouds` | kept by Arma |
| VS `cb` | `world` | object transform. Kinds: `float3x4`, `float4x3`, `float4x4`, `float4x4t`, with `[]` and `count` for instanced draws |
| | `bones` / `bonesWorld` | bone transforms applied before the object transform / instead of it |
| VS `inputs` | `position`, `normal`, `tangent`, `uv`, `boneIndices`, `boneWeights` | by these names, or by semantic (POSITION, NORMAL, TANGENT, TEXCOORD0, BLENDINDICES, BLENDWEIGHT) |
| PS `material` | `normal_specular`, `layered_building`, `alpha_cutout_foliage`, `skin`, `glass`, `terrain`, `plain`, `particle_alpha`, `particle_additive`, `decal` | anything else is drawn with the plain fallback and logged |
| PS `textures` | `albedo`, `normal` or `normalAG`, `specular`, `macro` / `mask` / `ambientShadow`, `detail` / `layer` | texture slots |
| PS `cb` | `baseColor`, `specular`, `alphaRef` | material constants |
| any `cb` | `sunColor`, `ambient`, `ambientGround`, `fogColor`, `exposure` | light, taken from Arma when named |

### Added for the first real table (game 2.22)

- Input named `instanceWorld` in a vertex stream other than slot 0 (three float4 rows): per-instance
  transforms. Needs cb `instanceParent` (matrix); world = parent x rows. Such draws are only taken
  once the capture records the stream's bytes; until then they stay Arma's.
- cb `uvTransform` (`float4[]`, count 2 or more): rows that turn a texture coordinate stored as whole
  numbers (`R16G16_SINT`) into uv. Without it those meshes are drawn with no texture coordinates.
- cb `uvSet` (float): below 0.5 the rows are for the first texture coordinate, otherwise the second.
- cb `boneFirst` (`float`, or `float/255` when the shader is handed n / 255): first bone of the draw
  in `bones`. cb `boneTextureRow` (float, n / 255): 0 or more = bones in a texture, the draw stays Arma's; negative = `bones`.
- Normals and tangents stored as plain bytes (`R8G8B8A8_UINT`) are unpacked as v x 2 / 255 - 1.

## Stage 2.1: own reversed depth and SMAA (`fx.reversedDepth`, `fx.smaa`)

Nothing here has run on a GPU yet. Each key is off at level 0; switch it with `set` and watch the log.

1. **Reversed depth, far away.** Key off, stand on high ground looking at land 10 km away (with
   `fx.terrainToEdge` on): note any flickering where surfaces meet. Key on: pass when the flicker is
   gone and nothing near the camera has changed. The Gate 3 image difference between key off and on,
   on a near scene, must stay under the limit.
2. **Reversed depth under Arma's passes.** With cut-over injection on, repeat the injection depth test
   (wall, smoke and water beyond it) with the key on and off. Pass: the same result both ways. Our
   depth is turned back into Arma's own before it goes in. Our far plane is Arma's far plane (the
   server's view distance), so nothing is drawn or injected beyond it.
3. **SMAA, quality.** (SMAA runs only on an image that replaces Arma's whole frame, not on one injected
   under Arma's remaining passes.) Fixed view with fences, wires and roof edges. Screenshot with the key off and
   on. Pass: stair-steps on edges are smoothed, text and fine texture detail are not blurred.
4. **SMAA, cost.** The 5 s report prints `finish x ms` in the GPU line. Cost = that figure with the
   key on minus off, at 2560x1440 on the weakest PC. Pass: under 0.5 ms. Record all three PCs.
5. **Fair play.** Re-run package 1's visibility test (soldier at range, through foliage) with SMAA on.
   Pass: no more of the target is visible than in the original.

## Stage 2.5: land to the map edge (`fx.terrainToEdge`)

Level 1 or 2 (2 = finer grid). Needs the `terrain` heights in the map database; the log prints
`land to the map edge: N x N tiles` when the mesh is ready (built once per map, in the background).

1. **To the view distance.** From a high point or an aircraft, look across the map. Pass: land is drawn
   out to Arma's view distance (the server's) and stops there, exactly where Arma's own far plane is.
   For fair play nothing is drawn beyond it; going to the map edge past the view distance needs a
   server-side opt-in that does not exist yet.
2. **No gaps.** Fly low and fast across hills. Pass: no holes and no cracks between tiles, near or
   far, and the far land never shows through the detailed ground near the camera. Where the detailed
   terrain ends, a small step down to the far land is expected (the far land always sits at or below
   the true ground); a hole is a failure.
3. **Cost.** GPU and CPU ms from the 5 s report with the key on and off, and video memory: about
   30 MB at level 1, 65 MB at level 2 for a 4096-sample map.
4. **Fair play.** Set the view distance low on the server and confirm no land shows beyond it with the
   key on, on both the composed image and the injected one.

Known limits: the far land has one plain colour under the frame's light and fog, because level 1
cannot learn the map's satellite image; far silhouettes sit slightly low; the sea is not drawn.

## What is not done yet

- Terrain from the height grid, mesh shaders, shadows, and eviction of geometry or textures from
  video memory are not in this build. Terrain is drawn only if Arma's terrain draws are cacheable.
- Map objects from encrypted (EBO) addons are never cached, so they cannot be drawn by the new
  renderer; a view containing them stays on Arma's image.
- Triangles are not culled by facing (Arma's winding is unknown), which costs some GPU time.
