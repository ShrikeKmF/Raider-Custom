/*
    RTG_fnc_slowTick: runs about every two seconds from fn_frame, and whenever the server publishes
    RTG_renderer_forced.

    Admin fair play: a mission or server can publish
        RTG_renderer_forced = [["cutOver", false], ["quality", 1]];  publicVariable "RTG_renderer_forced";
    Every client then uses those values and cannot change them on its settings page.

    Also the safety net for package 11: if the DLL is no longer active, the object distance goes back.
*/
private _forced = missionNamespace getVariable ["RTG_renderer_forced", []];
if !(_forced isEqualTo RTG_forcedSeen) then {
    RTG_forcedSeen = +_forced;
    RTG_forcedKeys = [];
    {
        if (_x isEqualType [] && {count _x == 2} && {(_x select 0) isEqualType ""}) then {
            _x params ["_key", "_value"];
            RTG_forcedKeys pushBackUnique _key;
            [_key, _value, true] call RTG_fnc_set;
        };
    } forEach _forced;
    if (count RTG_forcedKeys > 0) then {
        systemChat format ["RTG renderer: the server sets %1.", RTG_forcedKeys joinString ", "];
    };
};

if (RTG_cutOver && {!isNil {profileNamespace getVariable "RTG_ovdSaved"}}) then {
    // "state" is one of the DLL's "get" keys: "on", or "off:<reason>".
    private _state = ["get", ["state"]] call RTG_fnc_ext;
    if (_state select [0, 3] == "off") then {["restore"] call RTG_fnc_ovd};
};
