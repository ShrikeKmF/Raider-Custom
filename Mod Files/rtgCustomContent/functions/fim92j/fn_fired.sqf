/*
	rtgsst_fnc_fired
	FiredBIS handler (CBA XEH on CAManBase). Starts the FIM-92J target detection device (TDD) on missiles whose
	ammo has rtgsst_fuze_enabled = 1. Runs only where the projectile is local, so one machine fuzes each missile.
*/
params ["_unit", "_weapon", "", "", "_ammo", "", "_projectile"];

if (isNull _projectile || {!local _projectile}) exitWith {};

// Lead window fallback: the engine does the lock, but if the player led the target and the engine dropped it
// while the seeker still holds it (rtgsst_fnc_seeker), give the missile that target.
if (_unit == player && {getNumber (configFile >> "CfgWeapons" >> _weapon >> "rtgsst_seeker") == 1}) then {
	private _locked = !isNil "rtgsst_seeker_locked" && {rtgsst_seeker_locked} && {alive rtgsst_seeker_target};
	if (_locked && {isNull (missileTarget _projectile)}) then {
		_projectile setMissileTarget rtgsst_seeker_target;
	};
	diag_log text format [
		"[SST] fired %1: seeker active %2, locked %3, target %4, lock built %5 s, missileTarget %6",
		_ammo, rtgsst_seeker_active, _locked, typeOf rtgsst_seeker_target, rtgsst_seeker_time toFixed 1, missileTarget _projectile
	];
};

private _cfg = configFile >> "CfgAmmo" >> _ammo;
if (getNumber (_cfg >> "rtgsst_fuze_enabled") != 1) exitWith {};

[
	rtgsst_fnc_fuzePFH,
	0,
	[
		_projectile,
		vehicle _unit,
		getPosASL _projectile,
		getNumber (_cfg >> "rtgsst_fuze_range"),        // TDD reach beyond the target's hull (m)
		getNumber (_cfg >> "rtgsst_fuze_armDistance"),  // no fuzing closer than this to the launch point (m)
		getNumber (_cfg >> "rtgsst_fuze_hullCoef")      // share of the bounding radius counted as hull
	]
] call CBA_fnc_addPerFrameHandler;
