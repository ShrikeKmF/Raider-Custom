/*
    Checks the player's mag count against their role's maximums after the
    arsenal closes. Warns the player and their group leader if over.
    RTG runs on the honour system; this only reports, it removes nothing.
*/

private _role = player getVariable ["rtg_role", ""];
if (_role isEqualTo "") exitWith {};
(player getVariable ["rtg_roleMax", [8, 0]]) params ["_maxPrimary", "_maxLauncher"];

private _countFor = {
    params ["_weapon", "_loaded"];
    if (_weapon isEqualTo "") exitWith { 0 };
    private _compatible = compatibleMagazines _weapon apply { toLower _x };
    // Carried mags plus the loaded one
    { (toLower _x) in _compatible } count ((magazines player) + _loaded)
};

private _primary = [primaryWeapon player, primaryWeaponMagazine player] call _countFor;
private _launcher = [secondaryWeapon player, secondaryWeaponMagazine player] call _countFor;
private _problems = [];
if (_primary > _maxPrimary) then { _problems pushBack format ["Primary mags: %1 (max %2)", _primary, _maxPrimary]; };
if (_maxLauncher > 0 && {_launcher > _maxLauncher}) then { _problems pushBack format ["Launcher rounds: %1 (max %2)", _launcher, _maxLauncher]; };

if (_problems isEqualTo []) exitWith { systemChat "Loadout OK"; };

private _text = format ["%1 (%2) is over the RTG limits:\n%3", name player, _role, _problems joinString "\n"];
systemChat "Loadout over the RTG limits. Your leader has been told.";
hint _text;
private _leader = leader group player;
if (_leader != player) then { [_text] remoteExec ["hintSilent", _leader]; };
