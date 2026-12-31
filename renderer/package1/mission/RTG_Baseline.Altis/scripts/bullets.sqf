// Bullet hits against object distance. Fires 12.7 mm rounds from 40 m into empty vehicles
// placed at set distances from the camera, and counts the hits the engine reports.
if (RTGB_busy) exitWith { hint "A test is already running." };
RTGB_busy = true;

private _run = format ["bullets_%1", floor diag_tickTime];
private _shots = RTGB_cfg get "bulletShots";

call RTGB_fnc_env;
true call RTGB_fnc_camera;
["start", [_run, "bullets", call RTGB_fnc_settings]] call RTGB_fnc_log;

private _targets = [];
{
    private _off = 3 * _forEachIndex - 6;
    private _p = [_x, _off] call RTGB_fnc_point;
    if (surfaceIsWater _p) then { continue };
    private _v = createVehicle ["O_MRAP_02_F", _p, [], 0, "CAN_COLLIDE"];
    _v lock 2;
    _v setVariable ["RTGB_hit", false];
    _v addEventHandler ["HitPart", { ((_this select 0) select 0) setVariable ["RTGB_hit", true] }];
    _v addEventHandler ["HandleDamage", { (_this select 0) setVariable ["RTGB_hit", true] }];
    _targets pushBack [_v, _x, (RTGB_spot select 1) + _off];
} forEach (RTGB_cfg get "bulletDistances");
uiSleep 5;

{
    private _ovd = _x;
    setObjectViewDistance _ovd;
    uiSleep 3;
    {
        _x params ["_v", "_dist", "_bearing"];
        private _u = [sin _bearing, cos _bearing, 0];
        private _bb = boundingBoxReal _v;
        private _c = _v modelToWorldVisualWorld (((_bb select 0) vectorAdd (_bb select 1)) vectorMultiply 0.5);
        private _start = _c vectorAdd (_u vectorMultiply -40);
        private _hits = 0;
        for "_s" from 1 to _shots do {
            _v setDamage 0;
            _v setVariable ["RTGB_hit", false];
            private _b = createVehicle ["B_127x99_Ball", ASLToAGL _start, [], 0, "CAN_COLLIDE"];
            _b setPosASL _start;
            _b setVectorDir _u;
            _b setVelocity (_u vectorMultiply 850);
            uiSleep 1;
            if (_v getVariable ["RTGB_hit", false]) then { _hits = _hits + 1 };
        };
        ["bullets", [_run, _ovd, _dist, _hits, _shots]] call RTGB_fnc_log;
    } forEach _targets;
} forEach (RTGB_cfg get "ovdSteps");

{ deleteVehicle (_x select 0) } forEach _targets;
false call RTGB_fnc_camera;
["end", [_run]] call RTGB_fnc_log;
RTGB_busy = false;
hint format ["Done: %1\nSend the RPT file.", _run];
