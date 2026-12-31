/*
	RTGRA_fnc_uiOnState  (client, CBA event "RTGRA_state" from the server)
	[element, instance, counts, savedQuals, currentRole, holders, groupId]
*/
private _d = uiNamespace getVariable ["RTGRA_display", displayNull];
if (isNull _d) exitWith {};
RTGRA_ui set ["state", _this];

// Pre-fill qual boxes once per opening, from the server's saved record
if !(RTGRA_ui get "prefilled") then {
	RTGRA_ui set ["prefilled", true];
	private _saved = _this # 3;
	if (_saved isEqualTo []) then { _saved = player getVariable ["RTGRA_quals", []] };
	{ _x params ["_qid", "_box"]; _box cbSetChecked (_qid in _saved) } forEach (RTGRA_ui get "boxes");
};

call RTGRA_fnc_uiRefresh;
