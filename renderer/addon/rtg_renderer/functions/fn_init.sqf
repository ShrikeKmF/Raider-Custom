/*
    RTG_fnc_init (postInit, clients with an interface only).
    Starts the DLL for this mission. If the DLL says "off:<reason>" (BattlEye running, unknown game
    version, hooks failed, switched off, ...) one chat line says so and nothing else runs; only the
    settings page stays reachable.
    BattlEye: the DLL refuses to do anything when BattlEye's client module is loaded, and BattlEye
    itself blocks unknown DLLs. There is no bypass; SQF only reports which of the two happened.
*/
if (!hasInterface) exitWith {};

RTG_active = false;
RTG_trialRunning = false;
RTG_cutOver = false;
RTG_mapEncrypted = false;
RTG_forcedKeys = [];
RTG_forcedSeen = [];
RTG_fovY = 1.2;
RTG_sunDir = [0, 0, 1];
RTG_scan = nil;
RTG_objState = createHashMap;
// One array reused for every "frame" call: 19 values, see fn_frame.sqf.
RTG_frameArgs = [];
RTG_frameArgs resize 19;
// Creator DLC that ships encrypted (EBO): model path prefixes and Steam app ids.
// Same list as assets/blocklist.cpp. Not proven complete: docs/TESTING_C.md "Encrypted content".
RTG_eboPrefixes = ["vn\", "gm\", "csla_", "csla\", "us85_", "afmc_", "lxws\", "spe\", "ww2\spe_", "lxrf\", "ef\", "lxef\"];
RTG_eboAppIds = ["1227700", "1042220", "1294440", "1681170", "1175380", "2647760", "2647830"];

// A session that crashed while the object distance was lowered: put the player's value back first.
["init"] call RTG_fnc_ovd;

private _version = format ["%1.%2", ((productVersion select 2) / 100) toFixed 2, (productVersion select 3) toFixed 0];
RTG_mapVersion = call RTG_fnc_mapVersion;
// SQF cannot read the profile folder's path, so the profile name is sent and the DLL finds the folder.
private _answer = ["init", [profileName, _version, worldName, RTG_mapVersion]] call RTG_fnc_ext;

if (_answer == "") exitWith {
    systemChat "RTG renderer is off: rtg_renderer_x64.dll did not load (missing, or blocked because BattlEye is on).";
};
// The settings page is reachable whenever the DLL answered at all, also when it is off: a player who
// switched the renderer off there must be able to switch it on again.
// Interface hooks need the mission display, which may not exist yet at postInit.
[] spawn {
    waitUntil {!isNull findDisplay 46};
    private _display = findDisplay 46;
    // Leaving the mission by any road (abort, kick, lost connection) closes this display.
    _display displayAddEventHandler ["Unload", {["restore"] call RTG_fnc_ovd}];
    // Ctrl+Shift+F11 opens the settings page. Plain F11 switches old/new image and is read by the DLL.
    _display displayAddEventHandler ["KeyDown", {
        params ["", "_key", "_shift", "_ctrl"];
        if (_key == 0x57 && _shift && _ctrl) then {[] call RTG_fnc_settings; true} else {false}
    }];
    // A button on the Esc menu.
    [missionNamespace, "OnGameInterrupt", {
        params ["_pause"];
        private _button = _pause ctrlCreate ["RscButtonMenu", -1];
        _button ctrlSetPosition [safeZoneX + 0.02, safeZoneY + safeZoneH - 0.12, 0.3, 0.04];
        _button ctrlSetText "RTG RENDERER";
        _button ctrlSetTooltip "Settings for the RTG renderer (also Ctrl+Shift+F11)";
        _button ctrlCommit 0;
        _button ctrlAddEventHandler ["ButtonClick", {[ctrlParent (_this select 0)] call RTG_fnc_settings}];
    }] call BIS_fnc_addScriptedEventHandler;
    if (RTG_active && RTG_cutOver) then {["apply"] call RTG_fnc_ovd};
};

if (_answer select [0, 4] == "off:") exitWith {
    systemChat format ["RTG renderer is off: %1", _answer select [4]];
    diag_log text format ["[RTG renderer] %1", _answer];
};
if (_answer != "ok") exitWith {
    systemChat format ["RTG renderer is off: unexpected answer '%1'.", _answer];
};
RTG_active = true;

// The mod stays off on maps built from encrypted content: sample objects across the map once.
private _step = worldSize / 9;
private _encryptedHit = "";
for "_ix" from 1 to 8 do {
    for "_iy" from 1 to 8 do {
        private _objects = nearestTerrainObjects [[_ix * _step, _iy * _step], [], 150, false, true];
        private _hit = (_objects select [0, 40]) findIf {_x call RTG_fnc_isEncrypted};
        if (_hit >= 0) exitWith {_encryptedHit = (getModelInfo (_objects select _hit)) select 1};
    };
    if (_encryptedHit != "") exitWith {};
};
if (_encryptedHit != "") exitWith {
    RTG_mapEncrypted = true;
    RTG_active = false;
    ["mapOff", [_encryptedHit]] call RTG_fnc_ext;
    systemChat "RTG renderer is off until you restart the game: this map uses encrypted DLC content, which is never captured.";
    diag_log text format ["[RTG renderer] encrypted map content found (%1); staying off", _encryptedHit];
};

RTG_cutOver = (["get", ["cutOver"]] call RTG_fnc_ext) in ["1", "true"];

// Settings forced by the server or the mission (fair play): applied before anything else runs.
call RTG_fnc_slowTick;
"RTG_renderer_forced" addPublicVariableEventHandler {call RTG_fnc_slowTick};

addMissionEventHandler ["EachFrame", {call RTG_fnc_frame}];

// The DLL tells us when it changes state (for example an automatic fallback after a failed frame).
addMissionEventHandler ["ExtensionCallback", {
    params ["_name", "_function", "_data"];
    if (_name != "rtg_renderer") exitWith {};
    if (_function == "state" && {_data select [0, 3] == "off"}) then {
        ["restore"] call RTG_fnc_ovd;
        systemChat format ["RTG renderer fell back to the original renderer: %1", _data select [4]];
    };
    if (_function == "log") then {diag_log text format ["[RTG renderer] %1", _data]};
}];

// However the mission ends, the player's own object distance comes back.
addMissionEventHandler ["Ended", {["restore"] call RTG_fnc_ovd}];
addMissionEventHandler ["MPEnded", {["restore"] call RTG_fnc_ovd}];

call RTG_fnc_events;
[] call RTG_fnc_mapScan;
