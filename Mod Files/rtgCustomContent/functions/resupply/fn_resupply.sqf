/*
    rtg_fnc_resupply  (client, the player doing the resupply)
    Progress bar with the resupply animation. Every tick one missing item from the receiver's kit is given
    (rtg_fnc_resupplyStep on the receiver's machine), so cancelling early gives a partial resupply.
    The use is already paid for when this starts (ISV-U / crate count, or a pouch use).

    Params: 0: OBJECT receiver, 1: NUMBER total time (s), 2: STRING title
*/
params ["_receiver", ["_time", 20], ["_title", "Resupplying..."]];
if (isNull _receiver || {!alive _receiver}) exitWith {};

private _ticks = 30;   // the most items one full resupply gives
private _interval = _time / _ticks;

[player, true] call rtg_fnc_resupplyAnim;
[
    _title, _time,
    {
        params ["_args", "_elapsed"];
        _args params ["_receiver", "_interval", "_next"];
        if (!alive _receiver || {(player distance _receiver) > 5}) exitWith { false };
        if (_elapsed >= (_next # 0)) then {
            _next set [0, (_next # 0) + _interval];
            if (_receiver == player) then { call rtg_fnc_resupplyStep } else { [] remoteExecCall ["rtg_fnc_resupplyStep", _receiver] };
        };
        true
    },
    { [player, false] call rtg_fnc_resupplyAnim; hintSilent "Resupply complete." },
    { [player, false] call rtg_fnc_resupplyAnim; hintSilent "Resupply stopped early (partial)." },
    [_receiver, _interval, [_interval]]
] call CBA_fnc_progressBar;
