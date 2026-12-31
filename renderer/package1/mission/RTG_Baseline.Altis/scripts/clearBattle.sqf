// Removes the bench units and any bodies.
{
    private _grp = _x;
    { deleteVehicle _x } forEach units _grp;
    deleteGroup _grp;
} forEach (missionNamespace getVariable ["RTGB_groups", []]);
{ deleteVehicle _x } forEach allDead;
RTGB_groups = [];
