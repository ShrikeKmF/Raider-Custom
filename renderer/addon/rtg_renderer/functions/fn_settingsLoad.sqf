/*
    RTG_fnc_settingsLoad: onLoad of RTG_RscSettings. Builds the page and wires each control to "set".

    Rows: renderer on/off, show the new image (F11 in game switches it), probe only, cut-over, quality,
    then the video menu (stage 3.1): the Low/Medium/High preset and one selector per fx key from
    the DLL's list (["get", ["fxKeys"]], labelled by RTG_fnc_fxKeys), then the state line and the buttons (status, capture trial, build map cache, close).

    Every control with a setting is kept in a list with its key, and one function (RTG_refresh on the
    display) reads all of them back from the DLL. It runs after the page is built, after a preset was
    chosen (a preset changes many keys), after any fx key changed (the preset may now be "Custom"), and
    when the server's forced settings change. A key in RTG_forcedKeys is greyed out and marked "set by
    the server". A forced fx key is marked the same way but only offers the levels up to the forced one
    (the DLL treats a forced fx level as a ceiling), and is greyed when that leaves nothing to choose.
    The preset row does the same from "preset.forced".
*/
params ["_display"];

private _left = 0.25;
private _top = 0.05;
private _width = 0.5;
private _row = 0.045;
private _fxRowsShown = 5;   // the fx list scrolls past this many, so the page keeps its size as keys are added

private _background = _display ctrlCreate ["RscText", -1];
_background ctrlSetPosition [_left - 0.01, _top - 0.01, _width + 0.02, _row * (15 + _fxRowsShown) + 0.02];
_background ctrlSetBackgroundColor [0, 0, 0, 0.8];
_background ctrlCommit 0;

private _title = _display ctrlCreate ["RscText", -1];
_title ctrlSetPosition [_left, _top, _width, _row];
_title ctrlSetBackgroundColor [0.15, 0.35, 0.2, 1];
_title ctrlSetText "RTG renderer";
_title ctrlCommit 0;

// [control, key, label control, label, kind, level names]: what RTG_refresh walks. Kind "box", "list",
// or "fx" (a list whose levels and forced state are asked from the DLL at every refresh).
private _rows = [];
private _line = 1;

// Check boxes: [setting key, label, tooltip]
{
    _x params ["_key", "_label", "_tip"];
    private _y = _top + _row * _line + 0.0025;
    private _box = _display ctrlCreate ["RscCheckBox", -1];
    _box ctrlSetPosition [_left, _y, 0.03, 0.04];
    _box ctrlCommit 0;
    _box setVariable ["RTG_key", _key];
    _box ctrlAddEventHandler ["CheckedChanged", {
        params ["_control", "_checked"];
        if ((ctrlParent _control) getVariable ["RTG_reading", false]) exitWith {};
        [_control getVariable "RTG_key", _checked == 1] call RTG_fnc_set;
    }];
    private _text = _display ctrlCreate ["RscText", -1];
    _text ctrlSetPosition [_left + 0.04, _y, _width - 0.04, 0.04];
    _text ctrlSetTooltip _tip;
    _text ctrlCommit 0;
    _rows pushBack [_box, _key, _text, _label, "box", []];
    _line = _line + 1;
} forEach [
    ["enabled", "Renderer on", "Off: Arma's own renderer only, as if the mod were not loaded."],
    ["newImage", "Start with the new image shown (F11 switches in game)", "What is shown when a mission starts. F11 switches between Arma's image and the new renderer's image at any time."],
    ["probeOnly", "Probe mode: measure only, change nothing", "Records draw counts, timings and shaders for testing."],
    ["cutOver", "Cut-over: Arma stops drawing what the new renderer draws", "Lowers Arma's object view distance. Your own value is saved and restored."]
];

// A list changed by the player: send it, say so when the DLL refuses, then read everything back.
private _listChanged = {
    params ["_control", "_index"];
    private _page = ctrlParent _control;
    if (_page getVariable ["RTG_reading", false]) exitWith {};
    private _key = _control getVariable "RTG_key";
    // The preset list is rebuilt at every refresh, so an entry's value says which preset it is.
    // "Custom" (-1) shows a state, it is not a value to send.
    if (_key == "preset") then {_index = _control lbValue _index};
    if (_index < 0) exitWith {};
    if (!(missionNamespace getVariable ["RTG_shutdownDone", false]) && {!(_key in RTG_forcedKeys)}) then {
        private _answer = ["set", [_key, _index toFixed 0]] call RTG_fnc_ext;
        if (_answer select [0, 6] == "error:") then {
            hint format ["RTG renderer: %1 was not changed (%2).", _key, _answer];
        };
    };
    [_page] call (_page getVariable "RTG_refresh");
};

