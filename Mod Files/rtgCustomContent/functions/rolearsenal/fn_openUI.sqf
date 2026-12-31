/*
	RTGRA_fnc_openUI  (client)
	Role selection screen.

	+----------------------------------------------------------------------+
	| [logo] Raider Tactical Group  Role Arsenal            Camo: MultiCam |
	+---------------------------+------------------------------------------+
	| [icon] Squad Leader       | Role name / description                  |
	| [icon] Medic              | Requirements (held / missing), optic cap,|
	| [icon] Rifleman           | weight limit, available or why not       |
	|  ... greyed = unavailable +------------------------------------------+
	|      (hover for reason)   | QUALIFICATIONS (self-declared, logged)   |
	|                           | [x] Ranger Tab     [ ] Combat Life Saver |
	|                           | [ ] Marksman 26/40 [ ] 68W Medic   ...   |
	+---------------------------+------------------------------------------+
	| status line                          [ Cancel ] [ Select & open ]    |
	+----------------------------------------------------------------------+

	Purple header bar, near-black page, dark grey cards.
	Qual boxes pre-fill from the server's saved record. Ticking a box re-evaluates the list
	immediately; the server re-checks everything when you press Select.
*/
if (!hasInterface) exitWith {};
if !(RTGRA_ready) exitWith { hint format ["Role Arsenal is still loading (%1). Try again in a few seconds.", missionNamespace getVariable ["RTGRA_prepareStep", "index"]] };
if (!isNull (uiNamespace getVariable ["RTGRA_display", displayNull])) exitWith {};

private _d = (findDisplay 46) createDisplay "RscDisplayEmpty";
uiNamespace setVariable ["RTGRA_display", _d];

RTGRA_ui = createHashMapFromArray [
	["state", []], ["prefilled", false], ["busy", false], ["sel", ""],
	["avail", createHashMap], ["boxes", []]
];

// Panel geometry (fractions of the panel -> screen)
// Fixed shape on every monitor (4:3 to 32:9): height is 76% of the screen, width keeps a 1.64:1 ratio in
// real pixels (pixelW / pixelH), shrunk to fit if the screen is narrower than that.
private _aspect = 1.64;
private _H = safeZoneH * 0.76;
private _W = (_H / pixelH) * _aspect * pixelW;
if (_W > safeZoneW * 0.96) then { private _k = safeZoneW * 0.96 / _W; _W = _W * _k; _H = _H * _k };
private _sq = 1 / _aspect;                  // width fraction that makes a square from a height fraction
private _fh = { _H * _this };               // font height from a fraction of the panel height
private _X0 = safeZoneX + (safeZoneW - _W) / 2;
private _Y0 = safeZoneY + (safeZoneH - _H) / 2;
private _mk = {
	params ["_type", "_px", "_py", "_pw", "_ph", ["_idc", -1]];
	private _c = _d ctrlCreate [_type, _idc];
	_c ctrlSetPosition [_X0 + _px * _W, _Y0 + _py * _H, _pw * _W, _ph * _H];
	_c ctrlCommit 0;
	_c
};

// RTG palette
private _page = [0.067, 0.067, 0.067, 0.97];   // #111111
private _card = [0.133, 0.133, 0.133, 1];      // #222222
private _blue = [0.36, 0.17, 0.52, 1];      // RTG purple header

private _bg = ["RscText", 0, 0, 1, 1] call _mk;
_bg ctrlSetBackgroundColor _page;

private _bar = ["RscText", 0, 0, 1, 0.075] call _mk;
_bar ctrlSetBackgroundColor _blue;
private _logoH = 0.06;
private _logo = ["RscPicture", 0.008, 0.0075, _logoH * _sq, _logoH] call _mk;
_logo ctrlSetText (RTGRA_path + "ui\logo_rtg_ca.paa");
private _title = ["RscStructuredText", 0.008 + _logoH * _sq + 0.01, 0.014, 0.97 - _logoH * _sq, 0.055, 1100] call _mk;
_title ctrlSetFontHeight (0.034 call _fh);
_title ctrlSetStructuredText parseText "<t size='1.25' font='RobotoCondensed'>Raider Tactical Group</t>";

