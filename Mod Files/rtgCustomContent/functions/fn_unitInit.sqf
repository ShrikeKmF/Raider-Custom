/*
    Puts an RTG prefab unit's role kit on it. Runs from the unit's Init
    event handler (and on respawn), on the machine where the unit is local.
    INDFOR units get the INDFOR UAV terminal so they can link to their drones.

    Params:  0: OBJECT - unit (its config has rtg_role)
*/

params [["_unit", objNull, [objNull]]];

if (isNull _unit || {!local _unit}) exitWith {};

private _role = getText (configOf _unit >> "rtg_role");
if (_role isEqualTo "") exitWith {};

private _kit = [_role] call rtg_fnc_roleKit;
if (_kit isEqualTo []) exitWith {};

if (getNumber (configOf _unit >> "side") == 2) then {
    private _assigned = _kit select 9;
    private _i = _assigned find "B_UavTerminal";
    if (_i >= 0) then { _assigned set [_i, "I_UavTerminal"]; };
};

_unit setUnitLoadout _kit;

