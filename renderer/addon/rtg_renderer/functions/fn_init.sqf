/*
    RTG_fnc_init (postInit, clients with an interface only).
    Starts the DLL for this mission. If the DLL says "off:<reason>" (BattlEye running, unknown game
    version, hooks failed, switched off, ...) one chat line says so and nothing else runs; only the
    settings page stays reachable.
    Nothing is started from the main menu: its background scene is a world without a mission display
    (display 46), and this function waits for that display before it calls the DLL at all.
    BattlEye: the DLL refuses to do anything when BattlEye's client module is loaded, and BattlEye
    itself blocks unknown DLLs. There is no bypass; SQF only reports which of the two happened.
*/
if (!hasInterface) exitWith {};
if (!canSuspend) exitWith {_this spawn RTG_fnc_init};
// In the main menu's background world this never comes true and the script ends with that world.
waitUntil {!isNull findDisplay 46};

RTG_active = false;
RTG_trialRunning = false;
RTG_shutdownDone = false;
RTG_mapEncrypted = false;
RTG_forcedKeys = [];
RTG_fullLevel = false;
// Arma's config latitude is negative in the northern hemisphere. Read once: config lookups are slow.
RTG_latitude = -(getNumber (configFile >> "CfgWorlds" >> worldName >> "latitude"));
RTG_fovY = 1.2;
RTG_sunDir = [0, 0, 1];
RTG_scan = nil;
RTG_objState = createHashMap;
// One array reused for every "frame" call: 19 values, see fn_frame.sqf.
RTG_frameArgs = [];
RTG_frameArgs resize 19;
// Model paths already put to the DLL's encrypted-content check ("mapCheck") in this mission.
RTG_modelSeen = createHashMap;
// Steam app ids of Creator DLC that ships encrypted (EBO), for getAssetDLCInfo. The list of model path
// prefixes lives in the DLL only (assets/blocklist.cpp and ebo_blocklist.txt), asked through "mapCheck".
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
// Settings forced by the server (fn_forced.sqf). Sent at every start, an empty list included and also
// when the renderer is off, so this server's values always replace the last server's.
call RTG_fnc_forcedSend;
// The settings page is reachable whenever the DLL answered at all, also when it is off: a player who
// switched the renderer off there must be able to switch it on again.
// Interface hooks need the mission display, which may not exist yet at postInit.
[] spawn {
    waitUntil {!isNull findDisplay 46};
    private _display = findDisplay 46;
    // Leaving the mission by any road (abort, kick, lost connection) closes this display.
    _display displayAddEventHandler ["Unload", {call RTG_fnc_shutdown}];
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
};

if (_answer select [0, 4] == "off:") exitWith {
    systemChat format ["RTG renderer is off: %1", _answer select [4]];
    diag_log text format ["[RTG renderer] %1", _answer];
};
if (_answer != "ok") exitWith {
    systemChat format ["RTG renderer is off: unexpected answer '%1'.", _answer];
};
RTG_active = true;

// The mod stays off on maps built from encrypted content. Objects are sampled across the map once. Each
// model met for the first time is checked twice: its path by the DLL ("mapCheck": "ok" or
// "encrypted:<path>"), and the object's DLC by getAssetDLCInfo against the app ids above. The map walk
// checks every model it meets in the same two ways. Either hit switches the renderer off.
private _step = worldSize / 9;
private _models = [];
private _verdict = "ok";
for "_ix" from 1 to 8 do {
    for "_iy" from 1 to 8 do {
        {
            private _model = (getModelInfo _x) select 1;
            if (_model != "" && {!(_model in RTG_modelSeen)}) then {
                RTG_modelSeen set [_model, true];
                _models pushBack _model;
                // [isDlc, isOwned, isInstalled, isAvailable, appId, dlcName]; the app id is compared as text.
                private _appId = (getAssetDLCInfo _x) select 4;
                if (_appId isEqualType 0) then {_appId = _appId toFixed 0};
                if (_appId in RTG_eboAppIds) then {_verdict = "encrypted:" + _model};
            };
        } forEach ((nearestTerrainObjects [[_ix * _step, _iy * _step], [], 150, false, true]) select [0, 40]);
    };
};
for "_i" from 0 to (count _models - 1) step 60 do {
    if (_verdict == "ok") then {_verdict = ["mapCheck", _models select [_i, 60]] call RTG_fnc_ext};
};
if (_verdict != "ok") exitWith {
    RTG_mapEncrypted = true;
    RTG_active = false;
    ["mapOff", [_verdict]] call RTG_fnc_ext;
    systemChat "RTG renderer is off until you restart the game: this map uses encrypted DLC content, which is never captured.";
    diag_log text format ["[RTG renderer] map check answered '%1'; staying off", _verdict];
};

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

// However the mission ends, the player's own object distance comes back and the DLL shuts down
// (unhooks, frees everything). The next mission's init starts it again.
addMissionEventHandler ["Ended", {call RTG_fnc_shutdown}];
addMissionEventHandler ["MPEnded", {call RTG_fnc_shutdown}];

// The map database and its upkeep are only of use once the renderer can draw ("full" level). At probe
// level nothing reads them, so neither the map walk nor the rescan runs and the probe measures Arma,
// not this script. Anything but a clear "full" counts as probe.
RTG_fullLevel = (["get", ["level"]] call RTG_fnc_ext) == "full";
if (RTG_fullLevel) then {
    call RTG_fnc_events;
    [] call RTG_fnc_mapScan;
} else {
    diag_log text "[RTG renderer] probe level: no map scan, no rescan, no capture trial";
};
