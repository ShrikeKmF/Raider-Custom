// Writes one line to the RPT file: RTGB|kind|data. The analyse tool reads these.
params ["_kind", "_data"];
diag_log text ("RTGB|" + _kind + "|" + str _data);
