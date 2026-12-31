/*
	RTGRA_fnc_init  (postInit, every machine)
	Entry point. Reads config.hpp + items.hpp (class RTGRA in the mod, or a mission override) into RTGRA_* globals,
	starts the server side, and on clients builds the item index, the ACE menus and the arsenal hooks.

	Order:  settings -> camo -> quals / item groups / roles / elements -> kits + template restrictions
	        -> server (RTGRA_fnc_server) -> client: actions, item index (cached per game session), kits, events
*/

RTGRA_path = "\rtgCustomContent\RoleArsenal\";   // mod files (kits, logo)
RTGRA_listNames = ["listedOnly", "fictionalWeapons", "tabbedExtra", "banned", "sidearmExclude"];

// A mission can switch the Role Arsenal off (RTGRA_enabled = 0; in description.ext / mission_settings.hpp)
if (getMissionConfigValue ["RTGRA_enabled", 1] isEqualTo 0) exitWith { diag_log text "[RTGRA] Disabled by the mission (RTGRA_enabled = 0)" };

// Config: the mod's class RTGRA (config.hpp + items.hpp). A mission may ship its own complete class RTGRA in
// description.ext to override it (for testing a change without rebuilding the mod).
RTGRA_cfg = missionConfigFile >> "RTGRA";
RTGRA_cfgSource = "mission";
if (!isClass RTGRA_cfg) then { RTGRA_cfg = configFile >> "RTGRA"; RTGRA_cfgSource = "mod" };
if (!isClass RTGRA_cfg) exitWith { diag_log text "[RTGRA] ERROR: class RTGRA not found (is the RTG mod (rtgCustomContent) loaded?)" };
diag_log text format ["[RTGRA] Using the %1 config", RTGRA_cfgSource];

// ---------------------------------------------------- settings (config.hpp > POLICY)
RTGRA_version                = getText (RTGRA_cfg >> "version");
RTGRA_opticCapBase           = getNumber (RTGRA_cfg >> "opticCapBase");
RTGRA_excludeFictional       = getNumber (RTGRA_cfg >> "excludeFictionalWeapons") == 1;
RTGRA_allSidearms            = getNumber (RTGRA_cfg >> "allSidearms") == 1;
RTGRA_weightLimitLb          = getNumber (RTGRA_cfg >> "weightLimit");
RTGRA_weightLimitBlackfootLb = getNumber (RTGRA_cfg >> "weightLimitBlackfoot");
RTGRA_maxRifleMags           = getNumber (RTGRA_cfg >> "maxRifleMags");
RTGRA_maxBelts               = getNumber (RTGRA_cfg >> "maxBelts");
RTGRA_maxMATRounds           = getNumber (RTGRA_cfg >> "maxMATRounds");
RTGRA_unmatched              = getText (RTGRA_cfg >> "unmatchedElement");
RTGRA_slotLimits             = getNumber (RTGRA_cfg >> "slotLimits") == 1;
RTGRA_fullArsenal            = getNumber (RTGRA_cfg >> "fullArsenal");
RTGRA_debug                  = getNumber (RTGRA_cfg >> "debug") == 1;
RTGRA_openCategories         = ["uniform", "vest", "headgear", "backpack", "goggles", "nvg"];   // filtered by class Gear
RTGRA_arsenalClasses         = ["rtg_ArsenalBox"];   // RTG Arsenal Box. Other objects: this setVariable ["RTGRA_arsenal", true, true];

// ---------------------------------------------------- camo: forced by the mission, else picked from the map (MapCamo)
RTGRA_camoTokens = createHashMap;      // camo -> [tokens]
RTGRA_allCamoTokens = createHashMap;   // token -> true
{
	private _t = (getArray (_x >> "tokens")) apply { toLowerANSI _x };
	RTGRA_camoTokens set [configName _x, _t];
	{ RTGRA_allCamoTokens set [_x, true] } forEach _t;
} forEach ("true" configClasses (RTGRA_cfg >> "Camo"));
RTGRA_camo = toUpperANSI (getMissionConfigValue ["RTGRA_camo", "AUTO"]);
RTGRA_camoSource = "mission";
if (RTGRA_camo in ["", "AUTO"]) then {
	RTGRA_camoSource = "map " + worldName;
	RTGRA_camo = toUpperANSI getText (RTGRA_cfg >> "MapCamo" >> worldName);
	if (RTGRA_camo == "") then {
		RTGRA_camo = toUpperANSI getText (RTGRA_cfg >> "MapCamo" >> "default");
		RTGRA_camoSource = "default (map " + worldName + " not listed)";
	};
};
if (RTGRA_camo == "TIGER") then { RTGRA_camo = "DTGR" };   // old name
if !(RTGRA_camo in RTGRA_camoTokens) then { RTGRA_camo = "ANY" };
RTGRA_camoName = getText (RTGRA_cfg >> "Camo" >> RTGRA_camo >> "name");
RTGRA_camoInclude = RTGRA_camoTokens get RTGRA_camo;   // uniform filter: a whole classname part must be one of these

