/*
    RTG_fnc_ovd: package 11, Arma's object view distance.

    While cut-over is really in effect the new renderer draws the far world from its own map database,
    so Arma is told to draw objects only out to a short distance. "Really in effect" is the DLL's answer
    to "get" ["cutOverActive"]: "1" only while the renderer is running, handles the current view and
    Arma's own draws are being skipped. The setting being switched on is not enough.

    The player's own value is saved in the profile BEFORE it is lowered, and put back:
      - as soon as cutOverActive reads "0" (checked about once a second: fn_slowTick.sqf),
      - when the DLL reports a fallback (ExtensionCallback in fn_init.sqf),
      - when the mission ends or its display closes (fn_shutdown.sqf),
      - at the next start, if the saved value is still there (the game crashed or was killed).
    Objects are never hidden with hideObject: that would also remove their collision.

    ["init"]     restore a value left behind by a session that did not end cleanly
    ["apply"]    if cut-over is in effect: save the player's value (once), then lower the distance
    ["restore"]  put the saved value back and forget it
*/
params [["_mode", "restore"]];

if (_mode == "apply") exitWith {
    if (!RTG_active) exitWith {};
    if ((["get", ["cutOverActive"]] call RTG_fnc_ext) != "1") exitWith {};
    if (isNil {profileNamespace getVariable "RTG_ovdSaved"}) then {
        // [object distance, shadow distance]. Written to disk now, so a crash cannot lose it.
        profileNamespace setVariable ["RTG_ovdSaved", getObjectViewDistance];
        saveProfileNamespace;
    };
    private _wanted = parseNumber (["get", ["objectViewDistance"]] call RTG_fnc_ext);
    if (_wanted < 200) then {_wanted = 800};
    private _saved = profileNamespace getVariable "RTG_ovdSaved";
    // Never raise it above what the player had, and leave the shadow distance alone.
    private _target = _wanted min (_saved select 0);
    if (abs ((getObjectViewDistance select 0) - _target) > 1) then {
        setObjectViewDistance [_target, _saved select 1];
        diag_log text format ["[RTG renderer] object distance %1 -> %2 (saved for restore)", _saved select 0, _target];
    };
};

// "init" and "restore" do the same thing: if a saved value exists, it goes back.
private _saved = profileNamespace getVariable "RTG_ovdSaved";
if (isNil "_saved") exitWith {};
if (_saved isEqualType [] && {count _saved == 2}) then {
    setObjectViewDistance _saved;
    diag_log text format ["[RTG renderer] object distance restored to %1%2", _saved select 0, ["", " (left over from a session that did not end cleanly)"] select (_mode == "init")];
    if (_mode == "init") then {systemChat format ["RTG renderer: your object view distance was restored to %1 m.", round (_saved select 0)]};
};
profileNamespace setVariable ["RTG_ovdSaved", nil];
saveProfileNamespace;
