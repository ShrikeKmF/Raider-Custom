/*
    Spawns a crate next to the RTG Arsenal Box, on a clear spot.

    Params:
        0: OBJECT - the arsenal box
        1: STRING - crate class to spawn
*/

params [["_box", objNull, [objNull]], ["_class", "", [""]]];
if (isNull _box || {_class isEqualTo ""}) exitWith {};

private _pos = (getPosATL _box) findEmptyPosition [2, 15, _class];
if (_pos isEqualTo []) exitWith { hint "No clear space next to the arsenal box."; };

private _crate = createVehicle [_class, _pos, [], 0, "CAN_COLLIDE"];
_crate setDir (getDir _box);
