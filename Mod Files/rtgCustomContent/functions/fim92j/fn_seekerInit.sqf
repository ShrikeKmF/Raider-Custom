/*
	rtgsst_fnc_seekerInit
	Client post-init (CBA XEH). Starts the seeker (lock, tone, IFF and sight dot) for launchers with rtgsst_seeker = 1.
*/
if (!hasInterface) exitWith {};

rtgsst_seeker_active = false;      // player is in the optic of a seeker launcher
rtgsst_seeker_aimTarget = objNull; // aircraft the tone is about: the lock target, or the one nearest the aim
rtgsst_seeker_status = "";         // "" if rtgsst_seeker_aimTarget can be locked, else "close" / "range" / "low"
rtgsst_seeker_target = objNull;    // target the lock is building on, or locked
rtgsst_seeker_time = 0;            // seconds of lock built
rtgsst_seeker_locked = false;
rtgsst_seeker_friend = false;      // IFF reply for rtgsst_seeker_target
rtgsst_seeker_nextIff = -1;        // when the next IFF reply is due (-1: none)
rtgsst_seeker_nextScan = 0;
rtgsst_seeker_sound = objNull;     // current tone (playSound source)
rtgsst_seeker_soundKey = "";
rtgsst_seeker_soundEnd = 0;
rtgsst_seeker_cache = createHashMap;   // weapon + magazine -> lock parameters

addMissionEventHandler ["Draw3D", { call rtgsst_fnc_seeker }];
