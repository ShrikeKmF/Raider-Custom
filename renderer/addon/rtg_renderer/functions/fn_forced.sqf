/*
    RTG_fnc_forced: settings forced by the server (admin fair play). Only the server can send them:

        // on the server; true = also for players who join later
        [[["cutOver", false], ["quality", 1]]] remoteExec ["RTG_fnc_forced", 0, true];
        [[["preset", 0], ["fx.smaa", 1]]] remoteExec ["RTG_fnc_forced", 0, true];   // video preset, or one fx key to a level
        [[]] remoteExec ["RTG_fnc_forced", 0, true];      // lift them again

    Accepted only when the call was remote-executed by the server (owner 2), or made directly on the
    machine that is the server (single player, host). Anything else is dropped and logged: a call from
    another client, a local call on a client, and a call a client remote-executes onto the host.
    Which keys and values may be forced is the DLL's decision alone ("force" ignores and logs the
    rest; addon/README.md has the table). That covers every fx.* key and "preset" (RTG_fnc_fxKeys):
    nothing here lists keys, so a new fx key can be forced as soon as the DLL accepts it. The DLL keeps forced values in memory for this session only;
    they are never written to the player's settings file.
*/
params [["_pairs", [], [[]]]];
if !((isServer && {!isRemoteExecuted}) || {isRemoteExecuted && {remoteExecutedOwner == 2}}) exitWith {
    diag_log text format ["[RTG renderer] forced settings ignored: not from the server (owner %1)", remoteExecutedOwner];
};
private _clean = [];
{
    // Only the shape is checked here: [key, value]. The DLL holds the list of keys that may be forced.
    if (_x isEqualType [] && {count _x == 2} && {(_x select 0) isEqualType ""}) then {
        _x params ["_key", "_value"];
        private _text = if (_value isEqualType true) then {["0", "1"] select _value} else {
            if (_value isEqualType 0) then {_value toFixed 0} else {
                // Text goes as it is: str would put quotes round it.
                if (_value isEqualType "") then {_value} else {str _value}
            }
        };
        _clean pushBack [_key, _text];
    };
} forEach _pairs;
// Kept for fn_init.sqf: a late joiner can get this call before the DLL has been started.
RTG_forcedPairs = _clean;
if (missionNamespace getVariable ["RTG_active", false]) then {call RTG_fnc_forcedSend};
