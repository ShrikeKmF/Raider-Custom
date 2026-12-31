/*
    rtg_fnc_supplyUses: [object] -> resupplies left (object variable, else the class's rtg_resupplyUses).
*/
params ["_src"];
_src getVariable ["rtg_resupplyUses", getNumber (configOf _src >> "rtg_resupplyUses")]
