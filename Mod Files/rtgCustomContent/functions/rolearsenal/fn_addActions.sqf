/*
	RTGRA_fnc_addActions  (client)
	ACE interaction on arsenal boxes:
	  Role Arsenal
	    > Choose role...              opens the role screen
	    > Open arsenal (<role>)       re-opens the arsenal for the role you hold
	    > Restock to kit              RTG-style resupply: progress bar, then your kit reloads in full
	    > Load default kit            loads the role's default kit and forgets your saved one
	    > Full arsenal                unrestricted ACE arsenal (admins / Zeus by default, see fullArsenal)
	Plus ACE self-interaction "Role Arsenal (Dev)" for Eden preview / SP / logged-in admin.
*/

RTGRA_actionTree = [];
private _push = { params ["_path", "_action"]; RTGRA_actionTree pushBack [_path, _action] };

private _root = ["RTGRA_root", "Role Arsenal", "\a3\ui_f\data\igui\cfg\simpletasks\types\rifle_ca.paa", {}, { true }] call ace_interact_menu_fnc_createAction;
[["ACE_MainActions"], _root] call _push;

private _choose = ["RTGRA_choose", "Choose role...", "", { call RTGRA_fnc_openUI }, { true }] call ace_interact_menu_fnc_createAction;
[["ACE_MainActions", "RTGRA_root"], _choose] call _push;

private _reopen = ["RTGRA_reopen", "Open arsenal", "", { [player getVariable ["RTGRA_role", ""]] call RTGRA_fnc_open },
	{ (player getVariable ["RTGRA_role", ""]) != "" }, {}, [], [0, 0, 0], 2,
	[false, false, false, false, false],
	{ params ["", "", "", "_action"]; _action set [1, format ["Open arsenal (%1)", (RTGRA_roleMap getOrDefault [player getVariable ["RTGRA_role", ""], createHashMap]) getOrDefault ["name", "?"]]] }
] call ace_interact_menu_fnc_createAction;
[["ACE_MainActions", "RTGRA_root"], _reopen] call _push;

private _restock = ["RTGRA_restock", "Restock to kit", "", { call RTGRA_fnc_restock },
	{ (player getVariable ["RTGRA_kitRef", []]) isNotEqualTo [] }] call ace_interact_menu_fnc_createAction;
[["ACE_MainActions", "RTGRA_root"], _restock] call _push;

// Full (unrestricted) ACE arsenal. Not role-checked and never saved as a kit. Who sees it: fullArsenal in config.hpp.
private _full = ["RTGRA_full", "Full arsenal", "", {
	player setVariable ["RTGRA_inArsenal", false];   // no role banner, no loadout check, no kit save
	["FULL_ARSENAL_OPENED", ""] call RTGRA_fnc_log;
	[player, player, true] call ace_arsenal_fnc_openBox;
}, {
	RTGRA_fullArsenal == 2 || {RTGRA_fullArsenal == 1 && {is3DENPreview || {!isMultiplayer} || {serverCommandAvailable "#kick"} || {!isNull getAssignedCuratorLogic player}}}
}] call ace_interact_menu_fnc_createAction;
[["ACE_MainActions", "RTGRA_root"], _full] call _push;

private _default = ["RTGRA_default", "Load default kit", "", {
	private _r = player getVariable ["RTGRA_role", ""];
	private _k = [_r] call RTGRA_fnc_findKit;
	if (_k == "") exitWith { hint "This role has no default kit yet." };
	[_r] call RTGRA_fnc_applyKit;
	[true] call RTGRA_fnc_saveKit;   // forget the personal kit for this role
	hint "Default kit loaded. Your saved kit for this role was cleared - open the arsenal to build a new one.";
}, { (player getVariable ["RTGRA_role", ""]) != "" }] call ace_interact_menu_fnc_createAction;
[["ACE_MainActions", "RTGRA_root"], _default] call _push;


// ---------------------------------------------------- attach to classes
{
	private _cls = _x;
	{ _x params ["_path", "_action"]; [_cls, 0, _path, _action] call ace_interact_menu_fnc_addActionToClass } forEach RTGRA_actionTree;
} forEach RTGRA_arsenalClasses;

// ---------------------------------------------------- attach to flagged mission objects
{
	if (_x getVariable ["RTGRA_arsenal", false] && {!(typeOf _x in RTGRA_arsenalClasses)}) then { [_x] call RTGRA_fnc_makeArsenal };
} forEach (allMissionObjects "All");

// ---------------------------------------------------- dev tools (Eden preview, SP, or logged-in admin)
private _dev = ["RTGRA_dev", "Role Arsenal (Dev)", "", {}, {
	_target == player && { is3DENPreview || {!isMultiplayer} || {serverCommandAvailable "#kick"} }
}] call ace_interact_menu_fnc_createAction;
["CAManBase", 1, ["ACE_SelfActions"], _dev, true] call ace_interact_menu_fnc_addActionToClass;

private _devActions = [
	["RTGRA_dev_ui", "Choose role...", { call RTGRA_fnc_openUI }, { true }],
	["RTGRA_export", "Export kit for current role", { call RTGRA_fnc_exportKit }, { (player getVariable ["RTGRA_role", ""]) != "" }],
	["RTGRA_harvest", "Harvest classnames to clipboard (CSV)", { call RTGRA_fnc_harvest }, { true }]
];
{
	_x params ["_id", "_label", "_code", "_cond"];
	private _a = [_id, _label, "", _code, _cond] call ace_interact_menu_fnc_createAction;
	["CAManBase", 1, ["ACE_SelfActions", "RTGRA_dev"], _a, true] call ace_interact_menu_fnc_addActionToClass;
} forEach _devActions;
