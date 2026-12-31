/*
	RTGRA_fnc_findKit  (client)
	[roleId] -> key of the role's DEFAULT kit in RTGRA_kits, or "" if there is none.

	Lookup order (data\kits.sqf):
	  1. "ROLE_CAMO"  (e.g. "RFL_DTGR")   - kit for this role in the campaign camo
	  2. "ROLE"                           - kit for this role in any camo
	  3. the same two keys for the role's stand-in from RTGRA_kitFallback (e.g. PL uses the SL kit)
	  4. any kit for the role or its stand-in, whatever camo it was built in
*/
params ["_roleId"];

private _find = {
	params ["_id"];
	private _k = format ["%1_%2", _id, RTGRA_camo];
	if (_k in RTGRA_kits) exitWith { _k };
	if (_id in RTGRA_kits) exitWith { _id };
	""
};
private _anyCamo = {
	params ["_id"];
	(keys RTGRA_kits) select { (_x select [0, count _id + 1]) == (_id + "_") } param [0, ""]
};

private _alt = RTGRA_kitFallback getOrDefault [_roleId, ""];
private _key = [_roleId] call _find;
if (_key == "" && {_alt != ""}) then { _key = [_alt] call _find };
if (_key == "") then { _key = [_roleId] call _anyCamo };
if (_key == "" && {_alt != ""}) then { _key = [_alt] call _anyCamo };
_key
