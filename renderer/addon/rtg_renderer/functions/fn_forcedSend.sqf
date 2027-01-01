/*
    RTG_fnc_forcedSend: sends the server's forced settings (RTG_forcedPairs, set by fn_forced.sqf) to
    the DLL with "force". Also called at every mission start with whatever is there, an empty list
    included, so values forced by the last server never carry over to the next one.

    What the DLL accepted is read back from it, never assumed:
    - fx keys: ["get", ["fx.<name>.forced"]] is the forced level, -1 when not forced. A forced "preset"
      shows up there too, as its level for every fx key. A forced fx level is a ceiling: the player may
      still go lower, so these keys are not in RTG_forcedKeys (which blocks changes altogether).
    - the other keys (enabled, newImage, cutOver, quality) have no such question: one counts as forced
      when its value in effect is the value the server sent. They go in RTG_forcedKeys.
*/
if (missionNamespace getVariable ["RTG_shutdownDone", false]) exitWith {};   // the DLL is stopped until the next init
private _pairs = missionNamespace getVariable ["RTG_forcedPairs", []];
"rtg_renderer" callExtension ["force", _pairs];
private _isFx = {_this == "preset" || {_this select [0, 3] == "fx."}};
RTG_forcedKeys = (_pairs select {!((_x select 0) call _isFx) && {(["get", [_x select 0]] call RTG_fnc_ext) == (_x select 1)}}) apply {_x select 0};
private _forcedFx = [];
{
    private _key = "fx." + ((_x splitString ":") select 0);
    private _level = ["get", [_key + ".forced"]] call RTG_fnc_ext;
    if (parseNumber _level >= 0 && {_level != ""} && {_level select [0, 6] != "error:"}) then {_forcedFx pushBack _key};
} forEach ((["get", ["fxKeys"]] call RTG_fnc_ext) splitString ",");
// "preset" is accepted when it forced the fx keys, so it is not reported as refused then.
private _refused = (_pairs apply {_x select 0}) - RTG_forcedKeys - _forcedFx - ([[], ["preset"]] select (count _forcedFx > 0));
if (count _refused > 0) then {
    diag_log text format ["[RTG renderer] forced settings the DLL did not accept: %1", _refused joinString ", "];
};
if (count RTG_forcedKeys + count _forcedFx > 0) then {
    systemChat format ["RTG renderer: the server sets %1.", (RTG_forcedKeys + _forcedFx) joinString ", "];
};
// An open settings page shows the change at once.
private _page = findDisplay 86700;
if (!isNull _page) then {[_page] call (_page getVariable ["RTG_refresh", {}])};
