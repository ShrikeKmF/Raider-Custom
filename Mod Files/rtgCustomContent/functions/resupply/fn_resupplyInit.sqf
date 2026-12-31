/*
    rtg_fnc_resupplyInit  (client, postInit)
    ACE interaction "Resupply (N left)" on every class with rtg_resupplyUses > 0 in its config that is
    listed here (the ISV-U and the RTG resupply crate, plus anything inheriting from them).
*/
if (!hasInterface) exitWith {};
private _action = ["rtg_resupply", "Resupply", "\A3\ui_f\data\igui\cfg\simpletasks\types\rearm_ca.paa",
    { [_target, _player] remoteExecCall ["rtg_fnc_takeSupply", 2] },
    { alive _target && {([_target] call rtg_fnc_supplyUses) > 0} && {vehicle _player == _player} && {(_player getVariable ["RTGRA_kitRef", []]) isNotEqualTo []} },
    {}, [], [0, 0, 0], 5, [false, false, false, false, false],
    { params ["_target", "", "", "_action"]; _action set [1, format ["Resupply (%1 left)", [_target] call rtg_fnc_supplyUses]] }
] call ace_interact_menu_fnc_createAction;
{ [_x, 0, ["ACE_MainActions"], _action, true] call ace_interact_menu_fnc_addActionToClass } forEach ["rtg_isv_u", "rtg_resupplyCrate"];
