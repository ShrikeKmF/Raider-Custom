/*
    Client setup for the RTG Arsenal Box: ACE interactions, the role HUD
    in the arsenal, and the loadout check when the arsenal closes.
*/

if (!hasInterface) exitWith {};

private _select = ["rtg_roleSelect", "Select RTG Role", "", {
    call rtg_fnc_openRoleSelect;
}, { true }] call ace_interact_menu_fnc_createAction;
["rtg_ArsenalBox", 0, ["ACE_MainActions"], _select] call ace_interact_menu_fnc_addActionToClass;

private _open = ["rtg_openArsenal", "Open RTG Arsenal", "", {
    [player, player, false] call ace_arsenal_fnc_openBox;
}, {
    (player getVariable ["rtg_role", ""]) isNotEqualTo ""
}] call ace_interact_menu_fnc_createAction;
["rtg_ArsenalBox", 0, ["ACE_MainActions"], _open] call ace_interact_menu_fnc_addActionToClass;

["ace_arsenal_displayOpened", {
    private _role = player getVariable ["rtg_role", ""];
    if (_role isEqualTo "") exitWith {};
    "rtg_RoleHUD" cutRsc ["rtg_RoleArsenalHUD", "PLAIN"];
    private _hud = uiNamespace getVariable ["rtg_RoleArsenalHUD", displayNull];
    if (!isNull _hud) then {
        (_hud displayCtrl 1801) ctrlSetStructuredText parseText format [
            "<t align='center' size='1.2'>%1 | %2</t>", _role, call rtg_fnc_arsenalCamo
        ];
    };
}] call CBA_fnc_addEventHandler;

["ace_arsenal_displayClosed", {
    "rtg_RoleHUD" cutText ["", "PLAIN"];
    call rtg_fnc_checkLoadout;
}] call CBA_fnc_addEventHandler;
