/*
    RTG_fnc_events: keeps the DLL's map up to date while the mission runs ("mapChange").

    What is known about events for map (terrain) objects, and what is not:
      - "BuildingChanged" (mission event handler) fires when a building swaps to another model, for example
        to its ruin: [previousObject, newObject, isRuin]. Used here: the old one is reported destroyed and
        the new one added.
      - "EntityKilled" (mission event handler) fires for anything killed. Whether it fires for every kind of
        terrain object (trees, walls, lamps) is NOT confirmed; it is listened to, and getObjectType 1
        (a map object) is what gets reported. TESTING_C.md has the check.
      - Hiding (hideObjectGlobal, the Eden "hide terrain objects" module) raises no event at all.
      - "Killed" and "HandleDamage" handlers can be put on a terrain object one at a time, which is no use
        for a million objects.
    So there is also a slow rescan around the camera, spread over the frames (one 50 m cell every 4th
    frame, at most half a millisecond of comparing a frame), that checks each object's hidden and destroyed state against what
    was last sent. It is the safety net for everything events miss.

    Changes are reported by model path and position, the same identity the map scan sent.
*/
RTG_placed = [];
RTG_rescanQueue = [];

// Sends one object's state if it differs from what the DLL was last told. State: 1 hidden + 2 destroyed.
RTG_fnc_reportState = compileFinal '
    params ["_object", "_state"];
    private _key = str _object;
    if ((RTG_objState getOrDefault [_key, 0]) == _state) exitWith {};
    private _model = (getModelInfo _object) select 1;
    if (_model == "") exitWith {};
    private _p = getPosWorld _object;
    "rtg_renderer" callExtension ["mapChange", [_model, (_p select 0) toFixed 3, (_p select 1) toFixed 3, (_p select 2) toFixed 3, _state]];
    if (_state == 0) then {RTG_objState deleteAt _key} else {RTG_objState set [_key, _state]};
';

addMissionEventHandler ["BuildingChanged", {
    params ["_previous", "_new"];
    if (!RTG_active) exitWith {};
    if (!isNull _previous) then {[_previous, 3] call RTG_fnc_reportState};
    if (!isNull _new) then {
        private _model = (getModelInfo _new) select 1;
        if (_model != "") then {
            // The replacement is a new object: sent whole, flagged "added" (4) and "building" (16).
            private _p = getPosWorld _new;
            private _dir = vectorDir _new;
            private _up = vectorUp _new;
            "rtg_renderer" callExtension ["mapBatch", [[_model, (_p select 0) toFixed 3, (_p select 1) toFixed 3, (_p select 2) toFixed 3,
                _dir select 0, _dir select 1, _dir select 2, _up select 0, _up select 1, _up select 2, getObjectScale _new, 20]]];
        };
    };
}];

addMissionEventHandler ["EntityKilled", {
    params ["_killed"];
    if (!RTG_active || {isNull _killed}) exitWith {};
    // 1 = a primary object, part of the map. Soldiers and vehicles are the capture side's business.
    if (getObjectType _killed == 1) then {
        [_killed, 2 + ([0, 1] select (isObjectHidden _killed))] call RTG_fnc_reportState;
    };
}];

// The slow rescan: the 600 m square around the camera, cut into 144 cells of 50 m. At most one cell is
// asked for every 4th frame (a 35 m nearestTerrainObjects call, cheap even in jungle) and at most half
// a millisecond a frame goes on comparing; a full round takes about ten seconds. Only at full level:
// fn_init.sqf does not call this function at probe level.
RTG_rescanCell = 0;
addMissionEventHandler ["EachFrame", {
    if (!RTG_active || {!isNil "RTG_scan"}) exitWith {};
    private _deadline = diag_tickTime + 0.0005;
    if (count RTG_rescanQueue == 0 && {diag_frameNo % 4 != 0}) exitWith {};
    if (count RTG_rescanQueue == 0) then {
        if (RTG_rescanCell == 0) then {
            // Once a round: mission-placed objects that have been deleted since they were sent are reported hidden.
            {
                _x params ["_object", "_entry"];
                if (isNull _object) then {
                    "rtg_renderer" callExtension ["mapChange", _entry + [5]];
                    RTG_placed set [_forEachIndex, 0];
                };
            } forEach RTG_placed;
            RTG_placed = RTG_placed - [0];
        };
        private _camera = positionCameraToWorld [0, 0, 0];
        private _centre = [
            (floor ((_camera select 0) / 50) + (RTG_rescanCell % 12) - 5.5) * 50,
            (floor ((_camera select 1) / 50) + (floor (RTG_rescanCell / 12)) - 5.5) * 50
        ];
        RTG_rescanCell = (RTG_rescanCell + 1) % 144;
        // The circle around a 50 m cell; neighbours overlap a little, which only costs a repeat compare.
        RTG_rescanQueue = nearestTerrainObjects [_centre, [], 36, false, true];
    };
    private _nothingKnown = count RTG_objState == 0;
    private _done = 0;
    private _count = count RTG_rescanQueue;
    // At least 10 a frame, so the round still moves when the clock's steps are coarser than the budget.
    while {_done < _count && {_done < 10 || {diag_tickTime < _deadline}}} do {
        private _object = RTG_rescanQueue select _done;
        _done = _done + 1;
        private _state = ([0, 1] select (isObjectHidden _object)) + ([0, 2] select (damage _object >= 1));
        // Nothing changed so far and this object is as the map has it: the common case, no lookup needed.
        if (_state != 0 || {!_nothingKnown}) then {[_object, _state] call RTG_fnc_reportState};
    };
    RTG_rescanQueue deleteRange [0, _done];
}];
