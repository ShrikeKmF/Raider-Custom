/*
    RTG_fnc_isEncrypted: is this model (or object) from an encrypted (EBO) addon?
    The DLL decides ("mapCheck", its blocklist plus ebo_blocklist.txt); SQF keeps no list of its own.
    For an object, getAssetDLCInfo is asked as well: a Creator DLC that ships encrypted counts even if
    its path prefix is missing from the DLL's list.
    Anything but a clear "ok" from the DLL counts as encrypted.
    Argument: model path (String) or Object. Returns Boolean.
*/
params ["_what"];
private _model = if (_what isEqualType objNull) then {(getModelInfo _what) select 1} else {_what};
if ((["mapCheck", [_model]] call RTG_fnc_ext) != "ok") exitWith {true};
if (_what isEqualType objNull && {!isNull _what}) exitWith {
    // [isDlc, isOwned, isInstalled, isAvailable, appId, dlcName]; the app id is compared as text.
    private _appId = (getAssetDLCInfo _what) select 4;
    if (_appId isEqualType 0) then {_appId = _appId toFixed 0};
    _appId in RTG_eboAppIds
};
false
