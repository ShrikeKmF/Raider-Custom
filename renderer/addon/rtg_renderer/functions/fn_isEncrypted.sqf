/*
    RTG_fnc_isEncrypted: is this model (or object) from an encrypted (EBO) addon?
    SQF cannot see an addon's file extension, so this is two partial checks (see docs/TESTING_C.md):
      1. the model path starts with a prefix of a Creator DLC known to ship encrypted, and
      2. for an object, getAssetDLCInfo names one of those DLCs' Steam app ids.
    The same prefix list is in the DLL (assets/blocklist.cpp); keep the two in step.
    Argument: model path (String) or Object. Returns Boolean.
*/
params ["_what"];
private _model = if (_what isEqualType objNull) then {(getModelInfo _what) select 1} else {_what};
_model = toLowerANSI _model;
if (_model select [0, 1] == "\") then {_model = _model select [1]};
if (RTG_eboPrefixes findIf {(_model select [0, count _x]) == _x} >= 0) exitWith {true};
if (_what isEqualType objNull && {!isNull _what}) exitWith {
    // [isDlc, isOwned, isInstalled, isAvailable, appId, dlcName]; the app id is compared as text.
    private _appId = (getAssetDLCInfo _what) select 4;
    if (_appId isEqualType 0) then {_appId = _appId toFixed 0};
    _appId in RTG_eboAppIds
};
false
