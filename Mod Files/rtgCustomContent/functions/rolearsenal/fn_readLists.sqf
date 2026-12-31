/*
	RTGRA_fnc_readLists
	[cfg] -> HashMap with the editable item lists (items.hpp) of a config class RTGRA:
	  "listedOnly", "fictionalWeapons", "tabbedExtra", "banned", "sidearmExclude" : [patterns]
	  "listNotes" : HashMap list -> note
	  "gear"      : [[category, items, names, note], ...]          (class Gear, in config order)
	  "groups"    : [[id, qual, items, note, ignoreTab], ...]       (class ItemGroups, in config order)
*/
params [["_cfg", RTGRA_cfg]];
private _l = createHashMap;
{ _l set [_x, getArray (_cfg >> _x)] } forEach RTGRA_listNames;

private _notes = createHashMap;
{ _notes set [configName _x, getText _x] } forEach configProperties [_cfg >> "ListNotes", "isText _x"];
_l set ["listNotes", _notes];

_l set ["gear", ("true" configClasses (_cfg >> "Gear")) apply {
	[configName _x, getArray (_x >> "items"), getArray (_x >> "names"), getText (_x >> "note")]
}];
_l set ["groups", ("true" configClasses (_cfg >> "ItemGroups")) apply {
	[configName _x, getText (_x >> "qual"), getArray (_x >> "items"), getText (_x >> "note"), getNumber (_x >> "ignoreTab") == 1]
}];
_l
