/*
	rtgsst_fnc_seeker
	FIM-92J seeker tone, IFF and sight dot, run every frame (Draw3D) while the player looks through the optic of a
	launcher with rtgsst_seeker = 1. The engine does the real lock; this script runs the same timer to drive the
	tone and dot, so the two can finish a moment apart.

	Lock rules (same as the engine)
	  - The aircraft nearest the aim inside the missile's lock cone (missileLockCone) is the lock target.
	  - The lock builds over weaponLockDelay and restarts if the target leaves the lock cone.
	  - After lock the target is held while it stays within rtgsst_keepCone of the aim, so the gunner can lead and
	    super-elevate. The IR sensor's view is widened to match so the engine keeps its lock too.
	  - IFF runs automatically 0.8 s after a lock starts.

	Tone (synthesized, modelled on a recording of a real Stinger: ~1200 Hz growl, ~1300 Hz lock tone), as 2 s
	crossfaded loops. The growl volume follows the IR signal (range, size, engine on/off).
	  silence                no aircraft in the lock cone
	  weak, broken growl     lock starting, or no shot (too close / out of range)
	  firmer, then steady    lock building
	  1300 Hz tone           locked (played by the engine as lockedTargetSound, so it follows the real lock)
	  crackling growl        too low (ground clutter)
	  two high beeps / one low tone   IFF friend (repeats every 2 s) / unknown

	Sight dot, centre of the screen at half opacity:
	  dim grey searching, amber building, green locked, red no shot, blue IFF friend.
*/
private _unit = player;
private _wpn = currentWeapon _unit;
private _mag = currentMagazine _unit;

rtgsst_seeker_active = alive _unit
	&& {vehicle _unit == _unit}
	&& {cameraView == "GUNNER"}
	&& {_wpn != ""}
	&& {_wpn == secondaryWeapon _unit}
	&& {_mag != ""}
	&& {getNumber (configFile >> "CfgWeapons" >> _wpn >> "rtgsst_seeker") == 1};

if (!rtgsst_seeker_active) exitWith {
	if (!isNull rtgsst_seeker_sound) then { deleteVehicle rtgsst_seeker_sound };
	rtgsst_seeker_sound = objNull;
	rtgsst_seeker_soundKey = "";
	rtgsst_seeker_aimTarget = objNull;
	rtgsst_seeker_target = objNull;
	rtgsst_seeker_time = 0;
	rtgsst_seeker_locked = false;
	rtgsst_seeker_friend = false;
	rtgsst_seeker_nextIff = -1;
};

(rtgsst_seeker_cache getOrDefaultCall [_wpn + "|" + _mag, {
	private _ammo = configFile >> "CfgAmmo" >> getText (configFile >> "CfgMagazines" >> _mag >> "ammo");
	private _ir = _ammo >> "Components" >> "SensorsManagerComponent" >> "Components" >> "IRSensorComponent";
	private _w = configFile >> "CfgWeapons" >> _wpn;
	[
		getNumber (_ammo >> "missileLockCone") max 1,
		getNumber (_ammo >> "missileLockMinDistance"),
		getNumber (_ammo >> "missileLockMaxDistance") max 100,
		getNumber (_ir >> "minTrackableATL"),
		getNumber (_w >> "weaponLockDelay") max 0.1,
		[getNumber (_w >> "rtgsst_keepCone"), 20] select (getNumber (_w >> "rtgsst_keepCone") <= 0)
	]
}, true]) params ["_cone", "_minDist", "_maxDist", "_minATL", "_delay", "_keepCone"];

private _eye = eyePos _unit;
private _now = diag_tickTime;

// ten times a second: keep the locked target if it is still within the lead window, else find the aircraft
// nearest the aim line in the lock cone
if (_now >= rtgsst_seeker_nextScan) then {
	rtgsst_seeker_nextScan = _now + 0.1;
	private _dir = _unit weaponDirection _wpn;
	private _angTo = { acos ((((aimPos _this) vectorDiff _eye) vectorCos _dir) min 1) };
	private _seen = { ([_unit, "VIEW", _this] checkVisibility [_eye, aimPos _this]) > 0 };

	private _keep = rtgsst_seeker_locked
		&& {alive rtgsst_seeker_target}
		&& {(rtgsst_seeker_target call _angTo) <= _keepCone}
		&& {rtgsst_seeker_target call _seen};

	if (_keep) then {
		rtgsst_seeker_aimTarget = rtgsst_seeker_target;
		rtgsst_seeker_status = "";
	} else {
		rtgsst_seeker_locked = false;
		private _best = objNull;
		private _bestAng = _cone;
		{
			if (alive _x) then {
				private _a = _x call _angTo;
				if (_a < _bestAng && {_x call _seen}) then {
					_best = _x;
					_bestAng = _a;
				};
			};
		} forEach (_unit nearEntities [["Air"], (_maxDist * 1.5) max 2000]);

		private _status = "";
		if (!isNull _best) then {
			private _d = _eye vectorDistance (aimPos _best);
			_status = switch (true) do {
				case (_d < _minDist): { "close" };
				case (_d > _maxDist): { "range" };
				case (((getPosATL _best) select 2) < _minATL): { "low" };
				default { "" };
			};
		};
		rtgsst_seeker_aimTarget = _best;
		rtgsst_seeker_status = _status;

		private _lockable = [objNull, _best] select (_status == "");
		if !(_lockable isEqualTo rtgsst_seeker_target) then {
			rtgsst_seeker_target = _lockable;
			rtgsst_seeker_time = 0;
			rtgsst_seeker_friend = false;
			// IFF is part of the lock: each new target is interrogated automatically
			rtgsst_seeker_nextIff = [-1, _now + 0.8] select (!isNull _lockable);
		};
	};
};

