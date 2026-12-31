/*
	RTGRA_fnc_prepare  (client, scheduled, once after buildIndex)
	Does all the heavy work ONCE in the background, so choosing a role or opening the arsenal is only a few
	HashMap merges (RTGRA_fnc_buildPool). The result is cached per game session by RTGRA_fnc_init.

	RTGRA_fictional     : lowercase names of fictional (2035) weapons - dropped from "*" patterns and sidearms
	RTGRA_groupItems    : group -> HashMap configName -> true
	RTGRA_groupDerived  : group -> [mags[]]
	RTGRA_attachments   : every non-optic attachment;  RTGRA_optics : [[optic, magnification]...]
	RTGRA_sidearms      : allowed handguns,  RTGRA_sidearmDerived : their mags / attachments
	RTGRA_openBase      : gear (class Gear whitelist + default-kit gear; uniforms also camo-filtered) anyone may have,
	                     minus blacklist / banned / listedOnly
	RTGRA_openRestricted / RTGRA_openTabbed : open items that need restricted = 1 / Ranger Tab
	RTGRA_listedOnly, RTGRA_banned : lowercase sets;   RTGRA_tabbed gets tabbedExtra added
	Magazines over maxMagRounds are dropped, except for machine guns.
*/
private _t0 = diag_tickTime;
RTGRA_prepareStep = "patterns";

private _matchAll = { _this call RTGRA_fnc_matchList };   // [patterns] -> lowercase set, "-pattern" removes

