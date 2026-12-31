/*
    RTG_fnc_settingsLoad: onLoad of RTG_RscSettings. Builds the page and wires each control to "set".

    Rows: renderer on/off, show the new image (F11 in game switches it), quality, probe only,
    cut-over, then the state line and the buttons (status, capture trial, build map cache, close).
    A setting forced by the server (fn_forced.sqf) is shown but greyed out.
*/
params ["_display"];

private _left = 0.25;
private _top = 0.2;
private _width = 0.5;
private _row = 0.05;

private _background = _display ctrlCreate ["RscText", -1];
_background ctrlSetPosition [_left - 0.01, _top - 0.01, _width + 0.02, _row * 13 + 0.02];
_background ctrlSetBackgroundColor [0, 0, 0, 0.8];
_background ctrlCommit 0;

private _title = _display ctrlCreate ["RscText", -1];
_title ctrlSetPosition [_left, _top, _width, _row];
_title ctrlSetBackgroundColor [0.15, 0.35, 0.2, 1];
_title ctrlSetText "RTG renderer";
_title ctrlCommit 0;

private _isOn = {(["get", [_this]] call RTG_fnc_ext) in ["1", "true"]};
private _line = 1;

// Check boxes: [setting key, label, tooltip]
{
    _x params ["_key", "_label", "_tip"];
    private _y = _top + _row * _line + 0.005;
    private _box = _display ctrlCreate ["RscCheckBox", -1];
    _box ctrlSetPosition [_left, _y, 0.03, 0.04];
    _box ctrlCommit 0;
    _box cbSetChecked (_key call _isOn);
    _box setVariable ["RTG_key", _key];
    _box ctrlAddEventHandler ["CheckedChanged", {
        params ["_control", "_checked"];
        [_control getVariable "RTG_key", _checked == 1] call RTG_fnc_set;
    }];
    private _text = _display ctrlCreate ["RscText", -1];
    _text ctrlSetPosition [_left + 0.04, _y, _width - 0.04, 0.04];
    _text ctrlSetText _label;
    _text ctrlSetTooltip _tip;
    _text ctrlCommit 0;
    if (_key in RTG_forcedKeys) then {
        _box ctrlEnable false;
        _text ctrlSetText (_label + "  (set by the server)");
    };
    _line = _line + 1;
} forEach [
    ["enabled", "Renderer on", "Off: Arma's own renderer only, as if the mod were not loaded."],
    ["newImage", "Start with the new image shown (F11 switches in game)", "What is shown when a mission starts. F11 switches between Arma's image and the new renderer's image at any time."],
    ["probeOnly", "Probe mode: measure only, change nothing", "Records draw counts, timings and shaders for testing."],
    ["cutOver", "Cut-over: Arma stops drawing what the new renderer draws", "Lowers Arma's object view distance. Your own value is saved and restored."]
];

// Quality.
private _qualityLabel = _display ctrlCreate ["RscText", -1];
_qualityLabel ctrlSetPosition [_left, _top + _row * _line + 0.005, 0.15, 0.04];
_qualityLabel ctrlSetText "Quality";
_qualityLabel ctrlCommit 0;
private _quality = _display ctrlCreate ["RscCombo", -1];
_quality ctrlSetPosition [_left + 0.16, _top + _row * _line + 0.005, 0.2, 0.04];
_quality ctrlCommit 0;
{_quality lbAdd _x} forEach ["Low", "Medium", "High"];
_quality lbSetCurSel ((0 max (parseNumber (["get", ["quality"]] call RTG_fnc_ext))) min 2);
_quality ctrlAddEventHandler ["LBSelChanged", {
    params ["", "_index"];
    ["quality", _index] call RTG_fnc_set;
}];
if ("quality" in RTG_forcedKeys) then {_quality ctrlEnable false};
_line = _line + 1;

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
