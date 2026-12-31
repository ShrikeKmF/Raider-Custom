/*
    RTG_fnc_set: change one DLL setting. Booleans go as "1"/"0", numbers as text.
    A setting the server has forced (RTG_renderer_forced) cannot be changed from the client:
    only the forced value itself is let through (third argument true, used by fn_slowTick).
    Returns true when the value was sent.
*/
params ["_key", "_value", ["_fromServer", false]];
if (!_fromServer && {_key in RTG_forcedKeys}) exitWith {false};
private _text = if (_value isEqualType true) then {["0", "1"] select _value} else {
    if (_value isEqualType 0) then {_value toFixed 0} else {str _value}
};
"rtg_renderer" callExtension ["set", [_key, _text]];
// Cut-over lowers Arma's object distance; the player's own value is saved first and put back on the way out.
if (_key == "cutOver") then {
    RTG_cutOver = _text == "1";
    [["restore", "apply"] select RTG_cutOver] call RTG_fnc_ovd;
};
true
