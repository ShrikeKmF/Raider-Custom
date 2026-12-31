// Experimental: sensor contacts against object distance. A crewed Cheetah at the test spot,
// running enemy tanks at set distances. Logs which tanks appear in getSensorTargets.
// If every result is false at every distance, check by hand in the Cheetah's sensor panel.
if (RTGB_busy) exitWith { hint "A test is already running." };
RTGB_busy = true;

private _run = format ["sensors_%1", floor diag_tickTime];
private _time = RTGB_cfg get "sensorTime";

call RTGB_fnc_env;
true call RTGB_fnc_camera;
["start", [_run, "sensors", call RTGB_fnc_settings]] call RTGB_fnc_log;

private _aa = createVehicle ["B_APC_Tracked_01_AA_F", [15, 90] call RTGB_fnc_point, [], 0, "NONE"];
_aa setDir (RTGB_spot select 1);
createVehicleCrew _aa;
(group effectiveCommander _aa) setCombatMode "BLUE";
{ _x disableAI "MOVE" } forEach crew _aa;
_aa engineOn true;
_aa setVehicleRadar 1;

private _tanks = [];
{
    private _p = [_x, 3 * _forEachIndex - 4] call RTGB_fnc_point;
    if (surfaceIsWater _p) then { continue };
    private _t = createVehicle ["O_MBT_02_cannon_F", _p, [], 0, "NONE"];
    createVehicleCrew _t;
    (group effectiveCommander _t) setCombatMode "BLUE";
    { _x disableAI "MOVE" } forEach crew _t;
    _t engineOn true;
    _tanks pushBack [_t, _x];
} forEach (RTGB_cfg get "sensorDistances");
uiSleep 5;

{
    private _ovd = _x;
    setObjectViewDistance _ovd;
    private _seen = _tanks apply { false };
    private _t0 = diag_tickTime;
    while { diag_tickTime - _t0 < _time } do {
        private _st = getSensorTargets _aa;
        {
            private _t = _x select 0;
            if (_st findIf { (_x select 0) == _t } >= 0) then { _seen set [_forEachIndex, true] };
        } forEach _tanks;
        uiSleep 2;
    };
    ["sensors", [_run, _ovd, _tanks apply { _x select 1 }, _seen]] call RTGB_fnc_log;
} forEach (RTGB_cfg get "ovdSteps");

{ private _v = _x select 0; { deleteVehicle _x } forEach crew _v; deleteVehicle _v } forEach _tanks;
{ deleteVehicle _x } forEach crew _aa;
deleteVehicle _aa;
false call RTGB_fnc_camera;
["end", [_run]] call RTGB_fnc_log;
RTGB_busy = false;
hint format ["Done: %1\nSend the RPT file.", _run];