// Default-kit uniform colour: mission RTGRA_uniformColour, else the camo's colour. RTGRA_uniform forces one class.
RTGRA_colourTokens = createHashMap;   // colour -> [tokens]
RTGRA_allColourTokens = createHashMap;
{
	private _t = (getArray _x) apply { toLowerANSI _x };
	RTGRA_colourTokens set [configName _x, _t];
	{ RTGRA_allColourTokens set [_x, true] } forEach _t;
} forEach configProperties [RTGRA_cfg >> "UniformColours", "isArray _x"];
RTGRA_uniformColour = toUpperANSI (getMissionConfigValue ["RTGRA_uniformColour", "AUTO"]);
if (RTGRA_uniformColour in ["", "AUTO"]) then { RTGRA_uniformColour = toUpperANSI getText (RTGRA_cfg >> "Camo" >> RTGRA_camo >> "colour") };
if !(RTGRA_uniformColour in RTGRA_colourTokens) then { RTGRA_uniformColour = "" };
RTGRA_uniformOverride = getMissionConfigValue ["RTGRA_uniform", ""];
diag_log text format ["[RTGRA] Camo %1 (%2) from %3. Kit uniform colour: %4%5", RTGRA_camo, RTGRA_camoName, RTGRA_camoSource,
	[RTGRA_uniformColour, "unchanged"] select (RTGRA_uniformColour == ""), ["", ", uniform forced to " + RTGRA_uniformOverride] select (RTGRA_uniformOverride != "")];

// ---------------------------------------------------- quals   id -> [name, note, opticCap, exclusive]
RTGRA_qualOrder = [];
RTGRA_qualMap = createHashMap;
{
	private _id = configName _x;
	RTGRA_qualOrder pushBack _id;
	RTGRA_qualMap set [_id, [getText (_x >> "name"), getText (_x >> "note"), getNumber (_x >> "opticCap"), getText (_x >> "exclusive")]];
} forEach ("true" configClasses (RTGRA_cfg >> "Quals"));

// ---------------------------------------------------- item lists (items.hpp): global lists, gear whitelist, item groups
[[RTGRA_cfg] call RTGRA_fnc_readLists] call RTGRA_fnc_applyLists;

// ---------------------------------------------------- roles   id -> HashMap
RTGRA_roleOrder = [];
RTGRA_roleMap = createHashMap;
{
	private _id = configName _x;
	RTGRA_roleOrder pushBack _id;
	RTGRA_roleMap set [_id, createHashMapFromArray [
		["id", _id],
		["name", getText (_x >> "name")],
		["icon", getText (_x >> "icon")],
		["description", getText (_x >> "description")],
		["groups", getArray (_x >> "groups")],
		["requires", getArray (_x >> "requires")],
		["requiresAny", getArray (_x >> "requiresAny")],
		["restricted", getNumber (_x >> "restricted") == 1],
		["blackfoot", getNumber (_x >> "blackfoot") == 1],
		["noAmmoLimit", getNumber (_x >> "noAmmoLimit") == 1]   // RTG: ammo carriers skip the spare mag / belt limits
	]];
} forEach ("true" configClasses (RTGRA_cfg >> "Roles"));

// ---------------------------------------------------- elements   [class, name, callsigns (lower), slots HashMap]
RTGRA_elements = [];
RTGRA_elementMap = createHashMap;
{
	private _slots = createHashMap;
	{ _slots set [configName _x, getNumber _x] } forEach configProperties [_x >> "Slots", "isNumber _x"];
	private _e = [configName _x, getText (_x >> "name"), (getArray (_x >> "callsigns")) apply { toLowerANSI _x }, _slots];
	RTGRA_elements pushBack _e;
	RTGRA_elementMap set [configName _x, _e];
} forEach ("true" configClasses (RTGRA_cfg >> "Elements"));

// ---------------------------------------------------- kits + template restrictions (defines\DisallowedEquipment.hpp)
call compileScript [RTGRA_path + "data\kits.sqf"];
call compileScript [RTGRA_path + "data\restrictions_fallback.sqf"];
private _readList = {
	params ["_cls"];
	private _cfg = missionConfigFile >> "DisallowedEquipment" >> _cls >> "items";
	private _list = if (isArray _cfg) then { getArray _cfg } else { RTGRA_fallbackRestrictions getOrDefault [_cls, []] };
	private _set = createHashMap;
	{ _set set [toLowerANSI _x, true] } forEach _list;
	_set
};
RTGRA_blacklist  = ["blacklisted"]     call _readList;
RTGRA_restricted = ["restrictedItems"] call _readList;
RTGRA_tabbedBase = ["tabbedItems"]     call _readList;   // RTGRA_fnc_prepare makes RTGRA_tabbed = this + tabbedExtra
RTGRA_tabbed     = +RTGRA_tabbedBase;

