/*
	RTGRA_fnc_matchList
	[patterns] -> HashMap of lowercase classnames -> true
	Every entry is resolved with RTGRA_fnc_resolve ("*" wildcards). Entries starting with "-" remove their matches
	afterwards, wherever they are in the list.
*/
params [["_patterns", []]];
private _set = createHashMap;
private _ex = [];
{
	if ((_x select [0, 1]) == "-") then {
		_ex pushBack toLowerANSI (_x select [1]);
	} else {
		{ _set set [toLowerANSI _x, true] } forEach (([_x] call RTGRA_fnc_resolve) # 0);
	};
} forEach _patterns;
if (_ex isNotEqualTo []) then {
	{
		private _lc = _x;
		if (_ex findIf { [_lc, _x] call RTGRA_fnc_glob } > -1) then { _set deleteAt _lc };
	} forEach keys _set;
};
_set
