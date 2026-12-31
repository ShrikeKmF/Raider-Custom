/*
	RTGRA_fnc_log
	Sends an event to the server, which writes it to the server RPT as:
	  [RTGRA] EVENT | Name (UID) | role=XX | detail
	and keeps it in RTGRA_serverLog (server only) for Zeus/admin review.
*/
params ["_event", ["_detail", ""]];
["RTGRA_log", [name player, getPlayerUID player, _event, player getVariable ["RTGRA_role", ""], _detail]] call CBA_fnc_serverEvent;