// ---------------------------------------------------- server
if (isServer) then { call RTGRA_fnc_server };

if (!hasInterface) exitWith {};

// ---------------------------------------------------- client
["RTGRA_notify", { params ["_msg"]; hint parseText _msg }] call CBA_fnc_addEventHandler;
["RTGRA_state", { _this call RTGRA_fnc_uiOnState }] call CBA_fnc_addEventHandler;
["RTGRA_roleResult", { _this call RTGRA_fnc_uiOnResult }] call CBA_fnc_addEventHandler;

RTGRA_ready = false;
[] spawn {
	waitUntil { !isNull player };
	call RTGRA_fnc_addActions;   // menus exist straight away; they say "still loading" until ready

	// Item index + per-group lists are the slow part (big modset). Same game session + same modset + same config
	// = reuse the last result, so restarts and re-launches are instant. Add any new config input to this key.
	private _key = str [RTGRA_version, RTGRA_camo, count activatedAddons, RTGRA_lists,
		getNumber (RTGRA_cfg >> "maxMagRounds"), RTGRA_camoInclude, RTGRA_excludeFictional, RTGRA_allSidearms, str RTGRA_kits,
		count RTGRA_blacklist, count RTGRA_restricted, count RTGRA_tabbedBase];
	private _cache = uiNamespace getVariable ["RTGRA_prepCache", createHashMap];
	if ((_cache getOrDefault ["key", ""]) isEqualTo _key) then {
		{ missionNamespace setVariable [_x, _y] } forEach (_cache get "data");
		RTGRA_poolCache = createHashMap;
		diag_log text "[RTGRA] Prepared data reused from this game session";
	} else {
		call RTGRA_fnc_buildIndex;
		call RTGRA_fnc_prepare;
		private _data = createHashMap;
		{ _data set [_x, missionNamespace getVariable _x] } forEach [
			"RTGRA_index","RTGRA_byCategory","RTGRA_prefixBuckets","RTGRA_listedOnly","RTGRA_banned","RTGRA_fictional",
			"RTGRA_groupItems","RTGRA_groupDerived","RTGRA_sidearms","RTGRA_sidearmDerived",
			"RTGRA_attachments","RTGRA_optics","RTGRA_openBase","RTGRA_openRestricted","RTGRA_openTabbed","RTGRA_tabbed"];
		uiNamespace setVariable ["RTGRA_prepCache", createHashMapFromArray [["key", _key], ["data", _data]]];
	};
	RTGRA_ready = true;

	// Default kits, switched to the campaign camo, in ACE's Default Loadouts tab (like the RTG arsenal)
	RTGRA_roleKits = createHashMap;
	{
		([_x] call RTGRA_fnc_kitFor) params ["_kit", "_key"];
		if (_kit isNotEqualTo [] && {_key == _x || {(_key select [0, count _x + 1]) == (_x + "_")}}) then {   // own kit, not a stand-in
			[format ["RTG %1 (%2)", (RTGRA_roleMap get _x) get "name", RTGRA_camoName], [_kit, _kit # 0] select (count _kit == 2)]
				call ace_arsenal_fnc_addDefaultLoadout;
		};
	} forEach RTGRA_roleOrder;

	// Keep role, quals, slot lock and kit across respawn
	player addEventHandler ["Respawn", {
		params ["_new", "_old"];
		{ _new setVariable [_x, _old getVariable _x, true] } forEach (["RTGRA_role", "RTGRA_instance", "RTGRA_quals", "RTGRA_lockRole"] select { !isNil { _old getVariable _x } });
		{ _new setVariable [_x, _old getVariable _x, _x == "RTGRA_kitRef"] } forEach (["RTGRA_pool", "RTGRA_kitRef", "RTGRA_lastSaved"] select { !isNil { _old getVariable _x } });
	}];
};

// ---------------------------------------------------- ACE arsenal hooks (only for the Role Arsenal, not the full one)
["ace_arsenal_displayOpened", {
	params ["_display"];
	if (player getVariable ["RTGRA_inArsenal", false]) then { [_display] call RTGRA_fnc_arsenalOverlay };   // role banner + weight bar
}] call CBA_fnc_addEventHandler;

["ace_arsenal_displayClosed", {
	if !(player getVariable ["RTGRA_inArsenal", false]) exitWith {};
	player setVariable ["RTGRA_inArsenal", false];
	if ([true] call RTGRA_fnc_checkLoadout) then { call RTGRA_fnc_saveKit };   // only a clean loadout is saved
}] call CBA_fnc_addEventHandler;
