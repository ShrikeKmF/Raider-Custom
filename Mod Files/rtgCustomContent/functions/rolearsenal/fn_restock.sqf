/*
	RTGRA_fnc_restock  (client, "Restock to kit" at an arsenal box)
	Same as the RTG resupply: a progress bar, then the player's kit is loaded back in full
	(their saved personal kit for the role, or the role's default kit).
	Time: restockTime in config.hpp (RTG used 50 s at a supply object).
*/
private _ref = player getVariable ["RTGRA_kitRef", []];
if (_ref isEqualTo []) exitWith { hint "Take a role first - restock reloads your role's kit." };

private _time = getNumber (RTGRA_cfg >> "restockTime");
if (_time <= 0) then { _time = 50 };

[player, true] call rtg_fnc_resupplyAnim;
["Resupplying...", _time, { true }, {
	[player, false] call rtg_fnc_resupplyAnim;
	private _kit = player getVariable ["RTGRA_kitRef", []];
	if (_kit isEqualTo []) exitWith {};
	player setUnitLoadout _kit;
	["RESTOCK", "kit reloaded"] call RTGRA_fnc_log;
}, { [player, false] call rtg_fnc_resupplyAnim }] call CBA_fnc_progressBar;
