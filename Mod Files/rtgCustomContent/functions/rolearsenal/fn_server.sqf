/*
	RTGRA_fnc_server  (server only, called from init)
	The server is the authority for roles:
	  - keeps who holds which role in which element pool (RTGRA_claims)
	  - enforces slot caps, qual requirements and per-slot locks
	  - saves every player's qual selections in the SERVER profile, keyed by Steam UID,
	    so they persist between missions and pre-fill the role screen
	  - writes every claim / change / denial to the server RPT:  [RTGRA] EVENT | Name (UID) | role=XX | detail
*/

RTGRA_serverLog = [];
RTGRA_claims = createHashMap;   // uid -> [instance, roleId, name]

// ---------------------------------------------------- persistent qual DB (server profile)
private _saved = profileNamespace getVariable ["RTGRA_qualDB", [[], []]];
RTGRA_qualDB = (_saved # 0) createHashMapFromArray (_saved # 1);   // uid -> [quals, name, lastChangedUTC]

// ---------------------------------------------------- personal kits (server profile)   uid -> [[ROLE_CAMO, kit]...]
private _savedKits = profileNamespace getVariable ["RTGRA_kitDB", [[], []]];
RTGRA_kitDB = (_savedKits # 0) createHashMapFromArray (_savedKits # 1);

RTGRA_fnc_serverLog = {
	params ["_event", "_name", "_uid", "_role", "_detail"];
	diag_log text format ["[RTGRA] %1 | %2 (%3) | role=%4 | %5", _event, _name, _uid, _role, _detail];
	RTGRA_serverLog pushBack [serverTime, _event, _name, _uid, _role, _detail];
};

RTGRA_fnc_serverCounts = {
	params ["_instance", "_excludeUid"];
	private _counts = createHashMap;
	{
		_y params ["_inst", "_role"];
		if (_inst == _instance && {_x != _excludeUid}) then { _counts set [_role, (_counts getOrDefault [_role, 0]) + 1] };
	} forEach RTGRA_claims;
	_counts
};

// ---------------------------------------------------- client asks for its screen data
["RTGRA_reqState", {
	params ["_unit"];
	if (isNull _unit) exitWith {};
	private _uid = getPlayerUID _unit;
	([groupId group _unit] call RTGRA_fnc_resolveElement) params ["_elem", "_instance"];
	private _counts = [_instance, _uid] call RTGRA_fnc_serverCounts;
	private _quals = (RTGRA_qualDB getOrDefault [_uid, [[]]]) # 0;
	private _current = (RTGRA_claims getOrDefault [_uid, ["", ""]]) # 1;
	private _holders = createHashMap;   // role -> names, so the screen can show who has what
	{
		_y params ["_inst", "_role", "_n"];
		if (_inst == _instance) then { (_holders getOrDefault [_role, [], true]) pushBack _n };
	} forEach RTGRA_claims;
	["RTGRA_state", [_elem, _instance, toArray _counts, _quals, _current, toArray _holders, groupId group _unit], _unit] call CBA_fnc_targetEvent;
}] call CBA_fnc_addEventHandler;

// ---------------------------------------------------- client asks for a role
["RTGRA_reqRole", {
	params ["_unit", "_roleId", "_quals"];
	if (isNull _unit) exitWith {};
	private _uid = getPlayerUID _unit;
	private _name = name _unit;

	// Sanitise quals: known ids only, one per exclusive group
	private _clean = [];
	private _groupsSeen = [];
	{
		private _q = RTGRA_qualMap getOrDefault [_x, []];
		if (_q isNotEqualTo [] && {!(_x in _clean)}) then {
			private _ex = _q # 3;
			if (_ex == "" || {!(_ex in _groupsSeen)}) then { _clean pushBack _x; if (_ex != "") then { _groupsSeen pushBack _ex } };
		};
	} forEach _quals;

	// Diff against the saved record and persist
	private _old = (RTGRA_qualDB getOrDefault [_uid, [[]]]) # 0;
	{ ["QUAL_CLAIM",  _name, _uid, _roleId, _x] call RTGRA_fnc_serverLog } forEach (_clean - _old);
	{ ["QUAL_REMOVE", _name, _uid, _roleId, _x] call RTGRA_fnc_serverLog } forEach (_old - _clean);
	if (_clean isNotEqualTo _old || {!(_uid in RTGRA_qualDB)}) then {
		RTGRA_qualDB set [_uid, [_clean, _name, systemTimeUTC]];
		profileNamespace setVariable ["RTGRA_qualDB", toArray RTGRA_qualDB];
		saveProfileNamespace;
	};
	_unit setVariable ["RTGRA_quals", _clean, true];

	// Validate the role
	([groupId group _unit] call RTGRA_fnc_resolveElement) params ["_elem", "_instance"];
	private _slots = (RTGRA_elementMap getOrDefault [_elem, ["", "", [], createHashMap]]) # 3;
	private _cap = [-1, _slots getOrDefault [_roleId, 0]] select RTGRA_slotLimits;   // slotLimits = 0: every role open
	private _taken = ([_instance, _uid] call RTGRA_fnc_serverCounts) getOrDefault [_roleId, 0];
	([_roleId, _clean, _cap, _taken, _unit getVariable ["RTGRA_lockRole", ""]] call RTGRA_fnc_roleCheck) params ["_ok", "_reason"];

	private _override = !_ok && {!isMultiplayer || {admin (owner _unit) > 0} || {!isNull getAssignedCuratorLogic _unit}};
	if (!_ok && !_override) exitWith {
		["ROLE_DENIED", _name, _uid, _roleId, format ["%1 | %2", _instance, _reason]] call RTGRA_fnc_serverLog;
		["RTGRA_roleResult", [false, _roleId, _reason, _clean], _unit] call CBA_fnc_targetEvent;
	};

	RTGRA_claims set [_uid, [_instance, _roleId, _name]];
	_unit setVariable ["RTGRA_role", _roleId, true];
	_unit setVariable ["RTGRA_instance", _instance, true];
	[["ROLE_CLAIM", "ROLE_OVERRIDE"] select _override, _name, _uid, _roleId,
		format ["%1 (%2) | quals=%3%4", _instance, _elem, _clean joinString ",", ["", " | bypassed: " + _reason] select _override]] call RTGRA_fnc_serverLog;
	private _kitKey = format ["%1_%2", _roleId, RTGRA_camo];
	private _saved = (((RTGRA_kitDB getOrDefault [_uid, []]) select { (_x # 0) == _kitKey }) param [0, ["", []]]) # 1;
	["RTGRA_roleResult", [true, _roleId, "", _clean, _saved], _unit] call CBA_fnc_targetEvent;
}] call CBA_fnc_addEventHandler;

// ---------------------------------------------------- client saves / clears their personal kit for a role
["RTGRA_saveKit", {
	params ["_unit", "_roleId", "_kit"];
	if (isNull _unit || {!(_roleId in RTGRA_roleMap)}) exitWith {};
	private _uid = getPlayerUID _unit;
	private _key = format ["%1_%2", _roleId, RTGRA_camo];
	private _mine = (RTGRA_kitDB getOrDefault [_uid, []]) select { (_x # 0) != _key };
	if (_kit isNotEqualTo []) then { _mine pushBack [_key, _kit] };
	RTGRA_kitDB set [_uid, _mine];
	profileNamespace setVariable ["RTGRA_kitDB", toArray RTGRA_kitDB];
	saveProfileNamespace;
	[["KIT_SAVED", "KIT_CLEARED"] select (_kit isEqualTo []), name _unit, _uid, _roleId, RTGRA_camo] call RTGRA_fnc_serverLog;
}] call CBA_fnc_addEventHandler;

// ---------------------------------------------------- client-side events forwarded for the log
["RTGRA_log", {
	params ["_name", "_uid", "_event", "_role", "_detail"];
	[_event, _name, _uid, _role, _detail] call RTGRA_fnc_serverLog;
}] call CBA_fnc_addEventHandler;

// ---------------------------------------------------- free a role when its player leaves
addMissionEventHandler ["HandleDisconnect", {
	params ["_unit", "_id", "_uid", "_name"];
	private _c = RTGRA_claims getOrDefault [_uid, []];
	if (_c isNotEqualTo []) then {
		RTGRA_claims deleteAt _uid;
		["ROLE_RELEASE", _name, _uid, _c # 1, "disconnected"] call RTGRA_fnc_serverLog;
	};
	false
}];

diag_log text format ["[RTGRA] Role Arsenal %1 server ready. camo=%2 savedPlayers=%3 savedKits=%5 templateRestrictions=%4",
	RTGRA_version, RTGRA_camo, count RTGRA_qualDB, isClass (missionConfigFile >> "DisallowedEquipment"), count RTGRA_kitDB];
