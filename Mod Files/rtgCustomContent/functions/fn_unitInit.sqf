/*
    Gives an RTG prefab unit its Role Arsenal role and default kit.
    Runs from the unit's Init event handler, where the unit is local. Respawn
    is left to the Role Arsenal, which keeps a player's role and kit.

    The kits (RTGRA_kits) only exist after RTGRA_fnc_init runs at postInit, so
    the kit goes on once they are ready: switched to the map camo on machines
    with an interface (RTGRA_fnc_kitFor needs the client item index), the plain
    kit on a dedicated server or HC. If the mission turns the Role Arsenal off,
    the plain kit is read straight from kits.sqf.

    The unit's loadout is saved here, before Eden attributes and the init box
    run. If it has changed by the time the kit is ready, the mission set its
    own loadout, so the kit is skipped and only the role is set.
    INDFOR units get the INDFOR UAV terminal so they can link to their drones.

    Params:  0: OBJECT - unit (its config has rtg_role, a Role Arsenal role id)
*/

params [["_unit", objNull, [objNull]]];

if (isNull _unit || {!local _unit} || {is3DEN}) exitWith {};

private _role = getText (configOf _unit >> "rtg_role");
if (_role isEqualTo "") exitWith {};

private _apply = {
    params ["_unit", "_role", "_start"];
    // Locality can move before the kits are ready (HC transfer); the unit then keeps its config gear
    if (isNull _unit || {!local _unit} || {!alive _unit}) exitWith {};

    if (isNil "RTGRA_kits") then {
        // Role Arsenal off or not loaded: read the kits file only
        call compileScript ["\rtgCustomContent\RoleArsenal\data\kits.sqf"];
    };
    if (isNil "RTGRA_kits") exitWith {};

    private _usesRA = !isNil "RTGRA_roleMap";
    if (_usesRA && {(_unit getVariable ["RTGRA_role", ""]) isEqualTo ""}) then {
        _unit setVariable ["RTGRA_role", _role, true];
    };

    if (getUnitLoadout _unit isNotEqualTo _start) exitWith {};

    private _kit = [];
    if (_usesRA && {hasInterface} && {!isNil "RTGRA_ready"}) then {
        _kit = +(([_role] call RTGRA_fnc_kitFor) select 0);
    } else {
        private _key = if (isNil "RTGRA_camo") then { _role } else { [_role] call RTGRA_fnc_findKit };
        _kit = +(RTGRA_kits getOrDefault [_key, []]);
    };
    if (_kit isEqualTo []) exitWith {};

    // kits.sqf holds a plain loadout or an extended [loadout, [[var, value]...]] pair
    private _base = _kit;
    if (count _kit == 2) then { _base = _kit select 0; _kit = [_base, createHashMapFromArray (_kit select 1)]; };

    if (getNumber (configOf _unit >> "side") == 2) then {
        private _assigned = _base select 9;
        private _i = _assigned find "B_UavTerminal";
        if (_i >= 0) then { _assigned set [_i, "I_UavTerminal"]; };
    };

    [_unit, _kit] call CBA_fnc_setLoadout;
    // For the Role Arsenal's "Restock to kit"
    if (_usesRA) then { _unit setVariable ["RTGRA_kitRef", +_base, true]; };
};

private _args = [_unit, _role, getUnitLoadout _unit];

if (getMissionConfigValue ["RTGRA_enabled", 1] isEqualTo 0) exitWith {
    [_apply, _args] call CBA_fnc_execNextFrame;
};

[
    { !isNil "RTGRA_kits" && {!hasInterface || {!isNil "RTGRA_ready"}} },
    _apply,
    _args,
    120,
    _apply
] call CBA_fnc_waitUntilAndExecute;
