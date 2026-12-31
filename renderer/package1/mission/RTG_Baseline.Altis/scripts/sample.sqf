// Records every frame's time in ms for the given seconds. Must run scheduled (spawn).
params ["_seconds"];
RTGB_frames = [];
private _eh = addMissionEventHandler ["EachFrame", { RTGB_frames pushBack (diag_deltaTime * 1000) }];
private _end = diag_tickTime + _seconds;
waitUntil { uiSleep 0.25; diag_tickTime >= _end };
removeMissionEventHandler ["EachFrame", _eh];
+RTGB_frames
