// Ground point [x, y, 0] at a distance from the test spot.
// Offset is in degrees from the spot's facing, positive to the right.
params ["_dist", ["_offset", 0]];
RTGB_spot params ["_eyeASL", "_dir"];
private _a = _dir + _offset;
[(_eyeASL select 0) + _dist * sin _a, (_eyeASL select 1) + _dist * cos _a, 0]
