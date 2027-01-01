# Stages 2 and 3: packages

From the renderer plan's stage 2 (rendering techniques) and stage 3 (new features), written as packages
in the same form as level 1. Nothing here is built yet.

## Rules for every package

- **Start:** stage 2 starts after Gate 4. Stage 3 items start when their stage 2 dependencies pass.
- **Level:** level 1 only (public interfaces), unless a package says otherwise. Only 3.8 may need level 2.
- **Off switch:** each package adds a setting key (`fx.<name>`) on the settings page and in `set`/`get`.
  Each key can be forced by the server through `force`, both off and to a fixed level. This extends the
  current off-only allow-list (`core/config.h`), so the fair-play rule holds: the server can require one
  setting for everyone. A forced value is also the ceiling. A PC that can't run a forced-on package, or
  where the renderer is off, shows the original image. It never gets a view the others don't have.
- **Budget:** each package must fit inside the time level 1 saved on all three test PCs (weakest, typical,
  strongest). Its test records GPU and CPU ms with the package on and off. A package that doesn't fit ships
  off by default on that PC class, or not at all.
- **Fair play:** any package that changes what a player can see at range, through smoke or foliage, or at
  night is re-run through package 1's visibility test. A result must not reveal more than the original.
- **Arma's own passes:** at level 1, particles, muzzle flash, some effects and the interface are still drawn
  and lit by Arma on top of our image. Every lighting package must check how those passes look against the
  new lighting, in the test scenes below.

Test scenes for every package: the package 1 spot at noon, dusk and night; a town at 3 km; a firefight
with smoke and muzzle flash; rain if the package touches weather.

## Stage 2: rendering techniques

| # | Package | Depends on | Code | Done when |
|---|---|---|---|---|
| 2.1 | Reversed depth and SMAA | 7 | `render/renderer.cpp`, new `shaders/smaa_*` | No z-fighting at 10 km; SMAA under 0.5 ms on the weakest PC |
| 2.2 | Physically based sky, sun and height fog | 9 | `render/lighting.cpp`, sky shaders | Matches Arma's time of day and overcast; Arma's particles don't look out of place in fog |
| 2.3 | Sun shadows at every distance (clipmap shadow maps) | 7, 8 | new `render/shadows.*` | Shadows to the object distance, soft with distance, no swimming as the camera moves |
| 2.4 | Ambient occlusion and contact shadows | 7, 8 | new `render/ao.*` | No halos round soldiers; skipped on effects |
| 2.5 | Land drawn to the map edge | 4, 7 | `world/`, terrain in `render/scene.cpp` | Terrain to the map edge from the `terrain` command's heights, without blending gaps |
| 2.6 | Volumetric clouds and light shafts | 2.2 | new `render/clouds.*` | Follows Arma's overcast and wind; fits the weakest PC's budget at Low |
| 2.7 | Temporal anti-aliasing | motion vectors from 8 | new `render/taa.*` | No ghosting on soldiers, vehicles or rotors (see below) |
| 2.8 | FSR, then DLSS and XeSS upscaling | 2.7 | new `render/upscale.*` | Distant soldiers don't smear; matches native in the visibility test |
| 2.9 | Shadows from lamps, headlights, torches and fires (shadow map atlas) | 8 | `render/shadows.*` | Light positions come from the probe's draw data; capped count per frame |
| 2.10 | Bounce light and lit interiors (probe grid plus screen-space) | 2.7, 2.9 | new `render/gi.*` | Interiors no brighter than the original at night (fair play) |
| 2.11 | Reflections (screen-space plus probes) | 2.10 | new `render/reflect.*` | Water, glass and wet ground; no reflection of things the player can't see |
| 2.12 | HDR display output | packages 3, 10 | `d3d12/interop.cpp` compose | Needs Arma's interface handled in HDR (see below) |
| 2.13 | Frame generation | 2.8 | `render/upscale.*` | Never counts towards Gate 6; off by default in multiplayer |

