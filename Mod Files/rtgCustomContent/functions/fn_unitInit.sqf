/*
    Puts an RTG prefab unit's role kit on it. Runs from the unit's InitPost
    event handler, on the machine where the unit is local.

    Params:  0: OBJECT - unit (its config has rtg_role)
*/

params [["_unit", objNull, [objNull]]];

if (isNull _unit || {!local _unit}) exitWith {};

private _role = getText (configOf _unit >> "rtg_role");
if (_role isEqualTo "") exitWith {};

private _kit = [_role] call rtg_fnc_roleKit;
if (_kit isNotEqualTo []) then { _unit setUnitLoadout _kit; };

