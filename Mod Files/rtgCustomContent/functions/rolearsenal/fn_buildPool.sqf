/*
	RTGRA_fnc_buildPool  (client)
	Arsenal contents for one role. Everything heavy was done once by RTGRA_fnc_prepare, so this is
	only HashMap merges, and the result is cached per role + quals.
	Returns [pool, explicit, noTab]   HashMaps of configName -> true
	  noTab    : items of the role's ignoreTab = 1 groups (they pass the Ranger Tab rule; RTGRA_fnc_checkLoadout skips them too)
	  explicit : items from the role's ItemGroups (these bypass the optic cap and listedOnly; tabbedItems still need the Tab)

	Rules:
	  1. Items of the role's ItemGroups. A group with qual = "X" only counts if the player declared X.
	  2. allSidearms = 1: every allowed handgun
	  3. Compatible magazines of those weapons, every attachment, and optics up to the player's cap
	     (cap = opticCapBase, raised by marksmanship quals; optics listed in an ItemGroup are exempt)
	  4. Open gear (camo-filtered uniforms, vests, helmets, backpacks, facewear, NVGs)
	  5. Removed: banned + template blacklist (always), listedOnly (unless listed),
	     restrictedItems (unless restricted = 1 or listed), tabbedItems + tabbedExtra (unless Ranger Tab, even if listed,
	     except items of a group with ignoreTab = 1)
*/
params ["_roleId", ["_quals", player getVariable ["RTGRA_quals", []]]];

private _q = +_quals;
_q sort true;
private _key = str [_roleId, _q];
private _cached = RTGRA_poolCache getOrDefault [_key, []];
if (_cached isNotEqualTo []) exitWith { _cached };

private _role = RTGRA_roleMap get _roleId;
private _hasTab = "TAB" in _quals;
private _allowRestricted = _role get "restricted";
private _cap = RTGRA_opticCapBase;
{ _cap = _cap max ((RTGRA_qualMap getOrDefault [_x, ["", "", 0]]) # 2) } forEach _quals;

private _explicit = createHashMap;
private _noTab = createHashMap;   // items of ignoreTab = 1 groups: they pass the Ranger Tab rule
private _derived = [];
{
	private _need = RTGRA_groupQual getOrDefault [_x, ""];
	if (_need == "" || {_need in _quals}) then {
		_explicit merge (RTGRA_groupItems getOrDefault [_x, createHashMap]);
		if (RTGRA_groupIgnoreTab getOrDefault [_x, false]) then { _noTab merge (RTGRA_groupItems getOrDefault [_x, createHashMap]) };
		_derived pushBack (RTGRA_groupDerived getOrDefault [_x, [[]]]);
	};
} forEach (_role get "groups");
if (RTGRA_allSidearms) then { _derived pushBack [RTGRA_sidearms]; _derived pushBack RTGRA_sidearmDerived };

// Candidates that still need the role/qual checks (small: weapons, mags, attachments)
private _check = createHashMap;
{ { _check set [_x, true] } forEach (_x # 0) } forEach _derived;
{ _check set [_x, true] } forEach RTGRA_attachments;
{ _x params ["_name", "_mag"]; if (_mag <= _cap + 0.25) then { _check set [_name, true] } } forEach RTGRA_optics;

private _pool = +_explicit;
{
	if !(_x in _explicit) then {
		private _lc = toLowerANSI _x;
		if !(
			(_lc in RTGRA_blacklist) || {_lc in RTGRA_banned} || {_lc in RTGRA_listedOnly}
			|| {!_allowRestricted && {_lc in RTGRA_restricted}}
			|| {!_hasTab && {_lc in RTGRA_tabbed}}
		) then { _pool set [_x, true] };
	};
} forEach _check;
{   // explicit items still obey the template blacklist / banned list, and the Ranger Tab rule
	private _lc = toLowerANSI _x;
	if ((_lc in RTGRA_blacklist) || {_lc in RTGRA_banned} || {!_hasTab && {_lc in RTGRA_tabbed} && {!(_x in _noTab)}}) then { _pool deleteAt _x };
} forEach keys _explicit;

// Open gear, pre-filtered
{ _pool set [_x, true] } forEach RTGRA_openBase;
if (_allowRestricted) then { { if (_hasTab || {!(toLowerANSI _x in RTGRA_tabbed)}) then { _pool set [_x, true] } } forEach RTGRA_openRestricted };
if (_hasTab) then { { _pool set [_x, true] } forEach RTGRA_openTabbed };

private _result = [_pool, _explicit, _noTab];
RTGRA_poolCache set [_key, _result];
_result
