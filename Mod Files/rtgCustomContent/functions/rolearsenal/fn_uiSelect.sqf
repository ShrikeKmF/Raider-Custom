/*
	RTGRA_fnc_uiSelect  (client)
	Sends the chosen role + ticked quals to the server. The server saves the quals,
	checks slots and requirements again, and answers with "RTGRA_roleResult".
*/
private _d = uiNamespace getVariable ["RTGRA_display", displayNull];
if (isNull _d || {RTGRA_ui get "busy"}) exitWith {};
private _id = RTGRA_ui get "sel";
if (_id == "") exitWith {};

private _quals = ((RTGRA_ui get "boxes") select { cbChecked (_x # 1) }) apply { _x # 0 };
RTGRA_ui set ["busy", true];
(_d displayCtrl 1600) ctrlEnable false;
(_d displayCtrl 1102) ctrlSetStructuredText parseText "<t color='#d8d8c0'>Requesting slot from the server...</t>";

["RTGRA_reqRole", [player, _id, _quals]] call CBA_fnc_serverEvent;

// No answer in 10 s: unlock the screen
[{
	if (RTGRA_ui getOrDefault ["busy", false]) then {
		RTGRA_ui set ["busy", false];
		private _d = uiNamespace getVariable ["RTGRA_display", displayNull];
		if (!isNull _d) then {
			(_d displayCtrl 1102) ctrlSetStructuredText parseText "<t color='#ff7766'>No answer from the server. Try again.</t>";
			call RTGRA_fnc_uiDetails;
		};
	};
}, [], 10] call CBA_fnc_waitAndExecute;
