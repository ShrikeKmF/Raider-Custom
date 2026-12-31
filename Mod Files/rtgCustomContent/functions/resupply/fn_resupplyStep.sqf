/*
    rtg_fnc_resupplyStep  (runs where the receiving unit is local: remoteExec to the receiver)
    Gives the player ONE missing consumable from their kit (RTGRA_kitRef, the role kit or saved kit):
    a magazine, grenade or item that the kit has in the uniform, vest or backpack and the player
    has fewer of now. Called once per tick by rtg_fnc_resupply, so a cancelled resupply is a partial one.
    Weapons and worn gear are not changed.

    Returns: BOOL - true if something was given, false if the kit is full or there is no kit.
*/
private _unit = player;
if (!alive _unit) exitWith { false };
private _kit = _unit getVariable ["RTGRA_kitRef", []];
if (_kit isEqualTo []) exitWith { false };

// [kit index, current contents, add command, room check]
private _slots = [
    [4, vestItems _unit,     { _unit addItemToVest _this },     { _unit canAddItemToVest _this }],
    [3, uniformItems _unit,  { _unit addItemToUniform _this },  { _unit canAddItemToUniform _this }],
    [5, backpackItems _unit, { _unit addItemToBackpack _this }, { _unit canAddItemToBackpack _this }]
];

private _given = false;
{
    _x params ["_idx", "_have", "_add", "_room"];
    private _container = _kit param [_idx, []];
    if (_container isEqualTo []) then { continue };
    {
        _x params ["_cls", "_want"];
        if !(_cls isEqualType "") then { continue };   // weapons stored in containers are skipped
        private _lc = toLowerANSI _cls;
        private _n = { toLowerANSI _x == _lc } count _have;
        if (_n < _want && {_cls call _room}) exitWith { _cls call _add; _given = true };
    } forEach (_container param [1, []]);
    if (_given) exitWith {};
} forEach _slots;
_given
