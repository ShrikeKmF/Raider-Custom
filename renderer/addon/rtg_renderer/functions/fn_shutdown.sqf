/*
    RTG_fnc_shutdown: the mission is over (Ended, MPEnded, or the mission display closing: abort, kick,
    lost connection). Puts the player's object view distance back and tells the DLL to shut down:
    it unhooks and frees everything, and "init" starts it again at the next mission.
    Safe to call more than once; only the first call in a mission does anything.
*/
if (missionNamespace getVariable ["RTG_shutdownDone", false]) exitWith {};
RTG_shutdownDone = true;
RTG_active = false;
RTG_scan = nil;
["restore"] call RTG_fnc_ovd;
"rtg_renderer" callExtension ["shutdown", []];
diag_log text "[RTG renderer] shutdown sent";
