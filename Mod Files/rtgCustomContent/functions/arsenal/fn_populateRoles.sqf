/*
    Fills the role selector list from rtg_fnc_roleData.
    Group headers are coloured and can't be picked.
*/

disableSerialization;
private _display = uiNamespace getVariable ["rtg_RoleSelectDialog", displayNull];
if (isNull _display) exitWith {};
private _list = _display displayCtrl 1500;
lbClear _list;

private _entries = [];
{
    _x params ["_group", "_roles"];
    private _i = _list lbAdd format ["--- %1 ---", _group];
    _list lbSetColor [_i, [0.85, 0.2, 0.2, 1]];
    _entries pushBack [_group, "", true, 0, 0];
    {
        _x params ["_name", "_desc", "_maxPrimary", "_maxLauncher"];
        _list lbAdd format ["   %1", _name];
        _entries pushBack [_name, _desc, false, _maxPrimary, _maxLauncher];
    } forEach _roles;
} forEach (call rtg_fnc_roleData);

uiNamespace setVariable ["rtg_roleEntries", _entries];
