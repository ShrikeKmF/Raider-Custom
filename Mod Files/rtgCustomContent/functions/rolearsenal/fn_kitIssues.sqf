/*
	RTGRA_fnc_kitIssues  (client)
	[roleId, loadout] -> classnames in the loadout the role may NOT have (empty = the kit fits).
	Allowed = the role's arsenal pool for the player's current quals + anything in the role's default kit.
	Used before loading a saved personal kit, so a kit saved under old rules / old quals never sneaks through.
*/
params ["_roleId", "_loadout"];

([_roleId] call RTGRA_fnc_buildPool) params ["_pool"];
private _ok = createHashMap;
{ _ok set [toLowerANSI _x, true] } forEach keys _pool;

private _k = ([_roleId] call RTGRA_fnc_kitFor) # 0;
if (_k isNotEqualTo []) then {
	if (count _k == 2) then { _k = _k # 0 };
	{ if (_x isEqualType "") then { _ok set [toLowerANSI _x, true] } } forEach flatten _k;
};

private _bad = [];
{
	if (_x isEqualType "" && {_x != ""} && {!(toLowerANSI _x in _ok)}) then { _bad pushBackUnique _x };
} forEach flatten _loadout;
_bad
