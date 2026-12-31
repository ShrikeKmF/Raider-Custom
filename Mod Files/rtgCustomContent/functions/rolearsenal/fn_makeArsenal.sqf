/*
	RTGRA_fnc_makeArsenal
	Adds the Role Arsenal menu to one object (local effect - call on every client).
	Eden init alternative:   this setVariable ["RTGRA_arsenal", true, true];
	Zeus / script (global):  [_box] remoteExecCall ["RTGRA_fnc_makeArsenal", 0, _box];
*/
params ["_obj"];
if (!hasInterface || isNull _obj) exitWith {};
if (isNil "RTGRA_actionTree") exitWith {
	[{ !isNil "RTGRA_actionTree" }, { _this call RTGRA_fnc_makeArsenal }, [_obj]] call CBA_fnc_waitUntilAndExecute;
};
if (_obj getVariable ["RTGRA_hasActions", false]) exitWith {};
_obj setVariable ["RTGRA_hasActions", true];
{ _x params ["_path", "_action"]; [_obj, 0, _path, _action] call ace_interact_menu_fnc_addActionToObject } forEach RTGRA_actionTree;
