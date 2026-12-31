/*
    rtg_fnc_createSupplyBox
    Creates (or fills) a resupply crate from class RTGSupplyCrates (Config/Supply/RTG Supply Crates.hpp).
    Ported from the 17th Lib Utils createBox.

    Params:
        0: OBJECT - box to fill, or objNull to create one of the type's boxClass
        1: STRING - crate type (a class of RTGSupplyCrates)
        2: ARRAY  - position for a new box (a clear spot near it is used)
    Returns: OBJECT - the box, or objNull on error
    Example: [objNull, "Medical", getPos player] call rtg_fnc_createSupplyBox;
*/
params [["_box", objNull, [objNull]], ["_type", "", [""]], ["_pos", [0, 0, 0], [[]], [2, 3]]];

private _cfg = configFile >> "RTGSupplyCrates";
private _types = ("true" configClasses _cfg) apply { configName _x };
private _def = _cfg >> _type;
if (!isClass _def) exitWith {
    [format ["rtg_fnc_createSupplyBox: unknown type '%1'. Types: %2", _type, _types joinString ", "]] call BIS_fnc_error;
    objNull
};

if (isNull _box) then {
    private _cls = getText (_def >> "boxClass");
    private _spot = _pos findEmptyPosition [2, 15, _cls];
    if (_spot isEqualTo []) then { _spot = _pos };
    _box = createVehicle [_cls, _spot, [], 0, "CAN_COLLIDE"];
    _box setDir (getDir player);
};
if (isNull _box) exitWith { objNull };

if (getNumber (_def >> "keepCargo") != 1) then {
    clearBackpackCargoGlobal _box;
    clearItemCargoGlobal _box;
    clearMagazineCargoGlobal _box;
    clearWeaponCargoGlobal _box;
    { _x params ["_c", "_n"]; _box addBackpackCargoGlobal [_c, _n] } forEach getArray (_def >> "backpacks");
    { _x params ["_c", "_n"]; _box addItemCargoGlobal [_c, _n] } forEach getArray (_def >> "items");
    { _x params ["_c", "_n"]; _box addMagazineCargoGlobal [_c, _n] } forEach getArray (_def >> "magazines");
    { _x params ["_c", "_n"]; _box addWeaponCargoGlobal [_c, _n] } forEach getArray (_def >> "weapons");
};

// Supply crates: one cargo slot, and carry/drag whatever they weigh. keepCargo boxes (wheels) keep their own settings.
if (getNumber (_def >> "keepCargo") != 1) then {
    [_box, 1] call ace_cargo_fnc_setSize;
    _box setVariable ["ace_dragging_ignoreWeightCarry", true, true];
};
_box
