// Frame-time sweep over object distances from the fixed camera.
// _aiMode: "none" (no units), "frozen" (units, AI and simulation off), "battle" (AI fighting).
// Each step: spawn, warm up, measure, clear. Even-numbered runs go in reverse order to cancel drift.
// _steps: object distances to test; empty means all from config.sqf.
// _profile: profiling build only. Writes three frame captures to files during each measurement.
params ["_aiMode", ["_features", false], ["_steps", []], ["_profile", false]];
if (RTGB_busy) exitWith { hint "A test is already running." };
RTGB_busy = true;

if (_steps isEqualTo []) then { _steps = RTGB_cfg get "ovdSteps" };
private _reps = RTGB_cfg get "reps";
private _run = format ["bench_%1%2%3_%4", _aiMode, ["", "_feat"] select _features, ["", "_quick"] select (count _steps == 1 && !_profile), floor diag_tickTime];
if (_profile) then { _run = format ["profile_%1_%2", _aiMode, floor diag_tickTime] };

call RTGB_fnc_env;
true call RTGB_fnc_camera;
["start", [_run, "bench", _aiMode, _features, call RTGB_fnc_settings]] call RTGB_fnc_log;

for "_r" from 1 to _reps do {
    private _order = +_steps;
    if (_r % 2 == 0) then { reverse _order };
    {
        private _ovd = _x;
        setObjectViewDistance _ovd;
        call RTGB_fnc_env;
        private _accepted = -1;
        if (_aiMode != "none") then { _accepted = [_aiMode, _features] call RTGB_fnc_spawnBattle };

        hintSilent format ["%1\nRun %2 of %3, object distance %4 m\nWarming up, then measuring. Don't touch anything.", _run, _r, _reps, _ovd];
        uiSleep 3;
        hintSilent "";
        uiSleep (((RTGB_cfg get "warmup") - 3) max 0);

        if (_profile) then {
            [_run, _r, _ovd] spawn {
                params ["_run", "_r", "_ovd"];
                for "_c" from 1 to 3 do {
                    uiSleep 5;
                    // Compiled at run time: the command only exists in the profiling build.
                    call compile "diag_captureFrameToFile 1";
                    ["capture", [_run, _r, _ovd, _c]] call RTGB_fnc_log;
                };
            };
        };
        private _ms = [RTGB_cfg get "measure"] call RTGB_fnc_sample;
        private _st = [_ms] call RTGB_fnc_stats;
        ["step", [_run, _r, _ovd, getObjectViewDistance select 0, _accepted, _st]] call RTGB_fnc_log;
        for "_i" from 0 to (count _ms - 1) step 80 do {
            ["frames", [_run, _r, _ovd, _i, _ms select [_i, 80]]] call RTGB_fnc_log;
        };
        call RTGB_fnc_clearBattle;
    } forEach _order;
};

false call RTGB_fnc_camera;
["end", [_run]] call RTGB_fnc_log;
RTGB_busy = false;
hint format ["Done: %1\nSend the RPT file.", _run];