// lock timer
if (alive rtgsst_seeker_target) then {
	rtgsst_seeker_time = rtgsst_seeker_time + diag_deltaTime;
	if (rtgsst_seeker_time >= _delay) then { rtgsst_seeker_locked = true };
} else {
	rtgsst_seeker_target = objNull;
	rtgsst_seeker_time = 0;
	rtgsst_seeker_locked = false;
	rtgsst_seeker_nextIff = -1;
};

// IFF reply: friend repeats every 2 s while on that target, unknown plays once; it never blocks the lock
if (rtgsst_seeker_nextIff >= 0 && {_now >= rtgsst_seeker_nextIff}) then {
	rtgsst_seeker_friend = [rtgsst_seeker_target] call rtgsst_fnc_iff;
	playSound (["rtgsst_iff_unknown", "rtgsst_iff_friend"] select rtgsst_seeker_friend);
	rtgsst_seeker_nextIff = [-1, _now + 2] select rtgsst_seeker_friend;
};

// sight dot: centre of the screen, half transparent
private _dotColor = switch (true) do {
	case (rtgsst_seeker_friend && {!isNull rtgsst_seeker_target}): { [0.2, 0.55, 1, 0.5] };
	case (rtgsst_seeker_locked): { [0.2, 1, 0.2, 0.5] };
	case (!isNull rtgsst_seeker_target): { [1, 0.7, 0, 0.5] };
	case (!isNull rtgsst_seeker_aimTarget): { [1, 0.15, 0.1, 0.5] };
	default { [0.6, 0.6, 0.6, 0.5] };
};
drawIcon3D ["\A3\ui_f\data\map\markers\military\dot_ca.paa", _dotColor, positionCameraToWorld [0, 0, 1], 0.6, 0.6, 0];

// tone: pick the clip, then crossfade 2 s loops of it. Once locked the engine plays the lock tone.
private _clip = switch (true) do {
	case (rtgsst_seeker_locked): { "" };
	case (!isNull rtgsst_seeker_target): {
		["growl_weak", "growl_mid", "growl_steady"] select (floor (3 * rtgsst_seeker_time / _delay) min 2)
	};
	case (!isNull rtgsst_seeker_aimTarget): { ["growl_weak", "growl_clutter"] select (rtgsst_seeker_status == "low") };
	default { "" };
};

private _level = 3;
if (_clip != "") then {
	private _tgt = rtgsst_seeker_aimTarget;
	private _sig = linearConversion [_maxDist * 1.25, 300, _eye vectorDistance (aimPos _tgt), 0.05, 1, true];
	_sig = _sig * linearConversion [1, 8, (boundingBoxReal _tgt) select 2, 0.5, 1, true];
	if (!isEngineOn _tgt) then { _sig = _sig * 0.4 };
	_level = 1 + (floor (_sig * 5) min 4);
};
private _key = if (_clip == "") then { "" } else { format ["rtgsst_%1_%2", _clip, _level] };

if (_key != rtgsst_seeker_soundKey) then {
	if (!isNull rtgsst_seeker_sound) then { deleteVehicle rtgsst_seeker_sound };
	rtgsst_seeker_sound = objNull;
	rtgsst_seeker_soundKey = _key;
	if (_key != "") then {
		rtgsst_seeker_sound = playSound _key;
		rtgsst_seeker_soundEnd = _now + 2;
	};
} else {
	// next loop starts 30 ms before this one ends; both have 30 ms fades, so they crossfade
	if (_key != "" && {_now >= rtgsst_seeker_soundEnd - 0.03}) then {
		rtgsst_seeker_sound = playSound _key;
		rtgsst_seeker_soundEnd = rtgsst_seeker_soundEnd + 2;
		if (rtgsst_seeker_soundEnd < _now) then { rtgsst_seeker_soundEnd = _now + 2 };
	};
};
