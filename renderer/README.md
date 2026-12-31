# Arma 3 renderer

Work for the renderer plan (31 Dec 2026). The aim is lower frame time at long view distances by
drawing the scene with a new Direct3D 12 renderer, with the work spread over all CPU cores.

| Package | State | Folder |
|---|---|---|
| 1. Baseline and member PC survey | Ready to run | [package1](package1/PROCEDURE.md) |
| 2. Frame probe | Waits for Gate 1 | |

Scope for now is level 1: public interfaces only. Changing Arma's own simulation and AI
threading is not part of the plan until Gate 1 data shows what it could win.

Nothing here is packed into `@raiderTacticalGroup`: `buildAddon.bat` only packs `Mod Files/rtgCustomContent`.
