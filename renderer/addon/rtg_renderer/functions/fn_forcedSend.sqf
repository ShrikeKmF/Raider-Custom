/*
    RTG_fnc_forcedSend: sends the server's forced settings (RTG_forcedPairs, set by fn_forced.sqf) to
    the DLL with "force". Also called at every mission start with whatever is there, an empty list
    included, so values forced by the last server never carry over to the next one.
*/
if (missionNamespace getVariable ["RTG_shutdownDone", false]) exitWith {};   // the DLL is stopped until the next init
private _pairs = missionNamespace getVariable ["RTG_forcedPairs", []];
"rtg_renderer" callExtension ["force", _pairs];
RTG_forcedKeys = _pairs apply {_x select 0};
if (count RTG_forcedKeys > 0) then {
    systemChat format ["RTG renderer: the server sets %1.", RTG_forcedKeys joinString ", "];
};
