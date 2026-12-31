/*
    rtg_fnc_resupplyAnim  (local unit)
    Kneels and loops a "going through the kit" animation while resupplying.
      [unit, true]   start
      [unit, false]  stop (back to kneeling, weapon ready)
    Uses the kneeling ACE self-treatment animations, which look like checking pouches and gear.
    Change the animations in the _anims table below.
*/
params ["_unit", "_on"];

private _w = currentWeapon _unit;
private _type = switch (true) do {
    case (_w == ""): { "non" };
    case (_w == handgunWeapon _unit): { "pst" };
    case (_w == secondaryWeapon _unit): { "non" };
    default { "rfl" };
};
private _anims = createHashMapFromArray [
    ["rfl", ["AinvPknlMstpSlayWrflDnon_medic", "AmovPknlMstpSrasWrflDnon"]],
    ["pst", ["AinvPknlMstpSlayWpstDnon_medic", "AmovPknlMstpSrasWpstDnon"]],
    ["non", ["AinvPknlMstpSlayWnonDnon_medic", "AmovPknlMstpSnonWnonDnon"]]
];
(_anims get _type) params ["_loop", "_end"];

if (_on) then {
    _unit setVariable ["rtg_resupplyAnim", _loop];
    [_unit, _loop, 1] call ace_common_fnc_doAnimation;
    // The medic animation plays once; restart it until stopped
    private _eh = _unit addEventHandler ["AnimDone", {
        params ["_unit", "_anim"];
        private _loop = _unit getVariable ["rtg_resupplyAnim", ""];
        if (_loop != "" && {toLowerANSI _anim == toLowerANSI _loop}) then { [_unit, _loop, 1] call ace_common_fnc_doAnimation };
    }];
    _unit setVariable ["rtg_resupplyAnimEH", _eh];
} else {
    _unit setVariable ["rtg_resupplyAnim", ""];
    _unit removeEventHandler ["AnimDone", _unit getVariable ["rtg_resupplyAnimEH", -1]];
    if (alive _unit && {vehicle _unit == _unit} && {!(_unit getVariable ["ACE_isUnconscious", false])}) then {
        [_unit, _end, 1] call ace_common_fnc_doAnimation;
    };
};
