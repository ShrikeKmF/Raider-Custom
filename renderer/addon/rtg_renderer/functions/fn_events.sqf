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
    So there is also a slow rescan around the camera every few seconds that compares each object's hidden
    and destroyed state with what was last sent. It is the safety net for everything events miss.

    Changes are reported by model path and position, the same identity the map scan sent.
*/
RTG_placed = [];
RTG_rescanQueue = [];
RTG_rescanNext = 0;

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

// The slow rescan. Called from the frame handler through this mission event handler so it keeps to
// a small share of each frame: collect every 5 seconds, then compare 50 objects a frame.
addMissionEventHandler ["EachFrame", {
    if (!RTG_active || {!isNil "RTG_scan"}) exitWith {};
    if (count RTG_rescanQueue == 0) exitWith {
        if (diag_tickTime < RTG_rescanNext) exitWith {};
        RTG_rescanNext = diag_tickTime + 5;
        RTG_rescanQueue = nearestTerrainObjects [positionCameraToWorld [0, 0, 0], [], 300, false, true];
        // Mission-placed objects that have been deleted since they were sent: reported hidden.
        {
            _x params ["_object", "_entry"];
            if (isNull _object) then {
                "rtg_renderer" callExtension ["mapChange", _entry + [5]];
                RTG_placed set [_forEachIndex, 0];
            };
        } forEach RTG_placed;
        RTG_placed = RTG_placed - [0];
    };
    private _count = 50 min count RTG_rescanQueue;
    private _nothingKnown = count RTG_objState == 0;
    {
        private _state = ([0, 1] select (isObjectHidden _x)) + ([0, 2] select (damage _x >= 1));
        // Nothing changed so far and this object is as the map has it: the common case, no lookup needed.
        if (_state != 0 || {!_nothingKnown}) then {[_x, _state] call RTG_fnc_reportState};
    } forEach (RTG_rescanQueue select [0, _count]);
    RTG_rescanQueue deleteRange [0, _count];
}];
