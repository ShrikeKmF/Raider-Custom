// Base game Ghost Hawks (MH-80 DAP added in Arma 3 2.22)

class B_Heli_Transport_01_F;
class rtg_ghosthawk : B_Heli_Transport_01_F
{
    displayNameShort = "UH-80 Ghost Hawk";
    displayName = "UH-80 Ghost Hawk";
    editorSubcategory = "RTG_AIR_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "B_Helipilot_F";
    typicalCargo[] = {"B_Helipilot_F"};
    RTG_Vehicle_Gear_Rotary
};

class rtg_ghosthawk_g : rtg_ghosthawk
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "I_helipilot_F";
    typicalCargo[] = {"I_helipilot_F"};
};

class B_CTRG_Heli_Transport_01_DAP_F;
class rtg_ghosthawk_dap : B_CTRG_Heli_Transport_01_DAP_F
{
    displayNameShort = "MH-80 DAP Ghost Hawk";
    displayName = "MH-80 DAP Ghost Hawk";
    editorSubcategory = "RTG_AIR_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "B_Helipilot_F";
    typicalCargo[] = {"B_Helipilot_F"};
    RTG_Vehicle_Gear_Rotary
};

class rtg_ghosthawk_dap_g : rtg_ghosthawk_dap
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "I_helipilot_F";
    typicalCargo[] = {"I_helipilot_F"};
};