// ---------------------------------------------------- global lists (RTGRA_lists: from items.hpp)
RTGRA_listedOnly = [RTGRA_lists get "listedOnly"] call _matchAll;
RTGRA_banned = [RTGRA_lists get "banned"] call _matchAll;
RTGRA_fictional = createHashMap;
if (RTGRA_excludeFictional) then {
	{
		if (((RTGRA_index getOrDefault [_x, ["", ""]]) # 1) in ["weapon", "handgun"]) then { RTGRA_fictional set [_x, true] };
	} forEach keys ([RTGRA_lists get "fictionalWeapons"] call _matchAll);
};
// Modern equivalents of stale template tabbedItems entries (start from the template list, so a re-Apply starts clean)
RTGRA_tabbed = +RTGRA_tabbedBase;
{ RTGRA_tabbed set [_x, true] } forEach keys ([RTGRA_lists get "tabbedExtra"] call _matchAll);
private _alwaysOut = { params ["_lc"]; (_lc in RTGRA_blacklist) || {_lc in RTGRA_banned} };

// ---------------------------------------------------- magazines of a weapon list
// Attachments are NOT worked out per weapon any more (that took minutes with ~2,700 MCC variants):
// every attachment in the modset is offered (ACE only shows the ones that fit the weapon in hand), optics are
// filtered by magnification. Magazines are worked out once per unique magazine setup, not once per weapon.
private _magCache = createHashMap;
private _maxMag = getNumber (RTGRA_cfg >> "maxMagRounds");   // 30: no 31+ round mags, except for machine guns
private _derive = {
	params ["_weapons"];
	private _mags = createHashMap;
	{
		private _c = configFile >> "CfgWeapons" >> _x;
		private _mg = _maxMag > 0 && {(([_x] call BIS_fnc_itemType) # 1) == "MachineGun"};
		private _k = [_mg, getArray (_c >> "magazines"), getArray (_c >> "magazineWell")];
		{ if (_x != "this") then { _k pushBack [getArray (_c >> _x >> "magazines"), getArray (_c >> _x >> "magazineWell")] } } forEach getArray (_c >> "muzzles");
		_k = str _k;
		private _m = _magCache getOrDefault [_k, -1];
		if (_m isEqualTo -1) then {
			_m = ([_x] call CBA_fnc_compatibleMagazines) select {
				!([toLowerANSI _x] call _alwaysOut)
				&& { _maxMag <= 0 || {_mg} || {getNumber (configFile >> "CfgMagazines" >> _x >> "count") <= _maxMag} }
			};
			_magCache set [_k, _m];
		};
		{ _mags set [_x, true] } forEach _m;
	} forEach _weapons;
	[keys _mags]
};
private _isWeapon = { ((RTGRA_index getOrDefault [toLowerANSI _this, ["", ""]]) # 1) in ["weapon", "handgun"] };

// ---------------------------------------------------- item groups
RTGRA_groupItems = createHashMap;
RTGRA_groupDerived = createHashMap;
private _n = 0;
{
	private _gid = _x;
	RTGRA_prepareStep = format ["item group %1 (%2/%3)", _gid, _n + 1, count RTGRA_groupMap];
	_n = _n + 1;
	private _out = createHashMap;
	private _exclude = [];
	{
		if ((_x select [0, 1]) == "-") then {
			_exclude pushBack toLowerANSI (_x select [1]);
		} else {
			([_x] call RTGRA_fnc_resolve) params ["_names", "_wild"];
			{
				// Fictional weapons are dropped from pattern matches; an exact name always stays
				if !(_wild && {toLowerANSI _x in RTGRA_fictional}) then { _out set [_x, true] };
			} forEach _names;
		};
	} forEach _y;
	if (_exclude isNotEqualTo []) then {
		{
			private _lc = toLowerANSI _x;
			if (_exclude findIf { [_lc, _x] call RTGRA_fnc_glob } > -1) then { _out deleteAt _x };
		} forEach keys _out;
	};
	RTGRA_groupItems set [_gid, _out];

	private _weapons = (keys _out) select { _x call _isWeapon };
	RTGRA_groupDerived set [_gid, [_weapons] call _derive];
} forEach RTGRA_groupMap;

// ---------------------------------------------------- sidearms
RTGRA_prepareStep = "sidearms";
private _sideEx = [RTGRA_lists get "sidearmExclude"] call _matchAll;
RTGRA_sidearms = [];
RTGRA_sidearmDerived = [[]];
if (RTGRA_allSidearms) then {
	RTGRA_sidearms = (RTGRA_byCategory getOrDefault ["handgun", []]) select {
		private _lc = toLowerANSI _x;
		!(_lc in RTGRA_fictional) && {!([_lc] call _alwaysOut)} && {!(_lc in _sideEx)}
	};
	RTGRA_sidearmDerived = [RTGRA_sidearms] call _derive;
};

// ---------------------------------------------------- attachments + optics (all of them; optics capped per player)
RTGRA_prepareStep = "attachments";
RTGRA_attachments = (RTGRA_byCategory getOrDefault ["attachment", []]) select {
	private _lc = toLowerANSI _x; !([_lc] call _alwaysOut) && {!(_lc in RTGRA_listedOnly)}
};
RTGRA_optics = ((RTGRA_byCategory getOrDefault ["optic", []]) select {
	private _lc = toLowerANSI _x; !([_lc] call _alwaysOut) && {!(_lc in RTGRA_listedOnly)}
}) apply { [_x, [_x] call RTGRA_fnc_maxMagnification] };

// ---------------------------------------------------- open categories, split by who may have them
RTGRA_prepareStep = "gear";
RTGRA_openBase = [];
RTGRA_openRestricted = [];
RTGRA_openTabbed = [];

// Everything a default kit uses is always allowed through the gear whitelist
private _kitGear = createHashMap;
private _collect = {
	params ["_a"];
	{
		if (_x isEqualType "") then { if (_x != "") then { _kitGear set [toLowerANSI _x, true] } } else {
			if (_x isEqualType []) then { [_x] call _collect };
		};
	} forEach _a;
};
{ [_y] call _collect } forEach RTGRA_kits;

private _gearMap = createHashMap;   // category -> [cat, items, names, note]
{ _gearMap set [_x # 0, _x] } forEach (RTGRA_lists get "gear");
private _nGear = 0;
{
	private _cat = _x;
	// Whitelist for this category (class Gear >> uniform / headgear / vest / backpack / goggles / nvg). No class = open.
	private _g = _gearMap getOrDefault [_cat, []];
	private _useList = _g isNotEqualTo [];
	private _inc = [];
	private _exc = [];
	{ if ((_x select [0, 1]) == "-") then { _exc pushBack toLowerANSI (_x select [1]) } else { _inc pushBack toLowerANSI _x } } forEach (_g param [1, []]);
	private _names = (_g param [2, []]) apply { toLowerANSI _x };
	private _root = configFile >> (switch (_cat) do { case "backpack": {"CfgVehicles"}; case "goggles": {"CfgGlasses"}; default {"CfgWeapons"} });
	{
		private _lc = toLowerANSI _x;
		private _ok = true;
		if (_cat == "uniform" && {RTGRA_camoInclude isNotEqualTo []}) then {
			_ok = (_lc splitString "_") findIf { _x in RTGRA_camoInclude } > -1;   // a whole part of the name is a camo token
		};
		if (_ok && {_useList} && {!(_lc in _kitGear)}) then {
			private _cls = _x;
			_ok = ((_inc findIf { [_lc, _x] call RTGRA_fnc_glob } > -1) || {
				_names isNotEqualTo [] && {
					private _dn = toLowerANSI getText (_root >> _cls >> "displayName");
					_names findIf { [_dn, _x] call RTGRA_fnc_glob } > -1
				}
			}) && { _exc findIf { [_lc, _x] call RTGRA_fnc_glob } == -1 };
		};
		if (_ok && {!([_lc] call _alwaysOut)} && {!(_lc in RTGRA_listedOnly)}) then {
			_nGear = _nGear + 1;
			switch (true) do {
				case (_lc in RTGRA_restricted): { RTGRA_openRestricted pushBack _x };
				case (_lc in RTGRA_tabbed): { RTGRA_openTabbed pushBack _x };
				default { RTGRA_openBase pushBack _x };
			};
		};
	} forEach (RTGRA_byCategory getOrDefault [_cat, []]);
} forEach RTGRA_openCategories;

RTGRA_poolCache = createHashMap;
RTGRA_prepareStep = "done";
diag_log text format ["[RTGRA] Prepared %1 groups, %2 sidearms, %3 open gear items, %4 fictional weapons in %5s",
	count RTGRA_groupItems, count RTGRA_sidearms, count RTGRA_openBase, count RTGRA_fictional, (diag_tickTime - _t0) toFixed 1];
if (RTGRA_debug) then {
	{ diag_log text format ["[RTGRA]   %1: %2 items, %3 mags", _x, count _y, count ((RTGRA_groupDerived get _x) # 0)] } forEach RTGRA_groupItems;
};
