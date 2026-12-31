/*
	RTGRA_fnc_open  (client)
	[roleId]  Opens the ACE arsenal culled to a role the server has already granted.
	Called after the server grants a role (RTGRA_fnc_uiOnResult) and by "Open arsenal (<role>)".

	Performance: the pool comes from RTGRA_fnc_buildPool's cache, and ACE's virtual items are only rebuilt when the
	role, quals or camo change (RTGRA_appliedKey). The rebuild runs scheduled, so a big modset never freezes the game.
	Kits are loaded when the role is granted (RTGRA_fnc_applyKit), not here, so re-opening keeps the player's changes.
	The role banner and weight bar are added by RTGRA_fnc_arsenalOverlay when ACE's display opens.
*/
params ["_roleId"];

if !(RTGRA_ready) exitWith { hint format ["Role Arsenal is still loading (%1). Try again in a few seconds.", missionNamespace getVariable ["RTGRA_prepareStep", "index"]] };
if !(_roleId in RTGRA_roleMap) exitWith { hint "No role selected. Use Role Arsenal > Choose role." };
if (missionNamespace getVariable ["RTGRA_opening", false]) exitWith {};
RTGRA_opening = true;

[_roleId] spawn {
	params ["_roleId"];
	private _quals = player getVariable ["RTGRA_quals", []];
	private _q = +_quals;
	_q sort true;
	private _key = str [_roleId, _q, RTGRA_camo];

	([_roleId, _quals] call RTGRA_fnc_buildPool) params ["_pool"];
	player setVariable ["RTGRA_pool", _pool];

	if ((player getVariable ["RTGRA_appliedKey", ""]) != _key) then {
		hintSilent "Preparing the arsenal for this role...";
		private _t0 = diag_tickTime;
		[player, true, false] call ace_arsenal_fnc_removeVirtualItems;
		[player, keys _pool, false] call ace_arsenal_fnc_addVirtualItems;
		player setVariable ["RTGRA_appliedKey", _key];
		hintSilent "";
		if (RTGRA_debug) then { diag_log text format ["[RTGRA] Virtual items for %1: %2 in %3s", _key, count _pool, (diag_tickTime - _t0) toFixed 2] };
	};

	[{
		RTGRA_opening = false;
		player setVariable ["RTGRA_inArsenal", true];   // marks this as the Role Arsenal (overlay, check and kit save)
		[player, player, false] call ace_arsenal_fnc_openBox;
	}] call CBA_fnc_execNextFrame;
};
