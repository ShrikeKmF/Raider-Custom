/*
    RTG_fnc_mapVersion: a short text that changes whenever the map's objects might have changed:
    the world, the game build, the world size and the hashes of the mods that touch the world's config.
    Mods that only add weapons or vehicles do not force a new map scan.
    Returns a string.
*/
private _worldMods = (configSourceModList (configFile >> "CfgWorlds" >> worldName)) apply {toLowerANSI _x};
private _hashes = [];
{
    // getLoadedModsInfo: [name, dir, isDefault, isOfficial, origin, hash, hashShort, itemID]
    if ((toLowerANSI (_x select 1)) in _worldMods || {(toLowerANSI (_x select 0)) in _worldMods}) then {_hashes pushBack (_x select 5)};
} forEach getLoadedModsInfo;
_hashes sort true;
hashValue ([worldName, worldSize, (productVersion select 3) toFixed 0, _hashes] joinString "|")
