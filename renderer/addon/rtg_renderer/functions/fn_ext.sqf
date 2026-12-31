/*
    RTG_fnc_ext: one call to the DLL. Returns the result string ("" when the DLL is not loaded).
    ["status"] call RTG_fnc_ext;   ["set", ["quality", "2"]] call RTG_fnc_ext;
*/
params ["_command", ["_args", []]];
("rtg_renderer" callExtension [_command, _args]) select 0
