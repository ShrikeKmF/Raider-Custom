/*
	RTGRA_fnc_applyLists
	[lists] (from RTGRA_fnc_readLists) -> sets RTGRA_lists and the item group maps. Called by RTGRA_fnc_init at start-up.
*/
params ["_lists"];
RTGRA_lists = _lists;
RTGRA_groupMap = createHashMap;       // id -> [patterns]
RTGRA_groupQual = createHashMap;      // id -> qual needed ("" = none)
RTGRA_groupIgnoreTab = createHashMap; // id -> true: items pass the Ranger Tab rule
{
	_x params ["_id", "_qual", "_items", "", ["_noTab", false]];
	RTGRA_groupMap set [_id, _items];
	RTGRA_groupQual set [_id, _qual];
	RTGRA_groupIgnoreTab set [_id, _noTab];
} forEach (_lists getOrDefault ["groups", []]);
