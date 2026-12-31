/*
    RTG_fnc_assetTrial: package 5, the capture trial. Run with spawn (it waits over many frames):

        [] spawn RTG_fnc_assetTrial;            // every model the DLL is waiting for
        [200] spawn RTG_fnc_assetTrial;         // at most 200 models (the "200 most-used models" step)

    Only ever started by the player (the button on the settings page). It takes the camera away, so it
    is not for the middle of a firefight. Press Space to stop after the current model.

    For each model path from "assetNext":
      1. the camera sits high in the air off the map corner, tilted up, with only sky in view;
      2. "assetBegin" [model]: the DLL records a baseline of what is drawn without the model;
      3. "assetBegin" [model] again starts distance step 0, and only then is the model created, alone
         (createSimpleObject, local to this PC), at the farthest distance. It is moved closer three
         times, with "assetBegin" before each move (far to near, so Arma's lower detail levels are seen
         first and the textures have finished loading by the nearest step);
      4. "assetEnd" [model]; the object is deleted. The DLL reads the data back and processes it on its
         worker threads; "assetNext" answers "" until it is ready for the next model.

    Models from encrypted addons are never asked for by the DLL and are refused here as well.
*/
params [["_maxModels", 1e6]];
if (!canSuspend) exitWith {_this spawn RTG_fnc_assetTrial};
if (!RTG_active) exitWith {systemChat "RTG renderer is off: no capture trial."};
if (!RTG_fullLevel) exitWith {systemChat "RTG renderer is at probe level: the capture trial needs the full level."};
if (RTG_trialRunning) exitWith {};
RTG_trialRunning = true;
RTG_trialStop = false;

private _waitFrames = {
    private _until = diag_frameNo + _this;
    waitUntil {diag_frameNo >= _until};
};

// 3 km outside the south-west corner, 1500 m up, looking away from the map and 35 degrees upwards.
private _camPos = [-3000, -3000, 1500];
private _dir = vectorNormalized [-0.58, -0.58, 0.57];
private _cam = "camera" camCreate (ASLToAGL _camPos);
_cam setPosASL _camPos;
_cam setVectorDirAndUp [_dir, [0, 0, 1]];
_cam cameraEffect ["internal", "back"];
_cam camCommit 0;
showCinemaBorder false;
private _stopHandler = (findDisplay 46) displayAddEventHandler ["KeyDown", {
    if ((_this select 1) == 0x39) then {RTG_trialStop = true};
    false
}];

private _done = 0;
private _skipped = 0;
while {_done + _skipped < _maxModels && !RTG_trialStop && RTG_active} do {
    // "" means none left, or the DLL is still busy with the last one: ask for up to 15 seconds.
    private _model = "";
    private _giveUp = diag_tickTime + 15;
    waitUntil {
        _model = ["assetNext"] call RTG_fnc_ext;
        _model != "" || {diag_tickTime > _giveUp}
    };
    if (_model == "") exitWith {};

    // Should not happen: the DLL never asks for encrypted content. If it does, stop rather than show it.
    if (_model call RTG_fnc_isEncrypted) exitWith {
        diag_log text format ["[RTG renderer] trial stopped: the DLL asked for encrypted content (%1)", _model];
    };

    hintSilent format ["RTG capture trial\n%1 done, %2 skipped\n%3\n\nSpace stops after this model.", _done, _skipped, _model];
    // Baseline: nothing but sky.
    ["assetBegin", [_model]] call RTG_fnc_ext;
    12 call _waitFrames;

    // Step 0 starts BEFORE the model exists, so it can never be drawn during the baseline.
    ["assetBegin", [_model]] call RTG_fnc_ext;
    private _object = createSimpleObject [_model, _camPos vectorAdd (_dir vectorMultiply 500), true];
    if (isNull _object) then {
        // Ending a trial that drew nothing takes the model off the DLL's list.
        ["assetEnd", [_model]] call RTG_fnc_ext;
        _skipped = _skipped + 1;
        diag_log text format ["[RTG renderer] trial: could not create %1", _model];
    } else {
        // Distances from the model's size: far enough for its lowest detail level, then close enough to fill the view.
        private _box = boundingBoxReal _object;
        private _size = ((_box select 0) distance (_box select 1)) max 0.5;
        {
            _x params ["_factor", "_frames"];
            if (_forEachIndex > 0) then {["assetBegin", [_model]] call RTG_fnc_ext};
            _object setPosWorld (_camPos vectorAdd (_dir vectorMultiply ((_size * _factor) max (_size * 0.6 + 1))));
            _frames call _waitFrames;
        } forEach [[40, 30], [15, 30], [5, 30], [1.6, 120]];
        ["assetEnd", [_model]] call RTG_fnc_ext;
        deleteVehicle _object;
        _done = _done + 1;
    };
    3 call _waitFrames;
};

(findDisplay 46) displayRemoveEventHandler ["KeyDown", _stopHandler];
_cam cameraEffect ["terminate", "back"];
camDestroy _cam;
RTG_trialRunning = false;
private _text = format ["RTG capture trial finished: %1 models captured, %2 skipped.%3", _done, _skipped, ["", " Stopped by you."] select RTG_trialStop];
hint _text;
diag_log text ("[RTG renderer] " + _text);
