/*
    rtg_fnc_resupplySound  (any machine; playSound3D is heard by everyone nearby)
    Gear sounds while resupplying: pouch rustle, mag and buckle clicks.
      [unit, "open"]   bag opened, at the start
      [unit, "tick"]   one rustle, often followed by a mag click
      [unit, "close"]  bag closed / strapped up, at the end
    Sounds: Sounds\Resupply\rtg_rs_*.ogg (Kenney RPG sounds, CC0).
*/
params ["_unit", ["_kind", "tick"]];
if (isNull _unit) exitWith {};
private _path = "rtgCustomContent\Sounds\Resupply\rtg_rs_";
private _play = {
    params ["_unit", "_file", ["_vol", 2]];
    playSound3D [_file, _unit, false, getPosASL _unit, _vol, 0.9 + random 0.2, 25];
};
switch (_kind) do {
    case "open":  { [_unit, _path + "open1.ogg"] call _play };
    case "close": { [_unit, _path + "close1.ogg"] call _play };
    default {
        [_unit, format ["%1bag%2.ogg", _path, 1 + floor random 6], 1.5] call _play;
        if (random 1 < 0.65) then {
            [{ _this call (_this # 3) }, [_unit, format ["%1mag%2.ogg", _path, 1 + floor random 4], 2, _play], 0.25 + random 0.2] call CBA_fnc_waitAndExecute;
        };
    };
};
