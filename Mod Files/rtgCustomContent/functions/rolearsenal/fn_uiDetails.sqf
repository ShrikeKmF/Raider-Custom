/*
	RTGRA_fnc_uiDetails  (client)
	Fills the right-hand pane for the selected role and enables/disables Select.
*/
private _d = uiNamespace getVariable ["RTGRA_display", displayNull];
if (isNull _d) exitWith {};
private _id = RTGRA_ui get "sel";
private _role = RTGRA_roleMap getOrDefault [_id, createHashMap];
if (count _role == 0) exitWith { (_d displayCtrl 1101) ctrlSetStructuredText parseText "" };

((RTGRA_ui get "avail") getOrDefault [_id, [false, "", 0, 0]]) params ["_ok", "_why", "_cap", "_taken"];
private _quals = ((RTGRA_ui get "boxes") select { cbChecked (_x # 1) }) apply { _x # 0 };
private _qName = { (RTGRA_qualMap getOrDefault [_this, [_this]]) # 0 };
private _good = "#7cc576"; private _bad = "#e5705f"; private _dim = "#9a9a9a";

private _lines = [];
_lines pushBack format ["<t size='1.45' font='RobotoCondensed' color='#f0f0f0'>%1</t>", _role get "name"];
if ((_role get "description") != "") then { _lines pushBack format ["<t color='#c8c8c8'>%1</t>", _role get "description"] };
_lines pushBack "";

// Requirements
private _req = (_role get "requires") apply {
	format ["<t color='%1'>%2 %3</t>", [_bad, _good] select (_x in _quals), _x call _qName, ["(missing)", "(held)"] select (_x in _quals)]
};
private _any = _role get "requiresAny";
if (_any isNotEqualTo []) then {
	private _has = _any findAny _quals > -1;
	_req pushBack format ["<t color='%1'>One of: %2 %3</t>", [_bad, _good] select _has, (_any apply { _x call _qName }) joinString " / ", ["(missing)", "(held)"] select _has];
};
_lines pushBack format ["<t color='%1'>Requires:</t> %2", _dim, ["none", _req joinString ", "] select (_req isNotEqualTo [])];

// Optics + weight
private _optic = RTGRA_opticCapBase;
{ _optic = _optic max ((RTGRA_qualMap getOrDefault [_x, ["", "", 0]]) # 2) } forEach _quals;
_lines pushBack format ["<t color='%1'>Optics:</t> up to %2x%3", _dim, _optic, ["", " (role-listed optics always allowed)"] select (_id == "SDM")];
_lines pushBack format ["<t color='%1'>Weight limit:</t> %2 lb", _dim, [RTGRA_weightLimitLb, RTGRA_weightLimitBlackfootLb] select (_role get "blackfoot")];
if (_role get "restricted") then { _lines pushBack format ["<t color='%1'>May carry restricted items for this role.</t>", _dim] };

_lines pushBack "";
_lines pushBack ([
	format ["<t color='%1'>Unavailable: %2</t>", _bad, _why],
	format ["<t color='%1'>Available</t>", _good]
] select _ok);

(_d displayCtrl 1101) ctrlSetStructuredText parseText ("<t font='RobotoCondensed'>" + (_lines joinString "<br/>") + "</t>");

private _admin = is3DENPreview || {!isMultiplayer} || {serverCommandAvailable "#kick"};
private _btn = _d displayCtrl 1600;
_btn ctrlEnable (!(RTGRA_ui get "busy") && {_ok || _admin});
_btn ctrlSetText (["Select role & open arsenal", "Override: select anyway"] select (!_ok && _admin));
