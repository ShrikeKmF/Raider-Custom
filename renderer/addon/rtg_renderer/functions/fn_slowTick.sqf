/*
    RTG_fnc_slowTick: runs about once a second from fn_frame.sqf.

    Package 11's safety net. The object view distance is lowered only while the DLL says cut-over is
    really in effect ("get" ["cutOverActive"] is "1"), and goes back to the player's value the moment
    it is not: fallback, the renderer switched off, F11 back to Arma's image, a view the renderer does
    not handle, or cut-over switched off.
*/
if ((["get", ["cutOverActive"]] call RTG_fnc_ext) == "1") then {
    ["apply"] call RTG_fnc_ovd;
} else {
    if (!isNil {profileNamespace getVariable "RTG_ovdSaved"}) then {["restore"] call RTG_fnc_ovd};
};
