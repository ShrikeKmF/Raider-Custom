/*
	RTGRA_fnc_camoKit  (client)
	[loadout, camo] -> the loadout switched to that camo and to the kit uniform colour (getUnitLoadout format,
	not the extended pair). Used by RTGRA_fnc_kitFor for default kits.

	Camo: for every uniform / vest / helmet / backpack / facewear / NVG, a part of the classname that is another
	camo's token (class Camo in config.hpp) is swapped for this camo's first token:
	  17RBN_G3_DTGR_T_Long -> 17RBN_G3_MC_T_Long      (exact class exists)
	  17RBN_G3_DTGR_T_Long -> 17RBN_G3_M81_?_Long     (no exact match: closest "17RBN_G3_M81_*_Long")
	  tfa_eagle_mc         -> tfa_eagle_m81
	Colour (uniforms only): after the camo part, a colour token (class UniformColours) is swapped for
	RTGRA_uniformColour's token if that variant exists:  17RBN_G3_M81_B_Long -> 17RBN_G3_M81_G_Long  (GREEN)
	If nothing fits, the item is kept (coyote vests and helmets suit every camo).
*/
params ["_loadout", ["_camo", RTGRA_camo]];
private _tok = RTGRA_camoTokens getOrDefault [_camo, []];
private _colTok = (RTGRA_colourTokens getOrDefault [RTGRA_uniformColour, []]) param [0, ""];
if (_tok isEqualTo [] && {_colTok == ""}) exitWith { +_loadout };
private _primary = _tok param [0, ""];
private _done = createHashMap;

// "17RBN_G3_M81_*_Long" -> the shortest indexed class of the same category
private _closest = {
	params ["_patterns", "_cat"];
	private _out = "";
	{
		private _m = (([_x] call RTGRA_fnc_resolve) # 0) select { ((RTGRA_index getOrDefault [toLowerANSI _x, ["", ""]]) # 1) == _cat };
		if (_m isNotEqualTo []) exitWith {
			_m = _m apply { [count _x, toLowerANSI _x, _x] };
			_m sort true;
			_out = (_m # 0) # 2;
		};
	} forEach _patterns;
	_out
};
// Swap one "_" part of a classname, matching the original's case
private _swapPart = {
	params ["_parts", "_i", "_new"];
	private _old = _parts # _i;
	private _p = +_parts;
	_p set [_i, [_new, toUpperANSI _new] select (_old isEqualTo toUpperANSI _old)];
	_p
};

private _one = {
	params ["_s"];
	private _lc = toLowerANSI _s;
	if (_lc in _done) exitWith { _done get _lc };
	private _out = _s;
	private _cat = (RTGRA_index getOrDefault [_lc, ["", ""]]) # 1;
	if (_cat in RTGRA_openCategories) then {
		// ---- camo
		if (_primary != "") then {
			private _parts = _out splitString "_";
			private _i = _parts findIf { private _p = toLowerANSI _x; (_p in RTGRA_allCamoTokens) && {!(_p in _tok)} };
			if (_i > -1) then {
				private _p = [_parts, _i, _primary] call _swapPart;
				private _exact = _p joinString "_";
				if (toLowerANSI _exact in RTGRA_index) then {
					_out = (RTGRA_index get toLowerANSI _exact) # 0;
				} else {
					private _head = (_p select [0, _i + 1]) joinString "_";
					private _tries = if (_i < count _p - 1) then { [_head + "_*_" + (_p select -1), _head + "_*"] } else { [_head + "*"] };
					private _c = [_tries, _cat] call _closest;
					if (_c != "") then { _out = _c };
				};
			};
		};
		// ---- uniform colour (the colour part comes after the camo part)
		if (_cat == "uniform" && {_colTok != ""}) then {
			private _parts = _out splitString "_";
			private _ci = _parts findIf { (toLowerANSI _x) in RTGRA_allCamoTokens };
			if (_ci > -1) then {
				private _i = -1;
				{ if (_forEachIndex > _ci && {(toLowerANSI _x) in RTGRA_allColourTokens}) exitWith { _i = _forEachIndex } } forEach _parts;
				if (_i > -1 && {toLowerANSI (_parts # _i) != _colTok}) then {
					private _cand = ([_parts, _i, _colTok] call _swapPart) joinString "_";
					if (toLowerANSI _cand in RTGRA_index) then { _out = (RTGRA_index get toLowerANSI _cand) # 0 };
				};
			};
		};
	};
	_done set [_lc, _out];
	_out
};

private _conv = {
	params ["_a"];
	_a apply {
		if (_x isEqualType []) then { [_x] call _conv } else {
			if (_x isEqualType "" && {_x != ""}) then { [_x] call _one } else { _x }
		}
	}
};
[_loadout] call _conv
