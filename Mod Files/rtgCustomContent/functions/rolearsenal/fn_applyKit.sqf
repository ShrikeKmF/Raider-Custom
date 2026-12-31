/*
	RTGRA_fnc_applyKit  (client)
	Loads a kit onto the player. Called every time the server grants a role.
	  [roleId, savedKit]   savedKit = the player's personal kit for this role + camo, sent by the server ([] = none)

	1. The personal kit, if it still fits the role's allowed gear (RTGRA_fnc_kitIssues)
	2. Otherwise the role's default kit in the campaign camo (RTGRA_fnc_kitFor)
	The applied loadout is kept in RTGRA_kitRef for "Restock to kit".
	Returns ["saved" | "default" | "none", items that stopped the personal kit loading]
*/
params ["_roleId", ["_saved", []]];

private _set = {
	params ["_kit"];
	// Plain getUnitLoadout (10 elements) or extended [loadout, [[var, value]...]] (ACE insignia, KJW...)
	private _base = _kit;
	if (count _kit == 2) then { _base = _kit # 0; _kit = [_kit # 0, createHashMapFromArray (_kit # 1)] };
	[player, _kit] call CBA_fnc_setLoadout;
	player setVariable ["RTGRA_kitRef", +_base, true];
};

private _bad = [];
if (_saved isNotEqualTo []) then {
	_bad = [_roleId, _saved # 0] call RTGRA_fnc_kitIssues;
};
if (_saved isNotEqualTo [] && {_bad isEqualTo []}) exitWith {
	[_saved] call _set;
	player setVariable ["RTGRA_lastSaved", str _saved];
	["KIT_APPLIED", "kit=personal"] call RTGRA_fnc_log;
	["saved", []]
};

([_roleId] call RTGRA_fnc_kitFor) params ["_kit", "_key"];   // switched to the campaign camo
if (_key == "") exitWith {
	["KIT_APPLIED", "kit=none defined"] call RTGRA_fnc_log;
	["none", _bad]
};
[_kit] call _set;
player setVariable ["RTGRA_lastSaved", ""];
["KIT_APPLIED", format ["kit=%1%2", _key, ["", " (personal kit rejected: " + (_bad joinString ",") + ")"] select (_bad isNotEqualTo [])]] call RTGRA_fnc_log;
["default", _bad]
