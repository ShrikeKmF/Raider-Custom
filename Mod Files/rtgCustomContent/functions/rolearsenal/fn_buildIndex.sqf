/*
	RTGRA_fnc_buildIndex  (client, scheduled)
	Scans the loaded modset once so whitelist entries can be resolved (case, prefixes)
	and "open" categories can be filled.

	RTGRA_index      : lowercase classname -> [configName, category]
	RTGRA_byCategory : category -> [configName, ...]
	RTGRA_prefixBuckets : first 3 letters -> [lowercase classnames], so patterns resolve quickly
	Categories: weapon, handgun, optic, attachment, uniform, vest, headgear, nvg, binocular,
	            item, backpack, goggles, magazine
*/

private _t0 = diag_tickTime;
RTGRA_index = createHashMap;
RTGRA_byCategory = createHashMap;
RTGRA_prefixBuckets = createHashMap;

private _add = {
	params ["_name", "_cat"];
	private _lc = toLowerANSI _name;
	RTGRA_index set [_lc, [_name, _cat]];
	(RTGRA_prefixBuckets getOrDefault [_lc select [0, 3], [], true]) pushBack _lc;
	(RTGRA_byCategory getOrDefault [_cat, [], true]) pushBack _name;
};

// ---------------------------------------------------- CfgWeapons
{
	private _name = configName _x;
	(_name call BIS_fnc_itemType) params ["_group", "_type"];
	private _cat = switch (true) do {
		case (_type in ["Binocular", "LaserDesignator"]): { "binocular" };
		case (_type == "Handgun"): { "handgun" };
		case (_group == "Weapon"): { "weapon" };
		case (_type == "AccessorySights"): { "optic" };
		case (_type in ["AccessoryPointer", "AccessoryMuzzle", "AccessoryBipod"]): { "attachment" };
		case (_type == "Uniform"): { "uniform" };
		case (_type == "Vest"): { "vest" };
		case (_type == "Headgear"): { "headgear" };
		case (_type == "NVGoggles"): { "nvg" };
		case (_group == "Item" || _group == "Equipment"): { "item" };
		default { "" };
	};
	if (_cat != "") then { [_name, _cat] call _add };
} forEach ("getNumber (_x >> 'scope') == 2" configClasses (configFile >> "CfgWeapons"));

// ---------------------------------------------------- Backpacks
{
	[configName _x, "backpack"] call _add;
} forEach ("getNumber (_x >> 'scope') == 2 && {getNumber (_x >> 'isBackpack') == 1}" configClasses (configFile >> "CfgVehicles"));

// ---------------------------------------------------- Magazines / grenades / explosives (so "*" patterns can match them)
{
	[configName _x, "magazine"] call _add;
} forEach ("getNumber (_x >> 'scope') == 2" configClasses (configFile >> "CfgMagazines"));

// ---------------------------------------------------- Facewear
{
	[configName _x, "goggles"] call _add;
} forEach ("getNumber (_x >> 'scope') == 2" configClasses (configFile >> "CfgGlasses"));

if (RTGRA_debug) then {
	diag_log text format ["[RTGRA] Index built: %1 classes in %2s", count RTGRA_index, (diag_tickTime - _t0) toFixed 2];
};
