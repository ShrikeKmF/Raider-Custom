/*
	RTGRA_fnc_harvest  (client, dev)
	ACE self-interaction > Role Arsenal (Dev) > Harvest classnames, or from the debug console: call RTGRA_fnc_harvest
	Copies a CSV of every arsenal-visible item in the loaded modset to the clipboard:
		category,classname,displayName,mod
	Paste it into a .csv (e.g. harvest.csv) to check classnames and patterns (see MAINTAINING.md > "When the modset changes").
*/
private _rows = ["category,classname,displayName,mod"];
private _clean = { (_this splitString ",""") joinString " " };

{
	(configName _x call BIS_fnc_itemType) params ["_g", "_t"];
	_rows pushBack format ["%1/%2,%3,%4,%5", _g, _t, configName _x, getText (_x >> "displayName") call _clean, configSourceMod _x];
} forEach ("getNumber (_x >> 'scope') == 2" configClasses (configFile >> "CfgWeapons"));

{
	_rows pushBack format ["Backpack,%1,%2,%3", configName _x, getText (_x >> "displayName") call _clean, configSourceMod _x];
} forEach ("getNumber (_x >> 'scope') == 2 && {getNumber (_x >> 'isBackpack') == 1}" configClasses (configFile >> "CfgVehicles"));

{
	_rows pushBack format ["Facewear,%1,%2,%3", configName _x, getText (_x >> "displayName") call _clean, configSourceMod _x];
} forEach ("getNumber (_x >> 'scope') == 2" configClasses (configFile >> "CfgGlasses"));

{
	_rows pushBack format ["Magazine,%1,%2,%3", configName _x, getText (_x >> "displayName") call _clean, configSourceMod _x];
} forEach ("getNumber (_x >> 'scope') == 2" configClasses (configFile >> "CfgMagazines"));

copyToClipboard (_rows joinString endl);
hint format ["Harvest: %1 rows copied to clipboard.", count _rows - 1];
