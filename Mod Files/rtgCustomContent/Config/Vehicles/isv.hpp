// M1301 ISV: main RTG transport (Cosmic's M1301 Infantry Squad Vehicle mod)
// All variants, black paint by default (the mod's own COS_Black texture set).

class COS_M1301_Olive_F;
class rtg_isv : COS_M1301_Olive_F
{
    displayNameShort = "ISV";
    displayName = "ISV";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_g : rtg_isv
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_HGC_Olive_F;
class rtg_isv_hgc : COS_M1301_HGC_Olive_F
{
    displayNameShort = "ISV HGC";
    displayName = "ISV HGC";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_gun_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_hgc_g : rtg_isv_hgc
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_HGC5_Olive_F;
class rtg_isv_hgc5 : COS_M1301_HGC5_Olive_F
{
    displayNameShort = "ISV HGC (5 Seats)";
    displayName = "ISV HGC (5 Seats)";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_gun_black_co.paa","\m1301_isv\data\m1301_bed_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_hgc5_g : rtg_isv_hgc5
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_ISVU_Olive_F;
class rtg_isv_u : COS_M1301_ISVU_Olive_F
{
    displayNameShort = "ISV-U";
    displayName = "ISV-U";
    // Resupply crate in the back: networked uses, ACE interact "Resupply" (rtg_fnc_resupplyInit)
    rtg_resupplyUses = 10;
    rtg_resupplyTime = 20;
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_bed_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_u_g : rtg_isv_u
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_Ammo_Olive_F;
class rtg_isv_ammo : COS_M1301_Ammo_Olive_F
{
    displayNameShort = "ISV Ammo";
    displayName = "ISV Ammo";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_bed_black_co.paa","\m1301_isv\data\m1301_amo_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_ammo_g : rtg_isv_ammo
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_Repair_Olive_F;
class rtg_isv_repair : COS_M1301_Repair_Olive_F
{
    displayNameShort = "ISV Repair";
    displayName = "ISV Repair";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_bed_black_co.paa","\m1301_isv\data\m1301_rep_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_repair_g : rtg_isv_repair
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_Fuel_Olive_F;
class rtg_isv_fuel : COS_M1301_Fuel_Olive_F
{
    displayNameShort = "ISV Fuel";
    displayName = "ISV Fuel";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_bed_black_co.paa","\m1301_isv\data\m1301_fue_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_fuel_g : rtg_isv_fuel
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_Laser_Olive_F;
class rtg_isv_laser : COS_M1301_Laser_Olive_F
{
    displayNameShort = "ISV Laser";
    displayName = "ISV Laser";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_las_black_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_laser_g : rtg_isv_laser
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};

class COS_M1301_Mortar_Olive_F;
class rtg_isv_mortar : COS_M1301_Mortar_Olive_F
{
    displayNameShort = "ISV Mortar";
    displayName = "ISV Mortar";
    editorSubcategory = "RTG_GROUND_ASSETS";
    author = "Shrike";
    scope = 2;
    scopeCurator = 2;
    side = WEST;
    faction = "Raider_Tactical_F";
    crew = "rtg_b_crewman";
    typicalCargo[] = {"rtg_b_crewman"};
    ace_cargo_space = 8;
    ace_cargo_hasCargo = 1;
    textureList[] = {"COS_Black", 1};
    hiddenSelectionsTextures[] = {"\m1301_isv\data\m1301_olive_ext_black_co.paa","\m1301_isv\data\m1301_olive_int_black_co.paa","\m1301_isv\data\m1301_olive_run_black_co.paa","\m1301_isv\data\m1301_bed_black_co.paa","\m1301_isv\data\m1301_mor_co.paa","\m1301_isv\data\m1301_whl_co.paa","\m1301_isv\data\m1301_net_black_co.paa"};
    RTG_Vehicle_Gear
};

class rtg_isv_mortar_g : rtg_isv_mortar
{
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    crew = "rtg_i_crewman";
    typicalCargo[] = {"rtg_i_crewman"};
};
