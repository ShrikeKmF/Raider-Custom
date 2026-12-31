/*
    rtg_fnc_takeSupply  (server)
    Takes one networked resupply from a source (ISV-U or RTG resupply crate) and starts the resupply
    on the player's machine. Uses: object variable "rtg_resupplyUses" (public), default from the class's
    config value rtg_resupplyUses. Zeus/missions can refill: _obj setVariable ["rtg_resupplyUses", 10, true];

    Params: 0: OBJECT source, 1: OBJECT player
*/
params ["_src", "_unit"];
if (!isServer) exitWith { _this remoteExecCall ["rtg_fnc_takeSupply", 2] };
if (isNull _src || {isNull _unit}) exitWith {};
private _uses = [_src] call rtg_fnc_supplyUses;
if (_uses <= 0) exitWith { ["No resupplies left in this crate."] remoteExecCall ["hint", _unit] };
_src setVariable ["rtg_resupplyUses", _uses - 1, true];
private _time = getNumber (configOf _src >> "rtg_resupplyTime");
if (_time <= 0) then { _time = 20 };
[_unit, _time, format ["Resupplying from %1 (%2 left)...", getText (configOf _src >> "displayName"), _uses - 1]] remoteExecCall ["rtg_fnc_resupply", _unit];
