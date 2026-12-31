// true: fixed camera 3 m above the test spot, looking along its facing. false: back to the player.
// _fov: field of view (0.75 normal, smaller is zoomed in). _yaw: degrees right of the spot's facing.
params [["_on", true], ["_fov", 0.75], ["_yaw", 0]];

if (!isNil "RTGB_cam") then {
    RTGB_cam cameraEffect ["terminate", "back"];
    camDestroy RTGB_cam;
    RTGB_cam = nil;
};
if (!_on) exitWith {};

if (isNil "RTGB_spot") then {
    private _fixed = RTGB_cfg get "spot";
    RTGB_spot = if (count _fixed == 3) then {
        _fixed params ["_px", "_py", "_pdir"];
        [[_px, _py, getTerrainHeightASL [_px, _py] + 1.7], _pdir]
    } else {
        [eyePos player, getDir player]
    };
    ["spot", RTGB_spot] call RTGB_fnc_log;
};
RTGB_spot params ["_eyeASL", "_spotDir"];
private _dir = _spotDir + _yaw;

private _camASL = _eyeASL vectorAdd [0, 0, 3];
private _targetASL = _camASL vectorAdd [1000 * sin _dir, 1000 * cos _dir, -30];

private _cam = "camera" camCreate (ASLToAGL _camASL);
_cam cameraEffect ["internal", "back"];
_cam camSetPos (ASLToAGL _camASL);
_cam camSetTarget (ASLToAGL _targetASL);
_cam camSetFov _fov;
_cam camCommit 0;
showCinemaBorder false;
RTGB_cam = _cam;
