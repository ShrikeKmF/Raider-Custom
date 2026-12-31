/*
    Adds the RTG default loadouts to the ACE Arsenal "Default loadouts" tab.
    Runs on each player at mission start (see Config\postInit_EventHandlers.hpp).

    To add a loadout: build it in ACE Arsenal, press Export, and paste it below as
        ["RTG - [Group] Role", <pasted loadout>],
    The last entry has no comma after it.
*/

if (!hasInterface) exitWith {};

private _loadouts = [
    // ["RTG - [Alpha] Rifleman", [[...]]]
];

{
    _x params ["_name", "_loadout"];
    [_name, _loadout] call ace_arsenal_fnc_addDefaultLoadout;
} forEach _loadouts;
