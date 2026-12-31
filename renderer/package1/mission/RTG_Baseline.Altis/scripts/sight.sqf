// AI sight against object distance. A fresh spotter at the test spot watches standing enemies.
// Logs the seconds until it knows each one (knowsAbout >= 1.5), or -1 if never within the time.
if (RTGB_busy) exitWith { hint "A test is already running." };
RTGB_busy = true;

private _run = format ["sight_%1", floor diag_tickTime];
private _reps = RTGB_cfg get "sightReps";
private _time = RTGB_cfg get "sightTime";

call RTGB_fnc_env;
true call RTGB_fnc_camera;
["start", [_run, "sight", call RTGB_fnc_settings]] call RTGB_fnc_log;

private _tgrp = createGroup [east, true];
private _targets = [];
{
    private _p = [_x, 2 * _forEachIndex - 5] call RTGB_fnc_point;
    if (surfaceIsWater _p) then { continue };
    private _u = _tgrp createUnit ["O_Soldier_F", _p, [], 0, "CAN_COLLIDE"];
    _u disableAI "ALL";
    _u setUnitPos "UP";
    _targets pushBack [_u, _x];
} forEach (RTGB_cfg get "sightDistances");

private _opos = [4, 90] call RTGB_fnc_point;

{
    private _ovd = _x;
    setObjectViewDistance _ovd;
    for "_r" from 1 to _reps do {
        call RTGB_fnc_env;
        hintSilent format ["%1\nObject distance %2 m, run %3 of %4", _run, _ovd, _r, _reps];
        private _ogrp = createGroup [west, true];
        private _obs = _ogrp createUnit ["B_spotter_F", _opos, [], 0, "CAN_COLLIDE"];
        _obs setSkill 1;
        _obs disableAI "MOVE";
        _ogrp setCombatMode "BLUE";
        _ogrp setBehaviour "AWARE";
        _obs setDir (RTGB_spot select 1);
        _obs doWatch ([1000, 0] call RTGB_fnc_point);

        private _first = _targets apply { -1 };
        private _t0 = diag_tickTime;
        while { diag_tickTime - _t0 < _time && {-1 in _first} } do {
            {
                if ((_first select _forEachIndex) < 0 && {(_obs knowsAbout (_x select 0)) >= 1.5}) then {
                    _first set [_forEachIndex, round (diag_tickTime - _t0)];
                };
            } forEach _targets;
            uiSleep 1;
        };
        ["sight", [_run, _ovd, _r, _targets apply { _x select 1 }, _first]] call RTGB_fnc_log;
        deleteVehicle _obs;
        deleteGroup _ogrp;
    };
} forEach (RTGB_cfg get "ovdSteps");

{ deleteVehicle (_x select 0) } forEach _targets;
deleteGroup _tgrp;
false call RTGB_fnc_camera;
["end", [_run]] call RTGB_fnc_log;
RTGB_busy = false;
hint format ["Done: %1\nSend the RPT file.", _run];