// Lists outside the scrolling part: [setting key, label, tooltip, level names]
{
    _x params ["_key", "_label", "_tip", "_names"];
    private _y = _top + _row * _line + 0.0025;
    private _text = _display ctrlCreate ["RscText", -1];
    _text ctrlSetPosition [_left, _y, 0.28, 0.04];
    _text ctrlSetTooltip _tip;
    _text ctrlCommit 0;
    private _list = _display ctrlCreate ["RscCombo", -1];
    _list ctrlSetPosition [_left + 0.29, _y, 0.2, 0.04];
    _list ctrlCommit 0;
    {_list lbAdd _x} forEach _names;
    _list setVariable ["RTG_key", _key];
    _list ctrlAddEventHandler ["LBSelChanged", _listChanged];
    _rows pushBack [_list, _key, _text, _label, "list", _names];
    _line = _line + 1;
} forEach [
    ["quality", "Renderer quality", "Level of detail of the new renderer's image. Separate from the video settings below.", ["Low", "Medium", "High"]],
    ["preset", "Video preset", "Sets every video setting below at once. Custom: they were changed one by one.", ["Low", "Medium", "High", "Custom"]]
];

// The video settings, one row per fx key the DLL names, in a group that scrolls. Selectors with arrows,
// not drop-down lists: a drop-down inside a scrolling group is cut off at the group's edge.
private _group = _display ctrlCreate ["RscControlsGroup", -1];
_group ctrlSetPosition [_left, _top + _row * _line, _width, _row * _fxRowsShown];
_group ctrlCommit 0;
private _labels = call RTG_fnc_fxKeys;
{
    (_x splitString ":") params ["_name", ["_highest", "1"]];
    private _key = "fx." + _name;
    private _found = _labels select {(_x select 0) == _key};
    (if (count _found > 0) then {_found select 0} else {[_key, _name, "", []]}) params ["", "_label", "_tip", "_names"];
    _names = +_names;
    _highest = parseNumber _highest;
    if (count _names == 0) then {_names = ["Off"] + ([[], ["On"]] select (_highest == 1))};
    while {count _names <= _highest} do {_names pushBack format ["Level %1", count _names]};
    private _y = _row * _forEachIndex + 0.0025;
    private _text = _display ctrlCreate ["RscText", -1, _group];
    _text ctrlSetPosition [0, _y, 0.28, 0.04];
    _text ctrlSetTooltip _tip;
    _text ctrlCommit 0;
    private _list = _display ctrlCreate ["RscXListBox", -1, _group];
    _list ctrlSetPosition [0.29, _y, 0.18, 0.04];
    _list ctrlCommit 0;
    _list setVariable ["RTG_key", _key];
    _list ctrlAddEventHandler ["LBSelChanged", _listChanged];
    _rows pushBack [_list, _key, _text, _label, "fx", _names];
} forEach ((["get", ["fxKeys"]] call RTG_fnc_ext) splitString ",");
_line = _line + _fxRowsShown;

