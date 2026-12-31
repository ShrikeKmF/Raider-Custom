/*
	RTGRA_fnc_glob
	["mcc_m4a1_556_aero_105_fde", "mcc_m4a1_556_*"] -> true
	Both arguments lowercase. "*" matches any run of characters; no other wildcards.
*/
params ["_s", "_p"];
if (_p find "*" < 0) exitWith { _s == _p };

private _parts = _p splitString "*";
if (_parts isEqualTo []) exitWith { true };

private _anchorStart = (_p select [0, 1]) != "*";
private _anchorEnd = (_p select [count _p - 1]) != "*";
private _pos = 0;
private _ok = true;
{
	private _i = (_s select [_pos]) find _x;
	if (_i < 0 || {_forEachIndex == 0 && {_anchorStart} && {_i != 0}}) exitWith { _ok = false };
	_pos = _pos + _i + count _x;
} forEach _parts;

if (_ok && _anchorEnd) then {
	private _last = _parts select -1;
	_ok = (_s select [count _s - count _last]) == _last;
};
_ok
