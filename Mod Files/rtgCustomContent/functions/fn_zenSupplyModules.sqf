/*
    rtg_fnc_zenSupplyModules (client, postInit)
    Adds a Zeus Enhanced module per RTG resupply crate type ("RTG Resupply" category).
*/
if (!hasInterface || {isNil "zen_custom_modules_fnc_register"}) exitWith {};
{
    private _type = configName _x;
    ["RTG Resupply", getText (_x >> "displayName"), compile format [
        "params ['_pos']; [objNull, '%1', ASLToAGL _pos] remoteExecCall ['rtg_fnc_createSupplyBox', 2];", _type
    ], getText (_x >> "icon")] call zen_custom_modules_fnc_register;
} forEach ("true" configClasses (configFile >> "RTGSupplyCrates"));
