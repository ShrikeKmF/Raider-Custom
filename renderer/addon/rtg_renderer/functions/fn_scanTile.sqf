/*
    RTG_fnc_scanTile: debug. Scans ONE tile in one go and reports what the map walk would send for it.
    Use it to prove the walk on a single tile before trusting a whole map (docs/TESTING_C.md, package 4).

        [] call RTG_fnc_scanTile;                        // 100 m tile under the camera, nothing sent
        [getPosWorld player, 100, true] call RTG_fnc_scanTile;   // also send it to the DLL as "mapBatch"

    Returns [entries, summary]: entries as sent in "mapBatch"; summary [count, plants, rocks, buildings,
    other, hiddenOrDestroyed, seconds]. The summary is also written to the RPT and shown as a hint.
*/
params [["_where", AGLToASL positionCameraToWorld [0, 0, 0]], ["_size", 100], ["_send", false]];
private _started = diag_tickTime;
private _x0 = (floor ((_where select 0) / _size)) * _size;
private _y0 = (floor ((_where select 1) / _size)) * _size;
private _centre = [_x0 + _size / 2, _y0 + _size / 2];
private _radius = _size * 0.7072;
private _inTile = {
    private _p = getPosWorld _x;
    (_p select 0) >= _x0 && {(_p select 0) < _x0 + _size} && {(_p select 1) >= _y0} && {(_p select 1) < _y0 + _size}
};
private _all = (nearestTerrainObjects [_centre, [], _radius, false, true]) select _inTile;
private _plants = (nearestTerrainObjects [_centre, ["TREE", "SMALL TREE", "BUSH"], _radius, false, true]) select _inTile;
private _rocks = (nearestTerrainObjects [_centre, ["ROCK", "ROCKS"], _radius, false, true]) select _inTile;
private _buildings = (nearestTerrainObjects [_centre, ["BUILDING", "HOUSE", "CHURCH", "CHAPEL", "BUNKER", "FORTRESS", "VIEW-TOWER", "LIGHTHOUSE", "FUELSTATION", "HOSPITAL", "BUSSTOP", "TRANSMITTER", "STACK", "RUIN", "TOURISM", "WATERTOWER", "POWERSOLAR", "POWERWAVE", "POWERWIND"], _radius, false, true]) select _inTile;
private _other = _all - _plants - _rocks - _buildings;

private _entries = [];
private _changed = 0;
{
    _x params ["_objects", "_class"];
    {
        private _model = (getModelInfo _x) select 1;
        if (_model != "") then {
            private _p = getPosWorld _x;
            private _dir = vectorDir _x;
            private _up = vectorUp _x;
            _entries pushBack [_model, (_p select 0) toFixed 3, (_p select 1) toFixed 3, (_p select 2) toFixed 3,
                _dir select 0, _dir select 1, _dir select 2, _up select 0, _up select 1, _up select 2, getObjectScale _x, _class];
            if (isObjectHidden _x || {damage _x >= 1}) then {_changed = _changed + 1};
        };
    } forEach _objects;
} forEach [[_plants, 8], [_rocks, 32], [_buildings, 16], [_other, 0]];

if (_send) then {
    // 40 objects a call stays well under 10 kB.
    for "_i" from 0 to (count _entries - 1) step 40 do {
        "rtg_renderer" callExtension ["mapBatch", _entries select [_i, 40]];
    };
};

private _summary = [count _entries, count _plants, count _rocks, count _buildings, count _other, _changed, diag_tickTime - _started];
private _text = format ["RTG tile [%1, %2] %3 m: %4 objects (%5 plants, %6 rocks, %7 buildings, %8 other), %9 hidden or destroyed, %10 s%11",
    _x0, _y0, _size, _summary select 0, _summary select 1, _summary select 2, _summary select 3, _summary select 4, _summary select 5,
    _summary select 6, ["", ", sent to the DLL"] select _send];
diag_log text ("[RTG renderer] " + _text);
hint _text;
[_entries, _summary]
