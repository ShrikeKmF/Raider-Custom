// Hellcat (vanilla AAF Hellcat, was the Aegis BLUFOR copy)
class I_Heli_light_03_dynamicLoadout_F;
class rtg_magpie : I_Heli_light_03_dynamicLoadout_F
{
    displayNameShort = "Magpie [1/8]";
    displayName = "Magpie [1/8]";
    editorSubcategory = "RTG_AIR_ASSETS";
    author = "Shrike";
    scope = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "B_Helipilot_F";
    typicalCargo[] = {"B_Helipilot_F"};
    ace_cargo_space = 4;
    RTG_Vehicle_Gear_Rotary
}

class rtg_magpie_g : rtg_magpie
{
    author = "Shrike";
    scope = 2;
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "I_helipilot_F";
    typicalCargo[] = {"I_helipilot_F"};
}