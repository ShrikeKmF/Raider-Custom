/*
    rtg_fnc_resupplyStep
    Compares a unit's uniform, vest and backpack with its kit (RTGRA_kitRef, the role kit or saved kit,
    public) and counts or gives the missing consumables (mags, grenades, medical, items).
    Weapons and worn gear are not changed. Entries of the same class are added up per container.

    Params: 0: OBJECT unit, 1: NUMBER how many to give (0 = only count; giving must run where the unit is local)
    Returns: NUMBER - missing items left after giving (0 = full; -1 = no kit)
*/
params ["_unit", ["_give", 0]];
if (isNull _unit || {!alive _unit}) exitWith { -1 };
private _kit = _unit getVariable ["RTGRA_kitRef", []];
if (_kit isEqualTo []) exitWith { -1 };
if (_give > 0 && {!local _unit}) exitWith { [_unit, _give] remoteExecCall ["rtg_fnc_resupplyStep", _unit]; -1 };

// [kit index, current contents, add command, room check]
private _slots = [
    [4, vestItems _unit,     { _unit addItemToVest _this },     { _unit canAddItemToVest _this }],
    [3, uniformItems _unit,  { _unit addItemToUniform _this },  { _unit canAddItemToUniform _this }],
    [5, backpackItems _unit, { _unit addItemToBackpack _this }, { _unit canAddItemToBackpack _this }]
];

private _missing = 0;
{
    _x params ["_idx", "_have", "_add", "_room"];
    private _want = createHashMap;
    {
        _x params [["_cls", ""], ["_n", 0]];
        if (_cls isEqualType "" && {_n isEqualType 0} && {_cls != ""}) then {
            private _lc = toLowerANSI _cls;
            _want set [_lc, [_cls, ((_want getOrDefault [_lc, ["", 0]]) # 1) + _n]];
        };
    } forEach ((_kit param [_idx, []]) param [1, []]);
    private _haveLc = _have apply { toLowerANSI _x };
    {
        (_want get _x) params ["_cls", "_n"];
        private _lc = _x;
        private _short = _n - ({ _x == _lc } count _haveLc);
        while { _short > 0 && {_give > 0} && {_cls call _room} } do {
            _cls call _add; _short = _short - 1; _give = _give - 1;
        };
        if (_short > 0) then { _missing = _missing + _short };
    } forEach (keys _want);
} forEach _slots;
_missing
