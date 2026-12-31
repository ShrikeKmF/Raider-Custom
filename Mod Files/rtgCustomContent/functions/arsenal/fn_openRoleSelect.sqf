/*
    Opens the RTG role selector.
*/

if (!hasInterface) exitWith {};
createDialog "rtg_RoleSelectDialog";
call rtg_fnc_populateRoles;
