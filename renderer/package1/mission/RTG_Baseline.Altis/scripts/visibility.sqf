// Distant-unit test. Places infantry, vehicles and fortifications in a cone in front of the
// camera, then takes screenshots at each object distance, with the units shown and hidden.
// tools/visibility.py compares the pairs to count which units are still drawn.
// Two passes: "none" (no feature types) and "feature" (setFeatureType 2 on as many as the
// engine accepts: fortifications first, then vehicles, then infantry).
if (RTGB_busy) exitWith { hint "A test is already running." };
RTGB_busy = true;

private _run = format ["vis_%1", floor diag_tickTime];
private _minD = RTGB_cfg get "visMinDist";
private _maxD = RTGB_cfg get "visMaxDist";
private _half = RTGB_cfg get "visHalfAngle";
private _infTypes = ["B_Soldier_F", "O_Soldier_F", "I_Soldier_F", "O_Soldier_AR_F"];
private _vehTypes = ["B_MRAP_01_F", "O_MBT_02_cannon_F", "I_APC_Wheeled_03_cannon_F", "C_Offroad_01_F", "B_Truck_01_transport_F"];
private _staticTypes = ["Land_BagBunker_Small_F", "Land_HBarrier_5_F", "Land_BagFence_Long_F", "Land_HBarrierTower_F"];

call RTGB_fnc_env;
setObjectViewDistance (RTGB_cfg get "viewDistance");
true call RTGB_fnc_camera;

private _plan = [];
for "_i" from 1 to (RTGB_cfg get "visInfantry") do { _plan pushBack "inf" };
for "_i" from 1 to (RTGB_cfg get "visVehicles") do { _plan pushBack "veh" };
for "_i" from 1 to (RTGB_cfg get "visStatics") do { _plan pushBack "static" };

// Fixed placement sequence, so every PC at the same spot gets the same layout. Water is skipped.
private _objs = [];
private _k = 0;
{
    private _kind = _x;
    private _pos = [];
    private _tries = 0;
    while { _tries < 50 } do {
        _k = _k + 1;
        _tries = _tries + 1;
        private _d = _minD + (_maxD - _minD) * ((_k * 0.618034) mod 1);
        private _a = -_half + 2 * _half * ((_k * 0.414214) mod 1);
        private _p = [_d, _a] call RTGB_fnc_point;
        if (!surfaceIsWater _p) exitWith { _pos = _p };
    };
    if (_pos isEqualTo []) then { continue };

    private _o = switch (_kind) do {
        case "inf": { createAgent [_infTypes select (_k mod count _infTypes), _pos, [], 0, "CAN_COLLIDE"] };
        case "veh": { createVehicle [_vehTypes select (_k mod count _vehTypes), _pos, [], 0, "CAN_COLLIDE"] };
        default { createVehicle [_staticTypes select (_k mod count _staticTypes), _pos, [], 0, "CAN_COLLIDE"] };
    };
    _o setDir ((RTGB_spot select 1) + 90 + 37 * _k);
    _objs pushBack [_o, _kind, round (_pos distance2D (RTGB_spot select 0))];
} forEach _plan;

hint format ["Placed %1 objects. Letting them settle.", count _objs];
uiSleep 8;
hintSilent "";
{ (_x select 0) enableSimulation false } forEach _objs;
uiSleep 2;

// Screen position and half-height of each object, in UI units. The camera does not move.
["visstart", [_run, safeZoneX, safeZoneY, safeZoneW, safeZoneH, count _objs, call RTGB_fnc_settings]] call RTGB_fnc_log;
private _layout = [];
{
    _x params ["_o", "_kind", "_dist"];
    private _bb = boundingBoxReal _o;
    private _mid = ((_bb select 0) vectorAdd (_bb select 1)) vectorMultiply 0.5;
    private _hh = (((_bb select 1) select 2) - ((_bb select 0) select 2)) / 2;
    private _c = _o modelToWorldVisual _mid;
    private _s1 = worldToScreen _c;
    private _s2 = worldToScreen (_c vectorAdd [0, 0, _hh]);
    if (count _s1 == 2 && count _s2 == 2) then {
        _layout pushBack [_forEachIndex, _kind, typeOf _o, _dist, _s1 select 0, _s1 select 1, abs ((_s2 select 1) - (_s1 select 1))];
    } else {
        _layout pushBack [_forEachIndex, _kind, typeOf _o, _dist, -1, -1, 0];
    };
} forEach _objs;
for "_i" from 0 to (count _layout - 1) step 40 do {
    ["layout", [_run, _layout select [_i, 40]]] call RTGB_fnc_log;
};

private _fnc_shot = {
    params ["_name"];
    uiSleep 6;
    screenshot (_name + ".png");
    uiSleep 2;
    ["shot", [_run, _name]] call RTGB_fnc_log;
};

private _steps = +(RTGB_cfg get "ovdSteps");
_steps sort false;
private _maxOvd = _steps select 0;

{
    private _mode = _x;
    private _accepted = [0, 0, 0];
    { (_x select 0) setFeatureType 0 } forEach _objs;
    if (_mode == "feature") then {
        {
            private _kind = _x;
            private _ki = _forEachIndex;
            {
                if ((_x select 1) == _kind && {(_x select 0) setFeatureType 2}) then {
                    _accepted set [_ki, (_accepted select _ki) + 1];
                };
            } forEach _objs;
        } forEach ["static", "veh", "inf"];
    };
    ["features", [_run, _mode, ["static", "veh", "inf"], _accepted]] call RTGB_fnc_log;

    {
        private _ovd = _x;
        setObjectViewDistance _ovd;
        call RTGB_fnc_env;
        { (_x select 0) hideObject false } forEach _objs;
        [format ["%1_%2_%3_units", _run, _mode, _ovd]] call _fnc_shot;
        if (_mode == "none" && _ovd == _maxOvd) then {
            [format ["%1_%2_%3_units2", _run, _mode, _ovd]] call _fnc_shot;
        };
        { (_x select 0) hideObject true } forEach _objs;
        [format ["%1_%2_%3_empty", _run, _mode, _ovd]] call _fnc_shot;
    } forEach _steps;
} forEach ["none", "feature"];

{ (_x select 0) setFeatureType 0; deleteVehicle (_x select 0) } forEach _objs;
false call RTGB_fnc_camera;
["end", [_run]] call RTGB_fnc_log;
RTGB_busy = false;
hint format ["Done: %1\nSend the RPT file and the %1_*.png screenshots.", _run];
