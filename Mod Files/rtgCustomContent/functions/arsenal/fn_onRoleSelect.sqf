/*
    Shows the description of the role picked in the selector list.
*/

params ["_ctrl", "_index"];
disableSerialization;
private _display = ctrlParent _ctrl;
private _desc = _display displayCtrl 1600;
private _entries = uiNamespace getVariable ["rtg_roleEntries", []];
if (_index < 0 || {_index >= count _entries}) exitWith {};

(_entries select _index) params ["_name", "_text", "_isHeader"];
if (_isHeader) exitWith { _desc ctrlSetStructuredText parseText ""; };

_desc ctrlSetStructuredText parseText format [
    "<t align='center' size='1.2'>%1</t><br/><br/><t>%2</t>", _name, _text
];
