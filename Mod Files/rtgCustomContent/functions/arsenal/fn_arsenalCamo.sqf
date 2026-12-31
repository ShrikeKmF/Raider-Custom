/*
    Returns the camo tag for the current map: WDL, ARD, DES or TUN.
    Maps not listed default to WDL.
*/

private _maps = [
    ["VR", "ARD"], ["Stratis", "ARD"], ["UMB_Colombia", "WDL"], ["Altis", "ARD"], ["Intro", "ARD"],
    ["Sara", "WDL"], ["Sara_DBE1", "WDL"], ["SaraLite", "WDL"], ["Utes", "ARD"], ["mehland", "WDL"],
    ["swu_public_salman_map", "DES"], ["Chernarus", "WDL"], ["Chernarus_Summer", "WDL"], ["Porto", "ARD"],
    ["Takistan", "DES"], ["Zargabad", "DES"], ["Mountains_ACR", "ARD"], ["Woodland_ACR", "WDL"],
    ["Bootcamp_ACR", "ARD"], ["Desert_E", "DES"], ["ProvingGrounds_PMC", "ARD"], ["Shapur_BAF", "DES"],
    ["Chernarus_Winter", "TUN"], ["Tanoa", "WDL"], ["IslaPera", "WDL"], ["tem_anizay", "DES"],
    ["lythium", "DES"], ["Malden", "WDL"], ["SefrouRamal", "DES"], ["Gulfcoast", "WDL"], ["Enoch", "ARD"],
    ["bala_murghab_summer", "ARD"], ["bala_murghab_winter", "TUN"], ["Farabad", "DES"],
    ["go_map_fjord", "TUN"], ["NorthTakistan", "DES"], ["rof_mok", "WDL"], ["vt7", "WDL"],
    ["VTF_Korsac", "WDL"], ["VTF_Korsac_Winter", "TUN"], ["brf_sumava", "WDL"], ["cup_Zargabad_a3", "DES"]
];

private _tag = "WDL";
{
    if ((_x select 0) == worldName) exitWith { _tag = _x select 1; };
} forEach _maps;
_tag
