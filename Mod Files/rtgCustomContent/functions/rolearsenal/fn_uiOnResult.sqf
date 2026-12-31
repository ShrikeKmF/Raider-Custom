/*
	RTGRA_fnc_uiOnResult  (client, CBA event "RTGRA_roleResult" from the server)
	[granted, roleId, reason, savedQuals, personalKit]
*/
params ["_ok", "_roleId", "_reason", ["_quals", []], ["_saved", []]];
player setVariable ["RTGRA_quals", _quals];   // the server saved these either way
if (isNil "RTGRA_ui") exitWith {};
RTGRA_ui set ["busy", false];
private _d = uiNamespace getVariable ["RTGRA_display", displayNull];

if (!_ok) exitWith {
	if (isNull _d) exitWith { hint format ["Role denied: %1", _reason] };
	(_d displayCtrl 1102) ctrlSetStructuredText parseText format ["<t color='#ff7766'>Denied: %1</t>", _reason];
	["RTGRA_reqState", [player]] call CBA_fnc_serverEvent;   // counts may have changed
};

player setVariable ["RTGRA_role", _roleId];   // server also sets it globally
if (!isNull _d) then { _d closeDisplay 1 };
([_roleId, _saved] call RTGRA_fnc_applyKit) params ["_which", "_bad"];   // every time a role is taken
private _rn = (RTGRA_roleMap get _roleId) get "name";
switch (_which) do {
	case "saved": { hintSilent format ["Your saved %1 kit loaded.", _rn] };
	case "default": {
		if (_bad isEqualTo []) then { hintSilent format ["Default kit loaded: %1", _rn] } else {
			hint format ["Your saved %1 kit no longer fits the role (%2), so the default kit was loaded.", _rn,
				((_bad select [0, 3]) apply { private _d = getText (configFile >> "CfgWeapons" >> _x >> "displayName"); [_d, _x] select (_d == "") }) joinString ", "];
		};
	};
};
[{ _this call RTGRA_fnc_open }, [_roleId]] call CBA_fnc_execNextFrame;
