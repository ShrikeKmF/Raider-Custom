/*
    Applies the role picked in the selector, then closes it.
*/

disableSerialization;
private _display = uiNamespace getVariable ["rtg_RoleSelectDialog", displayNull];
if (isNull _display) exitWith {};
private _index = lbCurSel (_display displayCtrl 1500);
private _entries = uiNamespace getVariable ["rtg_roleEntries", []];
if (_index < 0 || {_index >= count _entries}) exitWith { hint "Pick a role first."; };

(_entries select _index) params ["_name", "", "_isHeader", "_maxPrimary", "_maxLauncher"];
if (_isHeader) exitWith { hint "Pick a role, not a group heading."; };

closeDialog 0;
[_name, _maxPrimary, _maxLauncher] spawn rtg_fnc_applyRole;
