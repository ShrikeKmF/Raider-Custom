# RTG renderer addon (SQF side)

`rtg_renderer/` is the source of one PBO. It is client side only, needs no CBA, and does nothing
without `rtg_renderer_x64.dll` next to it.

## Layout of the finished mod

```
@rtgRenderer/
  rtg_renderer_x64.dll        the extension DLL, in the mod's root (Arma looks there for callExtension)
  addons/
    rtg_renderer.pbo          packed from renderer/addon/rtg_renderer
```

Anything else the DLL build produces (compiled shaders, the Direct3D 12 Agility SDK runtime) goes
where the DLL's own build notes say; this page only covers the addon and the DLL itself.

## Packing with Addon Builder (Arma 3 Tools)

1. Open Addon Builder.
2. Source directory: `...\renderer\addon\rtg_renderer`
3. Destination directory: `...\@rtgRenderer\addons`
4. Options: Addon prefix `rtg_renderer` (the same text as in the `$PBOPREFIX$` file; the function
   paths in `config.cpp` start with `\rtg_renderer\`). Leave "Binarize" on; it only binarises
   `config.cpp`. Add `*.sqf` to "List of files to copy directly" if it is not there already.
5. Pack. No signing is needed while BattlEye is off for the test server; sign it with the group's key
   before it goes on a server that checks signatures.

Command line, same result:

```
"%ARMA3TOOLS%\AddonBuilder\AddonBuilder.exe" "C:\...\renderer\addon\rtg_renderer" "C:\...\@rtgRenderer\addons" -prefix=rtg_renderer -include=*.sqf -clear
```

## Starting

Launch Arma 3 with `-mod=@rtgRenderer` and BattlEye off. With BattlEye on, the DLL is blocked or
refuses to run, and the addon prints one chat line saying the renderer is off. There is no bypass.

## What the functions do

| Function | Package | Does |
|---|---|---|
| `RTG_fnc_init` | 12 | postInit on clients: starts the DLL, reports `off:<reason>`, sets up the rest |
| `RTG_fnc_frame` | 10 | every frame: camera, field of view, view mode, sun, weather, frame number |
| `RTG_fnc_mapScan`, `RTG_fnc_mapScanStep` | 4 | walks the map in 100 m tiles inside a per-frame time budget |
| `RTG_fnc_scanTile` | 4 | debug: scans one tile and reports it |
| `RTG_fnc_events` | 4 | destroyed, hidden and replaced objects while the mission runs |
| `RTG_fnc_assetTrial` | 5 | the capture trial, started by the player only |
| `RTG_fnc_ovd` | 11 | lowers the object view distance and always puts the player's value back |
| `RTG_fnc_settings`, `RTG_fnc_settingsLoad` | 12 | the settings page (Esc menu button, or Ctrl+Shift+F11) |
| `RTG_fnc_slowTick` | 11, 12 | server-forced settings, and the fallback check |
| `RTG_fnc_status` | 12 | shows the DLL's status JSON |

## For mission makers and admins

To make every client use the same values (fair play), publish from the server:

```sqf
RTG_renderer_forced = [["cutOver", false], ["quality", 1]];
publicVariable "RTG_renderer_forced";
```

Keys are the DLL's setting names: `enabled`, `newImage`, `probeOnly`, `cutOver`, `quality` (0 to 2).
A forced setting is greyed out on the client's settings page.

## Numbers sent to the DLL

SQF turns a number into text with 6 significant digits, which is 10 cm at 10 km. Map positions,
the camera position, the terrain sample index and the frame number are therefore sent as text made
with `toFixed`, and arrive at the DLL inside quotes. The DLL's argument parser has to accept a quoted
number wherever a number is expected.