Gate 6 (from the plan): with 2.1 to 2.8 on and no ray tracing, frame time is still lower than the
original game's on all three PCs. Frame generation never counts.

Level 1 limit from the plan: 2.3, 2.10 and 2.11 miss moving objects behind the camera, unless Arma's own
shadow pass still submits them. The probe shows whether it does. Record the answer here when it's known.

### Notes where this differs from the plan

These were added after review. The plan's order stays.

1. **TAA and upscaling need more time than one package each.** Our image has motion vectors: `render/moving.cpp`
   tracks each moving draw's previous transform. But Arma's passes on top (particles, muzzle flash, tracers,
   some effects) have none, and are drawn after our image at full resolution. So:
   - Upscale only our 3D image. Arma's passes then draw over the upscaled image at full resolution, as now.
   - TAA and upscaling must leave those passes out of their history, or they ghost.
   - Where Arma's effects are drawn into the 3D image before the trigger draw, mask them using the depth
     and stencil the probe finds, or keep those frames native.

   Plan for 2.7 and 2.8 as two packages each: one to make it work, one for the problem cases.
2. **Arma's effects are lit by Arma.** 2.2, 2.6, 2.10 and 2.12 change how the world looks. Arma's particles,
   smoke and muzzle flash won't change with them until stage 3 item 2 replaces smoke and fire. Test each
   package with smoke in view, and expect to tune it down until then.
3. **HDR (2.12) needs the interface in HDR as well.** Arma draws its interface in SDR on top of our image.
   Compose has to convert the interface's brightness, or the interface looks dull. Check this before
   committing to the package.
4. **Gate 6 will be tight on the weakest PC,** mostly from 2.3, 2.6 and 2.8. Each package should have Low,
   Medium and High from the start, so 3.1 (the video menu and presets) is built first, in step 2 below.

## Stage 3: new features

| # | Package | Depends on | Done when |
|---|---|---|---|
| 3.1 | Own video menu: Low, Medium, High | settings page (package 12) | Every `fx.*` key on one page; presets per PC class; server can force a preset |
| 3.2 | Volumetric smoke and fire, replacing Arma's particles | 2.2, probe identifies particle draws | Starts for shells, grenades, smoke grenades and vehicle kills; **blocks sight exactly as the original** (visibility test with smoke) |
| 3.3 | Rain, wet surfaces, new water | 2.11 | Amount follows Arma's `rain`; water matches the original's height and waves |
| 3.4 | New grass | 2.4 | **Same concealment** as the original at each grass setting (visibility test, prone units) |
| 3.5 | Parallax depth on stone and ground | 6 | Height estimated from existing textures; off where it looks wrong |
| 3.6 | Smoke and fire that light their surroundings | 2.9, 3.2 | Light count capped |
| 3.7 | Faster picture-in-picture scopes | GPU culling (7) | Second view reuses culling; scope image matches the original's zoom |
| 3.8 | Separate first- and third-person field of view | settings | Arma's own camera FOV is set to match by script, because at level 1 moving objects only exist where Arma's camera sees them (otherwise level 2). Capped at both ends: no further zoom, no wider view than the original allows |

Building destruction stays on hold (separate mod: it changes collision and gameplay).

Two notes:
- **3.2 and 3.4 change what players can see through.** They are the highest fair-play risk in the plan. Both
  must be forceable by the server and pass the visibility test before they ship on.
- **3.2 needs the probe to find particle draws reliably.** If it can't, smoke stays Arma's and 3.6 is dropped.

## Order of work

1. Gate 4 passes.
2. Build 3.1 (video menu, presets, server forcing of `fx.*`), then 2.1, 2.2, 2.5. They are cheap and need no motion vectors.
3. Then 2.3, 2.4, 2.6.
4. Then 2.7 and 2.8, two packages each.
5. Gate 6. If it fails, ship what fits and stop adding.
6. Then 2.9 to 2.12. 2.13 is last, alongside stage 3 in the plan's order.
