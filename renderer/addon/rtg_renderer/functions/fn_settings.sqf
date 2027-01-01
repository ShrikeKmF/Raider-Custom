/*
    RTG_fnc_settings: opens the settings page (package 12).
    Reached from the button on the Esc menu, or Ctrl+Shift+F11 in the mission.
    Argument 0: parent display (default: the mission display).
*/
params [["_parent", findDisplay 46]];
if (!isNull findDisplay 86700) exitWith {};
if (isNull _parent) exitWith {};
_parent createDisplay "RTG_RscSettings";
