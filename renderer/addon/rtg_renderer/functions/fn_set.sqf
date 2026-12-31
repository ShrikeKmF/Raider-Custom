/*
    RTG_fnc_set: change one DLL setting from the settings page. Booleans go as "1"/"0", numbers as text.
    A setting the server has forced (fn_forced.sqf) cannot be changed here; the DLL refuses it as well.
    Returns true when the value was sent.

    Switching cut-over on does not lower the object view distance by itself: fn_slowTick.sqf does that
    once the DLL reports cut-over as really in effect, and undoes it when it no longer is.
*/
params ["_key", "_value"];
// After fn_shutdown.sqf the DLL stays stopped until the next mission's init: nothing is sent to it.
if (missionNamespace getVariable ["RTG_shutdownDone", false]) exitWith {false};
if (_key in RTG_forcedKeys) exitWith {false};
private _text = if (_value isEqualType true) then {["0", "1"] select _value} else {
    if (_value isEqualType 0) then {_value toFixed 0} else {str _value}
};
"rtg_renderer" callExtension ["set", [_key, _text]];
true
