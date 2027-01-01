/*
    RTG_fnc_mapScan: starts the map walk for this map version. The work itself is done a little each
    frame by fn_mapScanStep.sqf (called from fn_frame.sqf) inside a time budget.

    Asks the DLL "mapBegin" [world, version]:
      "scan"    nothing cached: every tile's objects are sent ("mapBatch"), then the terrain heights
                ("terrain"), then "mapEnd".
      "cached"  the DLL has the map: only a sweep for objects this mission has hidden or destroyed,
                which are sent as "mapChange".

    Argument 0: budget in milliseconds per frame (default 1). The settings page restarts the scan with a
                bigger budget when the player asks to "build the map cache now".
    Argument 1: true to scan even if the DLL has a cache (testing).

    Wire formats (numbers that need more than 6 digits go as text made with toFixed):
      mapBatch  [[model, "x", "y", "z", dirX, dirY, dirZ, upX, upY, upZ, scale, flags], ...]   under 10 kB a call
      terrain   [cellSize, samples, "firstIndex", h, h, h, ...]   firstIndex = row * samples + column, rows south to north;
                400 heights a call (one whole row of a big terrain would not fit in 10 kB)
      mapChange [model, "x", "y", "z", flags]
    flags: 1 hidden, 2 destroyed, 4 added by the mission, 8 vegetation, 16 building, 32 rock.
*/
params [["_budgetMs", 1], ["_force", false]];
if (!RTG_active) exitWith {};
// Probe level: nothing uses the map yet, and the walk would only disturb the measurements.
if (!RTG_fullLevel) exitWith {
    diag_log text "[RTG renderer] no map scan at probe level";
};

private _answer = ["mapBegin", [worldName, RTG_mapVersion]] call RTG_fnc_ext;
private _stateOnly = _answer == "cached" && !_force;
if (!_stateOnly && _answer != "scan" && !_force) exitWith {
    diag_log text format ["[RTG renderer] mapBegin answered '%1'; no scan", _answer];
};

// [landGridWidth, landGridSize, terrainGridWidth, terrainGridSize, seaLevelOffset]
getTerrainInfo params ["", "", "_cellSize", "_samples"];
// Small tiles keep each nearestTerrainObjects call short in dense forest (a 35 m circle a call).
private _tile = 50;

RTG_scan = createHashMapFromArray [
    ["budget", _budgetMs / 1000],
    ["stateOnly", _stateOnly],
    ["phase", 0],                 // 0 objects, 1 terrain, 2 mission-placed objects, 3 end
    ["tile", _tile],
    ["tilesPerSide", ceil (worldSize / _tile)],
    ["tileIndex", 0],
    ["stage", 0],                 // which of the current tile's queries comes next (fn_mapScanStep.sqf)
    ["all", []], ["plants", []], ["rocks", []],
    ["queue", []],                // [object, class flags] still to send for the current tile
    ["queuePos", 0],
    ["batch", []],
    ["batchChars", 0],
    ["newModels", []],            // model paths not yet put to "mapCheck"
    ["sent", 0],
    ["cellSize", _cellSize],
    ["samples", _samples],
    ["terrainIndex", 0],
    ["started", diag_tickTime]
];
diag_log text format ["[RTG renderer] map %1: %2, %3 ms per frame", worldName, ["full scan", "state sweep (cached)"] select _stateOnly, _budgetMs];
