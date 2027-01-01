/*
    RTG_fnc_status: shows the DLL's status JSON as a hint, for testers. Also copies it to the RPT.
    Returns the JSON string.
*/
private _json = ["status"] call RTG_fnc_ext;
if (_json == "") then {_json = "rtg_renderer_x64.dll did not answer (not loaded, or blocked by BattlEye)."};
diag_log text format ["[RTG renderer] status: %1", _json];
hintSilent _json;
_json