_display setVariable ["RTG_rows", _rows];
_display setVariable ["RTG_refresh", {
    params ["_page"];
    // Setting a control from script fires its changed handler: the flag tells the handlers it is not the player.
    _page setVariable ["RTG_reading", true];
    {
        _x params ["_control", "_key", "_text", "_label", "_kind", "_names"];
        private _value = ["get", [_key]] call RTG_fnc_ext;
        private _known = _value != "" && {_value select [0, 6] != "error:"};
        private _forced = _key in RTG_forcedKeys;
        private _note = "";
        private _free = !_forced;
        if (_kind == "fx") then {
            // The levels on offer are those the player can have now: up to the forced level while forced.
            private _max = round parseNumber (["get", [_key + ".max"]] call RTG_fnc_ext);
            private _forcedAt = round parseNumber (["get", [_key + ".forced"]] call RTG_fnc_ext);
            lbClear _control;
            {if (_forEachIndex <= _max) then {_control lbAdd _x}} forEach _names;
            if (_forcedAt >= 0) then {
                _note = "  (set by the server)";
                _free = _max > 0;
            };
        };
        if (_key == "preset") then {
            // As for the fx rows: a forced preset is the ceiling, so only the presets up to it are on offer.
            private _forcedAt = round parseNumber (["get", ["preset.forced"]] call RTG_fnc_ext);
            private _max = [2, _forcedAt] select (_forcedAt >= 0);
            lbClear _control;
            {
                if (_forEachIndex <= _max || {_forEachIndex == 3}) then {
                    _control lbSetValue [_control lbAdd _x, [_forEachIndex, -1] select (_forEachIndex == 3)];
                };
            } forEach _names;
            if (_forcedAt >= 0) then {
                _note = "  (set by the server)";
                _free = _max > 0;
            };
        };
        if (_forced) then {_note = "  (set by the server)"};
        if (_kind == "box") then {
            _control cbSetChecked (_value in ["1", "true"]);
        } else {
            private _index = if (_known) then {round parseNumber _value} else {-1};
            // "preset" answers the preset in effect, or -1 when the levels are no preset's: Custom, the last
            // entry. A preset above the ceiling cannot be in effect, so its entry is always there.
            if (_key == "preset" && {!(_value in ["0", "1", "2"])}) then {_index = lbSize _control - 1};
            _control lbSetCurSel _index;
        };
        _control ctrlEnable (_known && {_free});
        _text ctrlSetText (_label + _note + (["  (not in this version of the DLL)", ""] select (_known || {_kind == "box"})));
    } forEach (_page getVariable ["RTG_rows", []]);
    _page setVariable ["RTG_reading", false];
}];
[_display] call (_display getVariable "RTG_refresh");

// State and where the log is.
private _state = _display ctrlCreate ["RscStructuredText", -1];
_state ctrlSetPosition [_left, _top + _row * _line + 0.005, _width, _row * 5];
// Text from the DLL goes into structured text, where & < > are markup: they are written as entities first
// (& before the others, or their own ampersands would be escaped again).
private _plain = {((_this regexReplace ["&", "&amp;"]) regexReplace ["<", "&lt;"]) regexReplace [">", "&gt;"]};
private _stateText = ["get", ["state"]] call RTG_fnc_ext;
if (_stateText == "") then {_stateText = ["not loaded", "running"] select RTG_active};
private _logPath = ["get", ["logPath"]] call RTG_fnc_ext;
if (_logPath == "") then {_logPath = "rtg_renderer\rtg_renderer.log in your Arma 3 profile folder"};
_state ctrlSetStructuredText parseText format ["<t size='0.85'>State: %1<br/>Log: %2<br/>F11: old/new image. Ctrl+Shift+F11: this page.<br/>After switching the renderer on, restart the mission: the image can change at once, but the map scan and the per-frame data only start with a mission.</t>", _stateText call _plain, _logPath call _plain];
_state ctrlCommit 0;
_line = _line + 5;

// Buttons: [label, tooltip, code]
{
    _x params ["_label", "_tip", "_code"];
    private _button = _display ctrlCreate ["RscButtonMenu", -1];
    _button ctrlSetPosition [_left + (_forEachIndex % 2) * (_width / 2), _top + _row * (_line + floor (_forEachIndex / 2)) + 0.005, _width / 2 - 0.005, 0.04];
    _button ctrlSetText _label;
    _button ctrlSetTooltip _tip;
    _button ctrlCommit 0;
    _button ctrlAddEventHandler ["ButtonClick", _code];
} forEach [
    ["STATUS", "Show the DLL's status (also written to the RPT).", {call RTG_fnc_status}],
    ["CAPTURE MODELS", "Runs the capture trial: takes the camera for a few minutes. Space stops it.", {
        // The trial says so itself in chat at probe level; the page stays open then.
        if (RTG_fullLevel) then {(ctrlParent (_this select 0)) closeDisplay 1};
        [200] spawn RTG_fnc_assetTrial;
    }],
    ["BUILD MAP CACHE NOW", "Scans the map faster (8 ms a frame) instead of slowly in the background.", {
        if (!RTG_fullLevel) exitWith {hint "RTG renderer: probe level, the map is not scanned (nothing draws from it yet)."};
        [8, isNil "RTG_scan"] call RTG_fnc_mapScan;
        hint "RTG renderer: scanning the map. A chat line says when it is finished.";
    }],
    ["CLOSE", "", {(ctrlParent (_this select 0)) closeDisplay 1}]
];
