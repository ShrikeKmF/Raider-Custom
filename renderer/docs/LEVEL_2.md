# Level 2: engine drawing switched off (package 13)

Plan only. Nothing here is built. This is the plan's package 13, split into packages.

Level 2 reads object and animation data from Arma's memory and stops Arma's own draw preparation. Jono
reports written permission from Bohemia (31 Dec 2026). Jono confirmed on 1 Jan 2027 that it covers this work and does not cover BattlEye. Keep a copy of the
letter with the group's records, not in this repo.

## What does not change

- **BattlEye.** If BattlEye is active, do not load: no bypass, no hiding. Bohemia's permission is not
  BattlEye's, and reading game memory is exactly what anti-cheat looks for. Level 2 is for the group's own
  servers with BattlEye off.
- **Encrypted content.** Other authors' EBO files stay off-limits. Bohemia can't give permission for content it
  doesn't own. Any object whose model matches the encrypted blocklist (`assets/asset_cache.h`) stays on
  Arma's own draw preparation. Only its transform may be read, for culling and counts. Its mesh and
  animation data are never read from memory, since that is in effect decrypting it.
- **No sharing caches** of Bohemia or mod assets.
- **Simulation, collision, sound, AI and network code stay untouched.** Threading Arma's simulation is not in
  this plan; Jono chose level 1 threading only.
- **Fair play.** Level 2 can see every unit, including ones beyond the object distance and behind walls. The
  renderer must draw only what Arma itself would draw for that player. It must apply the same object
  distance, the same `hideObject` state, and the same terrain and fog limits. Anything else is a wallhack.
  The same applies to shadows, reflections and bounce light. A unit only contributes to them if Arma's own
  shadow and reflection passes would use it, within Arma's shadow and object distances. A shadow of a unit
  round a corner that the original doesn't show is a wallhack too. The package 1 visibility test is re-run
  at Gate 5, with a corner-shadow case added.

## Packages

| # | Package | Size | Done when |
|---|---|---|---|
| 13.0 | Permission on file | S | Jono confirmed (1 Jan 2027): it covers level 2 as planned here and does not cover BattlEye. Still to do: keep a copy with the group's records, and confirm it covers 13.7 (direct file reading, shader disassembly) before that package. |
| 13.1 | Engine map for one game build | H | For one pinned build: where the object list, each object's transform, model, LOD choice and animation state are, and where draw preparation starts. Found on a member's own install. Written down as a data file per build (offsets and byte signatures), like `shader_table.json`. No Bohemia code is copied into the repo. |
| 13.2 | Version module | M | All build-specific code in `src/engine/` behind one interface, wired into `src/safety`: a new `level2` level, an **exact** build match (no `2.20.*` wildcards) plus byte-signature check, and the existing crash marker. Any mismatch or unknown build: level 2 stays off and level 1 carries on. DESIGN.md gets a level 2 section. |
| 13.3 | Read-only object reader | H | Each frame, at a safe point after simulation and before draw preparation, read the visible-set objects into the scene. Cross-checked against level 1's capture data for a whole session: same objects, positions within 0.1 m. Nothing is written to Arma's memory yet. |
| 13.4 | Trial: one object type | H | Stop Arma's draw preparation for one type (static map objects first) and draw them from 13.3. Measure the saving. If it saves too little to reach Gate 5, stop here. |
| 13.5 | All object types | H | Soldiers, vehicles, weapons, particles in turn, each with a one-key fallback to level 1. The package 8 test (crossing soldiers, rotor, recoil) passes. A Creator DLC (encrypted) unit still appears, drawn by Arma. |
| 13.6 | Objects behind the camera | M | Needs stage 2.3, 2.10, 2.11. Shadows, bounce light and reflections get moving objects outside the view, limited to what Arma's own passes would use (fair-play rule above). |
| 13.7 | Only if level 1 fell short: direct file reading | H | Only if the capture trial (package 5) or Gate 2 failed. Read ODOL P3D models or disassemble shaders. Only for unencrypted files, and only if 13.0 covers it. |
| 13.8 | Game updates | M | Procedure to map each new build (13.1) before the group moves to it, with a test checklist. |

## Gate 5 (from the plan)

At least 8 ms saved in the 10 km YAAB run against the original, with AI, sound and multiplayer behaviour
unchanged. If it fails, stay at level 1. Added here: the visibility test shows nothing more than the original.

## When to start

The licence condition in the plan is met if 13.0 confirms the permission. 13.0 can start now. 13.1 to 13.3
can start once the probe has run (package 2), since they need its capture data to cross-check against.
13.4 onwards waits for Gate 4, unless one of these sends it earlier:
- **Gate 1 case 2:** after the 2 ms capture allowance, less than 25% of the 10 km frame time is saved, but drawing is at least 40% of the frame.
- **Gate 2 fails:** shaders can only be understood by disassembling them.
- **Capture trial fails:** see 13.7.

## Risks

| Risk | Response |
|---|---|
| Permission covers less than needed | 13.0 first; drop the parts it doesn't cover |
| Every game update breaks the map | 13.2 refuses unknown builds; 13.8; pinned game version |
| Reading memory at the wrong moment gives torn data | Read only at one safe point per frame (13.3); cross-check against capture |
| Crashes inside Arma | Read-only first (13.3); each type has its own fallback; crash marker turns level 2 off at next start |
| Wallhack by accident | Draw only what Arma would draw (fair-play rule above); visibility test at Gate 5 |
