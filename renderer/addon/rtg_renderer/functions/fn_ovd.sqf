/*
    RTG_fnc_ovd: package 11, Arma's object view distance.

    With cut-over on, the new renderer draws the far world from its own map database, so Arma is told
    to draw objects only out to a short distance. The player's own setting is saved in the profile
    BEFORE it is lowered, and put back:
      - when the mission ends (Ended, MPEnded, and the mission display closing: fn_init.sqf),
      - when the DLL falls back or is switched off (ExtensionCallback and fn_slowTick.sqf),
      - when cut-over is switched off on the settings page,
      - at the next start, if the saved value is still there (the game crashed or was killed).
    Objects are never hidden with hideObject: that would also remove their collision.

    ["init"]     restore a value left behind by a crashed session
    ["apply"]    save the player's value (once), then lower the distance to the DLL's "objectViewDistance"
    ["restore"]  put the saved value back and forget it
*/
params [["_mode", "restore"]];

if (_mode == "apply") exitWith {
    if (!RTG_active || {!RTG_cutOver}) exitWith {};
    if (isNil {profileNamespace getVariable "RTG_ovdSaved"}) then {
        // [object distance, shadow distance]. Written to disk now, so a crash cannot lose it.
        profileNamespace setVariable ["RTG_ovdSaved", getObjectViewDistance];
        saveProfileNamespace;
    };
    private _wanted = parseNumber (["get", ["objectViewDistance"]] call RTG_fnc_ext);
    if (_wanted < 200) then {_wanted = 800};
    private _saved = profileNamespace getVariable "RTG_ovdSaved";
    // Never raise it above what the player had, and leave the shadow distance alone.
    setObjectViewDistance [_wanted min (_saved select 0), _saved select 1];
    diag_log text format ["[RTG renderer] object distance %1 -> %2 (saved for restore)", _saved select 0, _wanted min (_saved select 0)];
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
