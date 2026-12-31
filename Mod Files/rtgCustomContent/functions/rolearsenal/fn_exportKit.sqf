/*
	RTGRA_fnc_exportKit  (dev tool)
	Copies the current loadout (CBA extended: includes ACE insignia etc.) to the clipboard as a line for data\kits.sqf.
	Clipboard only works in Eden preview / singleplayer; in MP the line also goes to the client RPT.
*/
private _roleId = player getVariable ["RTGRA_role", ""];
([player] call CBA_fnc_getLoadout) params ["_loadout", ["_info", createHashMap]];
if (_info isEqualType createHashMap) then { _info = (keys _info) apply { [_x, _info get _x] } };
private _line = format ['	["%1_%2", %3],', _roleId, RTGRA_camo, str [_loadout, _info]];
copyToClipboard _line;
diag_log text format ["[RTGRA] KIT EXPORT %1", _line];
hint format ["Kit for %1 copied to clipboard (and client RPT).\nPaste it into data\kits.sqf in the mod source", _roleId];
