/*
    rtg_fnc_resupply  (client, the player doing the resupply)
    Progress bar with the resupply animation. Each tick gives a share of the receiver's missing items
    (rtg_fnc_resupplyStep on the receiver's machine), so a full run fills the kit and cancelling early
    gives a partial resupply. The use is already paid for when this starts.

    Params: 0: OBJECT receiver, 1: NUMBER total time (s), 2: STRING title, 3: OBJECT source to stay near (optional)
*/
params ["_receiver", ["_time", 20], ["_title", "Resupplying..."], ["_src", objNull]];
if (isNull _receiver || {!alive _receiver}) exitWith {};

private _missing = [_receiver] call rtg_fnc_resupplyStep;
private _ticks = 20;
private _perTick = ceil ((_missing max 1) / _ticks);
private _interval = _time / _ticks;

[player, true] call rtg_fnc_resupplyAnim;
[player, "open"] call rtg_fnc_resupplySound;
[
    _title, _time,
    {
        params ["_args", "_elapsed"];
        _args params ["_receiver", "_src", "_interval", "_perTick", "_next"];
        if (!alive player || {!alive _receiver} || {(player distance _receiver) > 5}) exitWith { false };
        if (!isNull _src && {!alive _src || {(player distance _src) > 10}}) exitWith { false };
        if (_elapsed >= (_next # 0)) then {
            _next set [0, (_next # 0) + _interval];
            [_receiver, _perTick] call rtg_fnc_resupplyStep;
            [player, "tick"] call rtg_fnc_resupplySound;
        };
        true
    },
    { [player, false] call rtg_fnc_resupplyAnim; [player, "close"] call rtg_fnc_resupplySound; hintSilent "Resupply complete." },
    { [player, false] call rtg_fnc_resupplyAnim; hintSilent "Resupply stopped early (partial)." },
    [_receiver, _src, _interval, _perTick, [_interval / 2]]   // first tick half a step in, so the last one runs before the bar ends
] call CBA_fnc_progressBar;
