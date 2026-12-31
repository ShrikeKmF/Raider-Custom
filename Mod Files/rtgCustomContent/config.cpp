/*
Raider Tacical Group Custom Content
rtgEquipment
Author: Shrike

Repo:
https://github.com/ShrikeKmF/Raider-Custom

Discord:
https://discord.gg/D55THJWxn4
*/

class CfgPatches {
    class rtgCustomContent {
        name = "[RTG] Custom Content";
        units[] = 
            {
                // Units
                "rtg_b_sc",
                "rtg_b_tl",
                "rtg_b_ar",
                "rtg_b_at",
                "rtg_b_medic",
                "rtg_b_ammobearer",
                "rtg_b_pltcmd",
                "rtg_b_pltsgt",
                "rtg_b_pltmedic",
                "rtg_b_droneop",
                "rtg_b_pilot",
                "rtg_b_crewman",
                "rtg_i_sc",
                "rtg_i_tl",
                "rtg_i_ar",
                "rtg_i_at",
                "rtg_i_medic",
                "rtg_i_ammobearer",
                "rtg_i_pltcmd",
                "rtg_i_pltsgt",
                "rtg_i_pltmedic",
                "rtg_i_droneop",
                "rtg_i_pilot",
                "rtg_i_crewman",
                // Editor Modules
                "rtgModuleAISkill", 
                "rtgModulePathing",
                // Vehicles
                "rtg_BasicSupply",
                "rtg_wheelsBox",
                "rtg_ArsenalBox",
                "rtg_resupplyCrate",
                "rtg_ghosthawk",
                "rtg_ghosthawk_g",
                "rtg_ghosthawk_dap",
                "rtg_ghosthawk_dap_g",
                "rtg_rush_ifv",
                "rtg_rush_ifv_g",
                "rtg_rush_mgs",
                "rtg_rush_mgs_g",
                "rtg_rush_cmd",
                "rtg_rush_cmd_g",
                "rtg_rush_aa",
                "rtg_rush_aa_g",
                "rtg_rush_apc",
                "rtg_rush_apc_g",
                "rtg_isv",
                "rtg_isv_g",
                "rtg_isv_hgc",
                "rtg_isv_hgc_g",
                "rtg_isv_hgc5",
                "rtg_isv_hgc5_g",
                "rtg_isv_u",
                "rtg_isv_u_g",
                "rtg_isv_ammo",
                "rtg_isv_ammo_g",
                "rtg_isv_repair",
                "rtg_isv_repair_g",
                "rtg_isv_fuel",
                "rtg_isv_fuel_g",
                "rtg_isv_laser",
                "rtg_isv_laser_g",
                "rtg_isv_mortar",
                "rtg_isv_mortar_g"
            };
        weapons[] = {};
        magazines[] = {};
        requiredVersion = "1.0";
        requiredAddons[] = { 
            "A3_Modules_F", 
            "A3_Weapons_F",
            // Modset V6.1 mods the RTG configs patch or inherit from
            "Weapons_F_JCA_IA",
            "JPC",
            "Ferro",
            "TYR",
            "GPNVG18",
            "BJ_Uniform",
            "BJ_Jeans",
            "BJ_Rugby",
            "BJ_Rugby_jeans_urban",
            "BJ_PCU",
            "BJ_Tshirt_G3",
            "BJ_Tshirt_Jeans_Urban",
            "ICM_XM7",
            "qav_marshall",
            "MPP_PISTOLS",
            "m1301_isv",
            "Armbands",
            "rhsusf_c_weapons",
            "rhs_c_weapons",
            "A3_Data_F",
            "A3_Functions_F",
            "A3_UiFonts_F",
            "A3_Data_F_Enoch_Loadorder",
            "A3_Ui_F",
            "a3_map_altis_scenes",
            "a3_map_vr_scenes",
            "a3_map_stratis_scenes",
            "ace_csw",
            // RTG Role Arsenal
            "cba_main",
            "ace_common",
            "ace_arsenal",
            "ace_interact_menu",
            // FIM-92J (port of SHR_FIM92J)
            "cba_xeh",
            "ace_missileguidance",
            "ace_frag",
            "ace_compat_rhs_usf3"
        };
        author = "Shrike";
        authors[] = {"Shrike"};
        authorUrl = "https://discord.gg/D55THJWxn4";
    };
};

// RTG Function library
// https://community.bistudio.com/wiki/Arma_3:_Functions_Library#Adding_a_Function

class CfgFunctions {
    #include "\rtgCustomContent\Config\RoleArsenal_cfgFunctions.hpp"
    #include "\rtgCustomContent\Config\FIM92J\functions.hpp"
    class RTG {
        tag = "RTG";
        class Resupply {
            file = "rtgCustomContent\functions\resupply";
            class resupply {};
            class resupplyStep {};
            class resupplyAnim {};
            class takeSupply {};
            class supplyUses {};
            class resupplyInit {};
            class resupplySound {};
        };
        class Functions {
            file = "rtgCustomContent\functions";

            class initPouch {};
            class useResupply {};
            class checkPouchUses {};
            class unconIcon {};
            class createSupplyBox {};
            class zenSupplyModules {};
            class unitInit {};
        };
    };
};


// File Includes
// Base
#include "\rtgCustomContent\Config\Base\cfgDefines.hpp"

// Character
#include "\rtgCustomContent\Config\Character\Ladder Speed.hpp"
#include "\rtgCustomContent\Config\Character\Sway Config.hpp"
#include "\rtgCustomContent\Config\Character\Weight Config.hpp"
#include "\rtgCustomContent\Config\Character\Stamina Config.hpp"
#include "\rtgCustomContent\Config\Character\cfgFaces.hpp"

// UI
#include "\rtgCustomContent\Config\UI\Main Menu Join Button.hpp"
#include "\rtgCustomContent\Config\UI\Map Markers.hpp"
#include "\rtgCustomContent\Config\UI\Intro Video.hpp"
// RTG Role Arsenal (port of the 17th Role Arsenal): class RTGRA
#include "\rtgCustomContent\RoleArsenal\config.hpp"

// General
#include "\rtgCustomContent\Config\Supply\RTG Supply Crates.hpp"
#include "\rtgCustomContent\Config\FIM92J\root.hpp"
#include "\rtgCustomContent\Config\cfgAmmo.hpp"
#include "\rtgCustomContent\Config\cfgMagazines.hpp"
#include "\rtgCustomContent\Config\cfgVehicles.hpp"
#include "\rtgCustomContent\Config\cfgWeapons.hpp"
#include "\rtgCustomContent\Config\Equipment\RTG Armbands Facewear.hpp"
#include "\rtgCustomContent\Config\CfgMagazineWells.hpp"
#include "\rtgCustomContent\Config\cfgFactionClasses.hpp"
#include "\rtgCustomContent\Config\cfgEditorSubcategories.hpp"
#include "\rtgCustomContent\Config\cfgEditorcategories.hpp"
#include "\rtgCustomContent\Config\cfgGroups.hpp"
#include "\rtgCustomContent\Config\postInit_EventHandlers.hpp"

// AI
#include "\rtgCustomContent\Config\AI\cfgBrains.hpp"

// ACEAX
#include "\rtgCustomContent\Config\ACEAX\XtdGearModels.hpp"