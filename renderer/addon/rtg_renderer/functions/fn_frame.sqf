/*
    RTG_fnc_frame: EachFrame handler. Sends the "frame" command:
      0-2   camera position, ASL, metres (text with 3 decimals: a plain SQF number would be cut to 6 digits)
      3-5   camera direction (unit vector)        6-8   camera up (unit vector)
      9     vertical field of view, radians (estimate, see below)
      10    view mode (ViewMode in viewmodes/view_state.h)
      11-13 direction towards the sun (X east, Y north, Z up; estimate, see below)
      14    overcast   15 fog   16 rain   17 dayTime (hours)   18 diag_frameNo (text)

    Kept cheap: one array, reused; the sun is recomputed once a second.

    Field of view. There is no command for the camera's current field of view that covers every case
    (getObjectFOV reads an object's optics, not the free camera or the player's zoom). So it is measured:
    a point 5 m up and 100 m ahead of the camera is projected with worldToScreen. UI coordinates run
    from safeZoneY (top edge) to safeZoneY + safeZoneH (bottom edge) with 0.5 in the middle, so
        tan(fovY / 2) = (5 / 100) * (safeZoneH / 2) / (0.5 - screenY).
    The far point keeps single-precision world coordinates from spoiling it.

    Sun. SQF has no "sun direction" command. The direction is worked out from the date, the time and the
    map's latitude with the usual solar-position formulas. It is an estimate of what Arma does, good to a
    degree or two; the DLL's own value comes from Arma's shader constants once the probe has found them.
    The vector points at the sun also at night (below the horizon, Z negative).

    View mode. The first match wins; anything unusual is reported as "unknown" so the DLL shows
    Arma's own image. Picture-in-picture and mirrors cannot be seen from SQF: the DLL finds those
    from Arma's render targets. Loading screens: this handler does not run, and the DLL notices that.
*/
private _a = RTG_frameArgs;

private _pos = AGLToASL positionCameraToWorld [0, 0, 0];
private _dir = vectorNormalized ((AGLToASL positionCameraToWorld [0, 0, 100]) vectorDiff _pos);
private _up = vectorNormalized ((AGLToASL positionCameraToWorld [0, 100, 0]) vectorDiff _pos);

private _screen = worldToScreen positionCameraToWorld [0, 5, 100];
if (count _screen == 2) then {
    private _offset = 0.5 - (_screen select 1);
    if (_offset > 0.000001) then {RTG_fovY = 2 * (atan (0.025 * safeZoneH / _offset)) * 0.01745329};
};

private _mode = call {
    if (RTG_trialRunning) exitWith {13};
    if (is3DEN) exitWith {7};
    if (!isNull curatorCamera) exitWith {6};
    if (visibleMap) exitWith {4};
    if (!isNull (uiNamespace getVariable ["BIS_fnc_arsenal_cam", objNull])) exitWith {8};
    if (!isNull findDisplay 60492 || {missionNamespace getVariable ["ace_spectator_isSet", false]}) exitWith {9};
    if (getClientStateNumber == 9 || {!isNull findDisplay 37}) exitWith {5};
    // A drone feed, a remote-controlled unit or a camera switched to something else: not handled yet.
    if (cameraOn != vehicle player) exitWith {13};
    private _vision = currentVisionMode player;
    if (_vision == 1) exitWith {2};
    if (_vision == 2) exitWith {3};
    if (cameraView == "GUNNER") exitWith {1};
    0
};

if (diag_frameNo % 60 == 0) then {
    if (diag_frameNo % 120 == 0) then {call RTG_fnc_slowTick};
    // Arma's config latitude is negative in the northern hemisphere.
    private _latitude = -(getNumber (configFile >> "CfgWorlds" >> worldName >> "latitude"));
    private _dayOfYear = dateToNumber date * 365;
    private _declination = -23.44 * cos (360 / 365 * (_dayOfYear + 10));
    private _hourAngle = 15 * (dayTime - 12);
    RTG_sunDir = [
        -(cos _declination) * (sin _hourAngle),
        (cos _latitude) * (sin _declination) - (sin _latitude) * (cos _declination) * (cos _hourAngle),
        (sin _latitude) * (sin _declination) + (cos _latitude) * (cos _declination) * (cos _hourAngle)
    ];
};

_a set [0, (_pos select 0) toFixed 3];
_a set [1, (_pos select 1) toFixed 3];
_a set [2, (_pos select 2) toFixed 3];
_a set [3, _dir select 0];
_a set [4, _dir select 1];
_a set [5, _dir select 2];
_a set [6, _up select 0];
_a set [7, _up select 1];
_a set [8, _up select 2];
_a set [9, RTG_fovY];
_a set [10, _mode];
_a set [11, RTG_sunDir select 0];
_a set [12, RTG_sunDir select 1];
_a set [13, RTG_sunDir select 2];
_a set [14, overcast];
_a set [15, fog];
_a set [16, rain];
_a set [17, dayTime toFixed 4];
_a set [18, diag_frameNo toFixed 0];
"rtg_renderer" callExtension ["frame", _a];

if (!isNil "RTG_scan") then {call RTG_fnc_mapScanStep};
