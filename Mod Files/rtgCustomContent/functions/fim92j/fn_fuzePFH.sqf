/*
	rtgsst_fnc_fuzePFH
	FIM-92J target detection device, run every frame for one missile.

	Like the real J, the missile tries for a direct hit first: if the closest point of approach (CPA) to an air
	target falls inside the target's hull, the engine impact fuze is left to do the work. If the CPA misses the
	hull but passes within rtgsst_fuze_range of it, the warhead bursts at the CPA instead, with the fragments aimed
	at that target. A missile that passes through a target without the engine registering a hit also bursts.

	CPA is solved per target from relative position and velocity, so fast closures (about 1000 m/s head-on)
	cannot skip past the burst point between frames.
*/
params ["_args", "_handle"];
_args params ["_proj", "_shooterVeh", "_launchPos", "_range", "_armDistance", "_hullCoef"];

if (!alive _proj) exitWith { [_handle] call CBA_fnc_removePerFrameHandler; };

private _pos = getPosASL _proj;
if (_pos distance _launchPos < _armDistance) exitWith {};

private _vel = velocity _proj;
private _dt = (diag_deltaTime max 0.005) min 0.1;   // look one frame ahead
private _search = _range + 40 + (vectorMagnitude _vel) * _dt * 2;

private _burst = [];
{
	if (_burst isEqualTo [] && {alive _x} && {_x != _shooterVeh}) then {
		private _tPos = _x modelToWorldVisualWorld (getCenterOfMass _x);
		private _r = _tPos vectorDiff _pos;                    // target relative to missile
		private _vRel = (velocity _x) vectorDiff _vel;         // target velocity relative to missile
		private _v2 = _vRel vectorDotProduct _vRel;
		private _tCpa = if (_v2 > 0.01) then { -((_r vectorDotProduct _vRel) / _v2) } else { 0 };

		if (_tCpa <= _dt) then {
			private _tc = _tCpa max 0;
			private _miss = vectorMagnitude (_r vectorAdd (_vRel vectorMultiply _tc));
			private _hull = ((boundingBoxReal _x) select 2) * _hullCoef;
			private _directHitComing = _tCpa > 0 && {_miss < _hull};
			if (!_directHitComing && {_miss <= _hull + _range}) then {
				_burst = [_x, _tc];
			};
		};
	};
} forEach (_proj nearEntities [["Air"], _search]);

if (_burst isEqualTo []) exitWith {};

_burst params ["_target", "_tc"];
[_handle] call CBA_fnc_removePerFrameHandler;
_proj setPosASL (_pos vectorAdd (_vel vectorMultiply _tc));
_proj setMissileTarget _target;   // aims the fragment cone (SubmunitionTargetDirection) at the target
triggerAmmo _proj;
