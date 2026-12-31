/*
	RTGRA_fnc_kitFor  (client)
	[roleId] -> [kit, key]   the role's default kit as it should be issued in this mission:
	  - switched to the campaign camo and the kit uniform colour (RTGRA_fnc_camoKit)
	  - uniform replaced by RTGRA_uniform if the mission sets one
	kit is in kits.sqf format (plain loadout, or extended [loadout, pairs]); [[], ""] if the role has no kit.
	Cached per mission in RTGRA_roleKits.
*/
params ["_roleId"];
if (isNil "RTGRA_roleKits") then { RTGRA_roleKits = createHashMap };
private _c = RTGRA_roleKits getOrDefault [_roleId, []];
if (_c isNotEqualTo []) exitWith { _c };

private _key = [_roleId] call RTGRA_fnc_findKit;
private _res = [[], ""];
if (_key != "") then {
	private _kit = +(RTGRA_kits get _key);
	private _ext = count _kit == 2;
	private _base = [_kit, _kit # 0] select _ext;
	if (RTGRA_camo != "ANY" || {RTGRA_uniformColour != ""}) then { _base = [_base] call RTGRA_fnc_camoKit };
	if (RTGRA_uniformOverride != "" && {isClass (configFile >> "CfgWeapons" >> RTGRA_uniformOverride)} && {(_base # 3) isNotEqualTo []}) then {
		(_base # 3) set [0, RTGRA_uniformOverride];
	};
	if (_ext) then { _kit set [0, _base] } else { _kit = _base };
	_res = [_kit, _key];
};
RTGRA_roleKits set [_roleId, _res];
_res
