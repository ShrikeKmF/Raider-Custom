params ["_giver", "_receiver", ["_mode","self"]];

if (isNull _giver || isNull _receiver) exitWith {};
if (!alive _giver || !alive _receiver) exitWith {};
if ((_giver distance _receiver) > 3) exitWith { hint "Too far."; };

// --- Find a pouch with uses left ---
private _pouches = _giver getVariable ["RTG_PouchList", []];
private _index = _pouches findIf {(_x select 1) > 0};
if (_index < 0) exitWith { hint "No usable pouches left."; };

// --- Nothing to give: keep the pouch use ---
private _need = [_receiver] call rtg_fnc_resupplyStep;
if (_need < 0) exitWith { hint "They have no kit to resupply to (role kit or saved kit)."; };
if (_need == 0) exitWith { hint "Already fully supplied."; };

// --- Take one use (the pouch list is the giver's own, public) ---
private _entry = _pouches select _index;
_entry set [1, (_entry select 1) - 1];
if ((_entry select 1) <= 0) then {
    _giver removeItem "RTG_Resupply_Pouch";
    _pouches deleteAt _index;
};
_giver setVariable ["RTG_PouchList", _pouches, true];

// --- Incremental resupply with animation: cancelling early gives a partial resupply ---
[_receiver, 12, ["Resupplying...", "Resupplying soldier..."] select (_mode == "target")] call rtg_fnc_resupply;
