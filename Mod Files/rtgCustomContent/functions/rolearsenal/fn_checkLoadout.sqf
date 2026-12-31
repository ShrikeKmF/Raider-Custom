/*
	RTGRA_fnc_checkLoadout
	Checks the player's kit against "Weight Limits & Ammunition" and DisallowedEquipment.
	Called when the Role Arsenal closes (a clean result is what lets the kit save).
	Violations: hint to the player, hint to their group leader, logged to the server.
	Nothing is removed - leaders decide.
*/
params [["_fromArsenal", false]];

private _roleId = player getVariable ["RTGRA_role", ""];
private _role = RTGRA_roleMap getOrDefault [_roleId, createHashMapFromArray [["name", "No role"], ["restricted", false], ["blackfoot", false]]];
private _roleName = _role get "name";
private _quals = player getVariable ["RTGRA_quals", []];
private _issues = [];
private _tabUsed = [];

// ---------------------------------------------------- weight in pounds (ACE: loadAbs is in 0.1 lb)
private _lb = (loadAbs player) * 0.1;
private _limit = [RTGRA_weightLimitLb, RTGRA_weightLimitBlackfootLb] select (_role get "blackfoot");
if (_lb > _limit) then {
	_issues pushBack format ["Weight %1 lb is over the %2 lb limit", _lb toFixed 1, _limit];
};

// ---------------------------------------------------- spare ammo (loaded mags don't count)
private _countSpare = {
	params ["_weapon"];
	if (_weapon == "") exitWith { [0, 0] };
	private _compat = ([_weapon] call CBA_fnc_compatibleMagazines) apply { toLowerANSI _x };
	private _mags = 0; private _belts = 0;
	{
		_x params ["_cls", "_ammo", "_loaded"];
		if (!_loaded && {toLowerANSI _cls in _compat}) then {
			private _cap = getNumber (configFile >> "CfgMagazines" >> _cls >> "count");
			if (_cap >= 100) then { _belts = _belts + 1 } else { _mags = _mags + 1 };
		};
	} forEach magazinesAmmoFull player;
	[_mags, _belts]
};

([primaryWeapon player] call _countSpare) params ["_mags", "_belts"];
if (_mags > RTGRA_maxRifleMags && {!(_role getOrDefault ["noAmmoLimit", false])}) then { _issues pushBack format ["%1 spare rifle mags (max %2)", _mags, RTGRA_maxRifleMags] };
if (_belts > RTGRA_maxBelts && {!(_role getOrDefault ["noAmmoLimit", false])}) then { _issues pushBack format ["%1 spare belts (max %2)", _belts, RTGRA_maxBelts] };

if (_roleId == "MAT") then {
	([secondaryWeapon player] call _countSpare) params ["_rounds", "_big"];
	if (_rounds + _big > RTGRA_maxMATRounds) then {
		_issues pushBack format ["%1 spare MAT rounds (max %2)", _rounds + _big, RTGRA_maxMATRounds];
	};
};

// ---------------------------------------------------- disallowed / tabbed items carried
private _classes = (flatten getUnitLoadout player) select { _x isEqualType "" && {_x != ""} };
private _seen = createHashMap;
// Items of the role's ignoreTab = 1 groups (e.g. the SDM's HK417 / Mk17 LB) are fine without the Tab
private _noTab = createHashMap;
if (RTGRA_ready && {_roleId in RTGRA_roleMap}) then {
	{ _noTab set [toLowerANSI _x, true] } forEach keys (([_roleId, _quals] call RTGRA_fnc_buildPool) param [2, createHashMap]);
};
{
	private _lc = toLowerANSI _x;
	if !(_lc in _seen) then {
		_seen set [_lc, true];
		if (_lc in RTGRA_blacklist) then { _issues pushBack format ["Blacklisted item: %1", _x] };
		if (_lc in RTGRA_tabbed && {!(_lc in _noTab)}) then {
			_tabUsed pushBack _x;
			if !("TAB" in _quals) then { _issues pushBack format ["Tabbed item without Ranger Tab: %1", _x] };
		};
		if (_lc in RTGRA_restricted && {!(_role get "restricted")}) then {
			_issues pushBack format ["Restricted item for this role: %1", _x];
		};
	};
} forEach _classes;

// ---------------------------------------------------- report
if (_tabUsed isNotEqualTo []) then { ["TABBED_ITEMS_CARRIED", _tabUsed joinString ","] call RTGRA_fnc_log };

if (_issues isEqualTo []) exitWith {
	if (!_fromArsenal) then { hint format ["Loadout OK for %1 (%2 lb / %3 lb)", _roleName, _lb toFixed 1, _limit] };
	true
};

private _text = format ["<t color='#ff5555' size='1.1'>Loadout issues - %1</t><br/>%2%3", _roleName, _issues joinString "<br/>",
	["", "<br/><t color='#aaaaaa' size='0.85'>Kit not saved until these are fixed.</t>"] select _fromArsenal];
hint parseText _text;
["LOADOUT_VIOLATION", _issues joinString " ; "] call RTGRA_fnc_log;

private _leader = leader group player;
if (_leader != player) then {
	["RTGRA_notify", [format ["<t size='1.1'>%1</t><br/>%2", name player, _text]], _leader] call CBA_fnc_targetEvent;
};
false
