/*
	RTGRA_fnc_maxMagnification
	Highest magnification an optic offers across all its modes (0.25 FOV = 1x).
	Optics with no OpticsModes are treated as 1x.
*/
params ["_optic"];
private _modes = configFile >> "CfgWeapons" >> _optic >> "ItemInfo" >> "OpticsModes";
private _mag = 1;
{
	private _z = getNumber (_x >> "opticsZoomMin");
	if (_z > 0) then { _mag = _mag max (0.25 / _z) };
} forEach ("true" configClasses _modes);
_mag
