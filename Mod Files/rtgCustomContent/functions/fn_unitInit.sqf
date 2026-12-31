/*
    Gives an RTG prefab unit its Role Arsenal role and default kit.
    Runs from the unit's Init event handler (and on respawn), where the unit
    is local. The kits (RTGRA_kits) only exist after RTGRA_fnc_init runs at
    postInit, so the kit goes on once they are ready, switched to the map camo.

    The unit's loadout is saved here, before Eden attributes and the init box
    run. If that has changed by the time the kits are ready, the mission set
    its own loadout, so the kit is skipped and only the role is set.
    INDFOR units get the INDFOR UAV terminal so they can link to their drones.

    Params:  0: OBJECT - unit (its config has rtg_role, a Role Arsenal role id)
*/

params [["_unit", objNull, [objNull]]];

if (isNull _unit || {!local _unit} || {is3DEN}) exitWith {};

private _role = getText (configOf _unit >> "rtg_role");
if (_role isEqualTo "") exitWith {};

[
    { !isNil "RTGRA_kits" },
    {
        params ["_unit", "_role", "_start"];
        if (isNull _unit || {!local _unit} || {!alive _unit}) exitWith {};

        _unit setVariable ["RTGRA_role", _role, true];

        if (getUnitLoadout _unit isNotEqualTo _start) exitWith {};

        private _kit = +(([_role] call RTGRA_fnc_kitFor) select 0);
        if (_kit isEqualTo []) exitWith {};

        // kits.sqf holds a plain loadout or an extended [loadout, extras] pair
        private _extended = count _kit == 2;
        private _base = [_kit, _kit select 0] select _extended;

        if (getNumber (configOf _unit >> "side") == 2) then {
            private _assigned = _base select 9;
            private _i = _assigned find "B_UavTerminal";
            if (_i >= 0) then { _assigned set [_i, "I_UavTerminal"]; };
        };

        [_unit, _kit] call CBA_fnc_setLoadout;
    },
    [_unit, _role, getUnitLoadout _unit]
] call CBA_fnc_waitUntilAndExecute;
