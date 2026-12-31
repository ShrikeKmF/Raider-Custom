/*
	RTGRA_fnc_roleCheck  (shared by the role screen and the server, so both agree)
	[roleId, quals, cap, taken, lockRole] -> [ok, reason]
	cap: max holders in this pool (-1 unlimited, 0 = not available in this element)
*/
params ["_roleId", "_quals", "_cap", "_taken", ["_lock", ""]];
private _role = RTGRA_roleMap getOrDefault [_roleId, createHashMap];

if (count _role == 0) exitWith { [false, "Unknown role"] };
if (_lock != "" && {_lock != _roleId}) exitWith {
	[false, format ["This slot is locked to %1", (RTGRA_roleMap getOrDefault [_lock, createHashMap]) getOrDefault ["name", _lock]]]
};
if (_cap == 0) exitWith { [false, "Not part of this element"] };
if (_cap > 0 && {_taken >= _cap}) exitWith { [false, format ["Full (%1/%2)", _taken, _cap]] };

private _missing = (_role get "requires") select { !(_x in _quals) };
if (_missing isNotEqualTo []) exitWith {
	[false, "Needs " + ((_missing apply { (RTGRA_qualMap getOrDefault [_x, [_x]]) # 0 }) joinString ", ")]
};
private _any = _role get "requiresAny";
if (_any isNotEqualTo [] && {_any findAny _quals == -1}) exitWith {
	[false, "Needs one of " + ((_any apply { (RTGRA_qualMap getOrDefault [_x, [_x]]) # 0 }) joinString " / ")]
};
[true, ""]
