// RTG renderer baseline, package 1.
if (!hasInterface) exitWith {};

RTGB_cfg = call compile preprocessFileLineNumbers "config.sqf";
RTGB_busy = false;

{
    missionNamespace setVariable [
        "RTGB_fnc_" + _x,
        compile preprocessFileLineNumbers format ["scripts\%1.sqf", _x]
    ];
} forEach [
    "log", "settings", "env", "point", "camera", "sample", "stats",
    "spawnBattle", "clearBattle", "bench", "visibility", "sight",
    "bullets", "sensors", "menu"
];

player allowDamage false;
player setCaptive true;

["init", call RTGB_fnc_settings] call RTGB_fnc_log;
[] call RTGB_fnc_menu;
hint "RTG baseline loaded.\nStand on the test spot, face the view, then use the action menu.";
