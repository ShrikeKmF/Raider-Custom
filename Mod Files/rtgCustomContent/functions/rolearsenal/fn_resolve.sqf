/*
	RTGRA_fnc_resolve
	Turns one config entry into real configNames.
	  "rhs_weap_m4a1"    -> ["rhs_weap_m4a1"]            exact (case fixed)
	  "MCC_M4A1_556_*"   -> every indexed class matching  (* = any text, anywhere in the pattern)
	  Magazines / grenades / explosives are not indexed, so exact names are also checked in CfgMagazines.
	Returns [names, wasWildcard]. Unknown names return [[], false] and are logged when debug = 1.
*/
params ["_entry"];
private _lc = toLowerANSI _entry;

if (_lc find "*" > -1) exitWith {
	private _first = (_lc splitString "*") param [0, ""];
	private _pool = if ((_lc select [0, 1]) != "*" && {count _first >= 3}) then {
		RTGRA_prefixBuckets getOrDefault [_first select [0, 3], []]
	} else {
		keys RTGRA_index
	};
	private _out = [];
	{ if ([_x, _lc] call RTGRA_fnc_glob) then { _out pushBack ((RTGRA_index get _x) # 0) } } forEach _pool;
	if (_out isEqualTo [] && RTGRA_debug) then { diag_log text format ["[RTGRA] Pattern matched nothing: %1", _entry] };
	[_out, true]
};

private _hit = RTGRA_index getOrDefault [_lc, []];
if (_hit isNotEqualTo []) exitWith { [[_hit # 0], false] };

private _mag = configFile >> "CfgMagazines" >> _entry;
if (isClass _mag) exitWith { [[configName _mag], false] };

if (RTGRA_debug) then { diag_log text format ["[RTGRA] Unknown classname in config.hpp: %1", _entry] };
[[], false]
