/*
	RTGRA_fnc_resolveElement
	Group callsign -> [element class, pool instance]
	"Glacier 1-2" matches callsign "Glacier 1" (exact, or followed by "-" or a space).
	The longest matching callsign wins. Each matched callsign is its own slot pool.
	No match -> the config's unmatchedElement, one pool per group.
*/
params ["_groupId"];
private _gid = toLowerANSI _groupId;
private _best = ["", "", -1];
{
	_x params ["_cls", "", "_calls"];
	{
		private _l = count _x;
		if ((_gid == _x || {(_gid select [0, _l + 1]) in [_x + "-", _x + " "]}) && {_l > _best # 2}) then {
			_best = [_cls, _x, _l];
		};
	} forEach _calls;
} forEach RTGRA_elements;

if (_best # 0 == "") exitWith {
	[RTGRA_unmatched, ["", "unmatched:" + _gid] select (RTGRA_unmatched != "")]
};
[_best # 0, _best # 1]
