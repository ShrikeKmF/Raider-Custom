// Two lines of infantry facing each other in front of the camera.
// _mode "battle": AI fights. "idle": same units, AI off but still simulated and animated.
// "frozen": same units, simulation off after they land (no AI, animation or physics).
// _features true: setFeatureType 2 on each unit; returns how many the engine accepted.
params ["_mode", ["_features", false]];
private _gps = RTGB_cfg get "battleGroupsPerSide";
private _size = RTGB_cfg get "battleGroupSize";
private _d = RTGB_cfg get "battleDistance";
private _groups = [];

{
    _x params ["_side", "_type", "_from", "_to"];
    for "_g" from 0 to _gps - 1 do {
        private _offset = (_g - (_gps - 1) / 2) * 2;
        private _pos = [_from, _offset] call RTGB_fnc_point;
        if (surfaceIsWater _pos) then { continue };
        private _grp = createGroup [_side, true];
        for "_i" from 1 to _size do { _grp createUnit [_type, _pos, [], 15, "FORM"] };
        _grp setBehaviour "COMBAT";
        _grp setCombatMode "RED";
        _grp setSpeedMode "LIMITED";
        _grp move ([_to, _offset] call RTGB_fnc_point);
        _groups pushBack _grp;
    };
} forEach [
    [west, "B_Soldier_F", _d - 150, _d + 150],
    [east, "O_Soldier_F", _d + 150, _d - 150]
];

RTGB_groups = _groups;

if (_mode == "idle") then {
    { { _x disableAI "ALL" } forEach units _x } forEach _groups;
};
if (_mode == "frozen") then {
    uiSleep 3;
    { { _x enableSimulation false } forEach units _x } forEach _groups;
};

private _accepted = -1;
if (_features) then {
    _accepted = 0;
    { { if (_x setFeatureType 2) then { _accepted = _accepted + 1 } } forEach units _x } forEach _groups;
};
_accepted
