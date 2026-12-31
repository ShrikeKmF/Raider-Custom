/*
    Gives the player an RTG role: filters the arsenal to that role and the
    map's camo, puts on the role's base kit, then opens the arsenal.

    Params:
        0: STRING - role name
        1: NUMBER - max primary mags (for the loadout check)
        2: NUMBER - max launcher rounds (0 = not checked)
*/

params ["_role", ["_maxPrimary", 8], ["_maxLauncher", 0]];

private _camo = call rtg_fnc_arsenalCamo;
private _items = [];
{
    _x params ["_class", "_roles", "_camos"];
    if ((_roles isEqualTo [] || {_role in _roles}) && {_camos isEqualTo [] || {_camo in _camos}}) then {
        _items pushBack _class;
    };
} forEach (call rtg_fnc_arsenalItems);

// Player-held virtual arsenal, so each player only sees their own role's kit
[player, true] call ace_arsenal_fnc_removeVirtualItems;
[player, _items] call ace_arsenal_fnc_addVirtualItems;

player setVariable ["rtg_role", _role, true];
player setVariable ["rtg_roleMax", [_maxPrimary, _maxLauncher]];
// Older RTG scripts read "role"
player setVariable ["role", _role, true];

private _kit = [_role] call rtg_fnc_roleKit;
if (_kit isNotEqualTo []) then { player setUnitLoadout _kit; };

[player, player, false] call ace_arsenal_fnc_openBox;
