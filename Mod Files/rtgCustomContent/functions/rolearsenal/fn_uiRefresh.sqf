/*
	RTGRA_fnc_uiRefresh  (client)
	Rebuilds the title and role list from the last server state and the ticked quals.
	Uses RTGRA_fnc_roleCheck, the same check the server runs.
*/
private _d = uiNamespace getVariable ["RTGRA_display", displayNull];
if (isNull _d) exitWith {};
private _st = RTGRA_ui get "state";
if (_st isEqualTo []) exitWith {};
_st params ["_elem", "_instance", "_countsArr", "", "_current", "", ["_gid", groupId group player]];

private _counts = (_countsArr # 0) createHashMapFromArray (_countsArr # 1);   // server sends toArray
private _e = RTGRA_elementMap getOrDefault [_elem, []];
private _slots = if (_e isEqualTo []) then { createHashMap } else { _e # 3 };
private _quals = ((RTGRA_ui get "boxes") select { cbChecked (_x # 1) }) apply { _x # 0 };
private _lock = player getVariable ["RTGRA_lockRole", ""];

(_d displayCtrl 1100) ctrlSetStructuredText parseText format [
	"<t size='1.25' font='RobotoCondensed'>Raider Tactical Group</t>  <t size='1.0' font='RobotoCondensed' color='#b8cfe0'>Role Arsenal</t><t align='right' font='RobotoCondensed' color='#dfe9f2'>Camo: %1</t>",
	RTGRA_camoName
];

private _list = _d displayCtrl 1500;
lbClear _list;
private _avail = createHashMap;
RTGRA_ui set ["avail", _avail];
{
	private _cap = [-1, _slots getOrDefault [_x, 0]] select RTGRA_slotLimits;
	if (_cap != 0) then {
		private _taken = _counts getOrDefault [_x, 0];
		([_x, _quals, _cap, _taken, _lock] call RTGRA_fnc_roleCheck) params ["_ok", "_why"];
		_avail set [_x, [_ok, _why, _cap, _taken]];
		private _r = RTGRA_roleMap get _x;
		private _i = _list lbAdd ((_r get "name") + (["", "  (yours)"] select (_x == _current)));
		_list lbSetData [_i, _x];
		_list lbSetPicture [_i, _r get "icon"];
		if (_cap >= 0) then { _list lbSetTextRight [_i, format ["%1/%2", _taken, _cap]] };   // only when slot limits are on
		switch (true) do {
			case (_x == _current): { _list lbSetColor [_i, [0.60, 0.90, 0.45, 1]] };
			case (!_ok): {
				_list lbSetColor [_i, [0.50, 0.50, 0.50, 1]];
				_list lbSetPictureColor [_i, [0.50, 0.50, 0.50, 1]];
				_list lbSetColorRight [_i, [0.85, 0.35, 0.30, 1]];
				_list lbSetTooltip [_i, _why];
			};
		};
	};
} forEach RTGRA_roleOrder;

private _status = _d displayCtrl 1102;
if (lbSize _list == 0) exitWith {
	RTGRA_ui set ["sel", ""];
	(_d displayCtrl 1101) ctrlSetStructuredText parseText "";
	(_d displayCtrl 1600) ctrlEnable false;
	_status ctrlSetStructuredText parseText format [
		"<t color='#ff7766'>Group callsign '%1' is not set up for any element.</t><br/><t color='#aaaaaa' size='0.85'>Ask your leader / Zeus to set the group callsign (e.g. Glacier 1-1).</t>", _gid];
};

// Keep the selection: last pick, else held role, else first available
private _want = RTGRA_ui get "sel";
if (_want == "" || {!(_want in _avail)}) then { _want = _current };
if (_want == "" || {!(_want in _avail)}) then {
	_want = RTGRA_roleOrder select { _x in _avail && {(_avail get _x) # 0} } param [0, (RTGRA_roleOrder select { _x in _avail }) # 0];
};
private _idx = 0;
for "_i" from 0 to (lbSize _list - 1) do { if (_list lbData _i == _want) exitWith { _idx = _i } };
RTGRA_ui set ["sel", _list lbData _idx];
_list lbSetCurSel _idx;
call RTGRA_fnc_uiDetails;

if !(RTGRA_ui get "busy") then { _status ctrlSetStructuredText parseText "" };   // the status line is only used for errors
