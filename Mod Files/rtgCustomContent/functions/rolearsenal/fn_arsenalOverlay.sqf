/*
	RTGRA_fnc_arsenalOverlay  (client, from the ace_arsenal_displayOpened handler in RTGRA_fnc_init)
	[display]  Adds two things to the open ACE arsenal, only when it was opened as the Role Arsenal:

	1. Role banner, top centre (like the RTG RoleArsenalHUD): purple bar, logo, role on the left, camo on the right.
	   Sized in pixelGrid units, so it follows each player's interface size like ACE's own controls.

	2. Weight bar inside ACE's own weight box. From ACE3 addons\arsenal\ui\RscAttributes.hpp: the box is the controls
	   group IDC_totalWeight (8) holding a background, the "Weight:" title (class totalWeightTitle, idc -1) and the
	   value text IDC_totalWeightText (801, set by ACE whenever the loadout changes). The fill and our text are created
	   INSIDE that group, so they line up on any monitor and hide with ACE's Hide button. ACE's title and value are
	   hidden and redrawn on top of the fill with the role's limit added. Blue, orange from 90%, red when over.
	   If a future ACE renumbers these controls, update the two idc numbers below.
*/
params ["_display"];
private _u = pixelGrid * pixelW;
private _v = pixelGrid * pixelH;
private _role = RTGRA_roleMap getOrDefault [player getVariable ["RTGRA_role", ""], createHashMap];

// ---------------------------------------------------- 1. role banner
private _w = 34 * _u;
private _h = 4.2 * _v;
private _x0 = safeZoneX + (safeZoneW - _w) / 2;
private _y0 = safeZoneY + 1.5 * _v;
private _bg = _display ctrlCreate ["RscText", -1];
_bg ctrlSetPosition [_x0, _y0, _w, _h];
_bg ctrlSetBackgroundColor [0.36, 0.17, 0.52, 0.95];   // RTG purple
_bg ctrlCommit 0;
private _logo = _display ctrlCreate ["RscPicture", -1];
_logo ctrlSetPosition [_x0 + 0.3 * _u, _y0 + 0.3 * _v, 3.6 * _u, 3.6 * _v];
_logo ctrlSetText (RTGRA_path + "ui\logo_rtg_ca.paa");
_logo ctrlCommit 0;
private _banner = _display ctrlCreate ["RscStructuredText", -1];
_banner ctrlSetPosition [_x0 + 4.2 * _u, _y0 + 0.55 * _v, _w - 4.6 * _u, _h - 0.6 * _v];
_banner ctrlSetFontHeight (2.2 * _v);
_banner ctrlSetStructuredText parseText format [
	"<t font='RobotoCondensed' size='1.2' color='#ffffff'>%1</t><t align='right' font='RobotoCondensed' size='0.9' color='#e2d3f0'>%2</t>",
	_role getOrDefault ["name", "No role selected"], RTGRA_camoName];
_banner ctrlCommit 0;

// ---------------------------------------------------- 2. weight bar in ACE's weight box
private _grp = _display displayCtrl 8;     // IDC_totalWeight
private _val = _display displayCtrl 801;   // IDC_totalWeightText
if (isNull _grp || {isNull _val}) exitWith { diag_log text "[RTGRA] ACE weight box (idc 8 / 801) not found - weight bar skipped" };
(ctrlPosition _grp) params ["", "", "_gw", "_gh"];
{
	if (ctrlParentControlsGroup _x isEqualTo _grp && {ctrlClassName _x == "totalWeightTitle" || {_x isEqualTo _val}}) then { _x ctrlShow false };
} forEach allControls _display;

private _fill = _display ctrlCreate ["RscText", -1, _grp];
_fill ctrlSetPosition [0, 0, 0, _gh];
_fill ctrlCommit 0;
private _txt = _display ctrlCreate ["RscStructuredText", -1, _grp];
_txt ctrlSetPosition [_gw * 0.01, _gh * 0.1, _gw * 0.98, _gh * 0.9];
_txt ctrlSetFontHeight (_gh * 0.7);
_txt ctrlCommit 0;

private _limit = [RTGRA_weightLimitLb, RTGRA_weightLimitBlackfootLb] select (_role getOrDefault ["blackfoot", false]);

[{
	params ["_args", "_pfh"];
	_args params ["_display", "_val", "_fill", "_txt", "_gw", "_gh", "_limit"];
	if (isNull _display) exitWith { [_pfh] call CBA_fnc_removePerFrameHandler };
	private _lb = (loadAbs player) * 0.1;   // pounds; same sum as RTGRA_fnc_checkLoadout
	private _f = (_lb / _limit) min 1;
	_fill ctrlSetPosition [0, 0, _gw * _f, _gh];
	_fill ctrlSetBackgroundColor (switch (true) do {
		case (_lb > _limit): { [0.80, 0.25, 0.20, 0.9] };      // over
		case (_f >= 0.9):    { [0.85, 0.55, 0.12, 0.9] };      // close
		default              { [0.36, 0.17, 0.52, 0.9] };   // RTG purple
	});
	_fill ctrlCommit 0;
	_txt ctrlSetStructuredText parseText format [
		"<t font='RobotoCondensed' color='#ffffff' shadow='1'>Weight:</t><t align='right' font='RobotoCondensed' color='#ffffff' shadow='1'>%1 <t color='#e2d3f0'>/ %2 lb</t></t>",
		ctrlText _val, _limit];   // ACE keeps updating its (hidden) value text
}, 0.2, [_display, _val, _fill, _txt, _gw, _gh, _limit]] call CBA_fnc_addPerFrameHandler;