private _list = ["RscListBox", 0.01, 0.09, 0.37, 0.79, 1500] call _mk;
_list ctrlSetBackgroundColor _card;
_list ctrlSetFont "RobotoCondensed";
_list ctrlSetFontHeight (0.034 call _fh);
_list ctrlAddEventHandler ["LBSelChanged", {
	params ["_ctrl", "_i"];
	if (_i < 0) exitWith {};
	RTGRA_ui set ["sel", _ctrl lbData _i];
	call RTGRA_fnc_uiDetails;
}];
_list ctrlAddEventHandler ["LBDblClick", { call RTGRA_fnc_uiSelect }];

private _detBg = ["RscText", 0.39, 0.09, 0.60, 0.44] call _mk;
_detBg ctrlSetBackgroundColor _card;
private _det = ["RscStructuredText", 0.405, 0.105, 0.57, 0.41, 1101] call _mk;
_det ctrlSetFontHeight (0.030 call _fh);

private _qBg = ["RscText", 0.39, 0.545, 0.60, 0.335] call _mk;
_qBg ctrlSetBackgroundColor _card;
private _qh = ["RscStructuredText", 0.405, 0.555, 0.57, 0.045] call _mk;
_qh ctrlSetFontHeight (0.032 call _fh);
_qh ctrlSetStructuredText parseText "<t font='RobotoCondensed' size='1.1' color='#e8e8e8'>Qualifications</t>";

// Qual checkboxes, two columns
private _boxH = 0.04;
private _boxW = _boxH * _sq;   // square
{
	private _q = RTGRA_qualMap get _x;
	private _col = _forEachIndex % 2;
	private _row = floor (_forEachIndex / 2);
	private _bx = 0.405 + _col * 0.29;
	private _by = 0.60 + _row * 0.046;
	private _cb = ["RscCheckBox", _bx, _by, _boxW, _boxH] call _mk;
	_cb setVariable ["RTGRA_qual", _x];
	private _lbl = ["RscText", _bx + _boxW + 0.004, _by, 0.25, _boxH] call _mk;
	_lbl ctrlSetText (_q # 0);
	_lbl ctrlSetFont "RobotoCondensed";
	_lbl ctrlSetFontHeight (0.030 call _fh);
	_lbl ctrlSetTextColor [0.86, 0.86, 0.86, 1];
	if ((_q # 1) != "") then { _lbl ctrlSetTooltip (_q # 1); _cb ctrlSetTooltip (_q # 1) };
	_cb ctrlAddEventHandler ["CheckedChanged", {
		params ["_ctrl", "_checked"];
		private _id = _ctrl getVariable "RTGRA_qual";
		private _ex = (RTGRA_qualMap get _id) # 3;
		if (_checked isEqualTo 1 && {_ex != ""}) then {   // exclusive group: untick the others
			{
				_x params ["_qid", "_box"];
				if (_qid != _id && {((RTGRA_qualMap get _qid) # 3) == _ex}) then { _box cbSetChecked false };
			} forEach (RTGRA_ui get "boxes");
		};
		call RTGRA_fnc_uiRefresh;
	}];
	(RTGRA_ui get "boxes") pushBack [_x, _cb];
} forEach RTGRA_qualOrder;

private _status = ["RscStructuredText", 0.01, 0.905, 0.57, 0.08, 1102] call _mk;
_status ctrlSetFontHeight (0.028 call _fh);

private _cancel = ["RscButton", 0.60, 0.905, 0.14, 0.075] call _mk;
_cancel ctrlSetText "Cancel";
_cancel ctrlSetBackgroundColor [0.2, 0.2, 0.2, 1];   // #333333
_cancel ctrlSetFont "RobotoCondensed";
_cancel ctrlSetFontHeight (0.032 call _fh);
_cancel ctrlAddEventHandler ["ButtonClick", { (uiNamespace getVariable ["RTGRA_display", displayNull]) closeDisplay 2 }];

private _ok = ["RscButton", 0.75, 0.905, 0.24, 0.075, 1600] call _mk;
_ok ctrlSetText "Select role & open arsenal";
_ok ctrlSetBackgroundColor _blue;
_ok ctrlSetActiveColor [0.149, 0.443, 0.659, 1];
_ok ctrlSetFont "RobotoCondensed";
_ok ctrlSetFontHeight (0.032 call _fh);
_ok ctrlAddEventHandler ["ButtonClick", { call RTGRA_fnc_uiSelect }];
_ok ctrlEnable false;

["RTGRA_reqState", [player]] call CBA_fnc_serverEvent;
