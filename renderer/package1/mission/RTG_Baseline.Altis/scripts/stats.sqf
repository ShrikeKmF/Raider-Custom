// [frames, average ms, average FPS, 1% low FPS] from frame times in ms.
// 1% low FPS = 1000 / average of the slowest 1% of frames.
params ["_ms"];
private _n = count _ms;
if (_n == 0) exitWith { [0, 0, 0, 0] };
private _sum = 0;
{ _sum = _sum + _x } forEach _ms;
private _avg = _sum / _n;
private _sorted = +_ms;
_sorted sort false;
private _k = (ceil (_n / 100)) max 1;
private _worst = 0;
for "_i" from 0 to _k - 1 do { _worst = _worst + (_sorted select _i) };
_worst = _worst / _k;
[_n, _avg, 1000 / _avg, 1000 / _worst]
