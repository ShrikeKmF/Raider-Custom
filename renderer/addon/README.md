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
| `RTG_fnc_mapScan`, `RTG_fnc_mapScanStep` | 4 | full level only: walks the map in 50 m tiles, one engine query per unit of work, inside a per-frame time budget |
| `RTG_fnc_scanTile` | 4 | debug: scans one tile and reports it |
| `RTG_fnc_events` | 4 | destroyed, hidden and replaced objects while the mission runs |
| `RTG_fnc_assetTrial` | 5 | the capture trial, started by the player only |
| `RTG_fnc_ovd` | 11 | lowers the object view distance only while cut-over is really in effect, and always puts the player's value back |
| `RTG_fnc_settings`, `RTG_fnc_settingsLoad` | 12 | the settings page (Esc menu button, or Ctrl+Shift+F11) |
| `RTG_fnc_slowTick` | 11 | once a second: object distance follows the DLL's `cutOverActive` |
| `RTG_fnc_forced`, `RTG_fnc_forcedSend` | 12 | settings forced by the server |
| `RTG_fnc_shutdown` | 12 | mission end: object distance back, DLL shut down until the next mission |
| `RTG_fnc_status` | 12 | shows the DLL's status JSON |

## For mission makers and admins

To make every client use the same values (fair play), run this **on the server**:

```sqf
[[["cutOver", false], ["quality", 1]]] remoteExec ["RTG_fnc_forced", 0, true];   // true: also for late joiners
[[]] remoteExec ["RTG_fnc_forced", 0, true];                                      // lift them again
```

What can be forced is decided by the DLL alone; anything else in the list is ignored and logged:

| Key | Values | |
|---|---|---|
| `quality` | 0, 1, 2 | Low, Medium, High |
| `cutOver` | true / false | |
| `newImage` | true / false | |
| `enabled` | false only | an admin can switch the mod off for everyone, never on |

- Only the server is listened to. A client accepts the call only when it was remote-executed by the
  server (owner 2); the same call from another client is dropped and written to that client's RPT.
- Forced values are kept in the DLL's memory for the session with that server. They are never written
  to the player's settings file, and are replaced at the start of every mission (by the new server's
  list, or by nothing).
- A forced setting is greyed out on the client's settings page.
- **Missions with their own `CfgRemoteExec`.** The addon's config allows `RTG_fnc_forced` for remote
  execution, but a mission whose `description.ext` defines `CfgRemoteExec` replaces the addon's entry.
  Such a mission must add this itself, or the call never arrives:

  ```cpp
  class CfgRemoteExec
  {
      class Functions
      {
          class RTG_fnc_forced { allowedTargets = 0; };
      };
  };
  ```

## Numbers sent to the DLL

SQF turns a number into text with 6 significant digits, which is 10 cm at 10 km. Map positions,
the camera position, the terrain sample index and the frame number are therefore sent as text made
with `toFixed`, and arrive at the DLL inside quotes. The DLL's argument parser has to accept a quoted
number wherever a number is expected.
