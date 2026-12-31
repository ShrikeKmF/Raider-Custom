/*
	rtgsst_fnc_iff
	IFF reply for one aircraft, called by rtgsst_fnc_seeker as part of the lock. Returns true for "friend": a crewed
	aircraft on a side friendly to the player that is not civilian. Anything else is "unknown"; like the real
	IFF it never answers "hostile".
*/
params ["_tgt"];
private _cmdr = effectiveCommander _tgt;
alive _tgt
	&& {alive _cmdr}
	&& {side group _cmdr != civilian}
	&& {[side group player, side group _cmdr] call BIS_fnc_sideIsFriendly}
