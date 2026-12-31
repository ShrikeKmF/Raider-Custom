/*
	RTGRA_fnc_saveKit  (client)
	Sends the player's current loadout to the server as their personal kit for the role they hold
	(one per role per campaign camo). Called when the Role Arsenal closes with a clean loadout check.
	The server keeps it in its profile by Steam UID; it loads automatically next time they take the role.
	[true] = forget the personal kit for this role instead ("Load default kit").
*/
params [["_clear", false]];
private _roleId = player getVariable ["RTGRA_role", ""];
if (_roleId == "") exitWith {};

if (_clear) exitWith {
	player setVariable ["RTGRA_lastSaved", ""];
	["RTGRA_saveKit", [player, _roleId, []]] call CBA_fnc_serverEvent;
};

([player] call CBA_fnc_getLoadout) params ["_loadout", ["_info", createHashMap]];
if (_info isEqualType createHashMap) then { _info = (keys _info) apply { [_x, _info get _x] } };

// TFAR gives every radio an instance number (TFAR_anprc152_12). Save the base class; TFAR re-numbers it on load.
private _norm = {
	params ["_a"];
	_a apply {
		if (_x isEqualType []) then { [_x] call _norm } else {
			private _v = _x;
			if (_v isEqualType "" && {_v != ""} && {!isClass (configFile >> "CfgWeapons" >> _v)}) then {
				private _parts = _v splitString "_";
				private _last = _parts select -1;
				private _base = (_parts select [0, count _parts - 1]) joinString "_";
				if (count _parts > 1 && {str parseNumber _last == _last} && {isClass (configFile >> "CfgWeapons" >> _base)}) then { _v = _base };
			};
			_v
		};
	};
};
_loadout = [_loadout] call _norm;

private _kit = [_loadout, _info];
player setVariable ["RTGRA_kitRef", +_loadout, true];   // restock now fills to this kit
if ((player getVariable ["RTGRA_lastSaved", ""]) isEqualTo str _kit) exitWith {};   // nothing changed
player setVariable ["RTGRA_lastSaved", str _kit];
["RTGRA_saveKit", [player, _roleId, _kit]] call CBA_fnc_serverEvent;
hintSilent format ["Kit saved for %1. It loads automatically next time you take this role.", (RTGRA_roleMap get _roleId) get "name"];
