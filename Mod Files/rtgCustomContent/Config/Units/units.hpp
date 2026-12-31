// RTG prefab units, one per role on the Team Layouts/Equipment sheet.
// Each unit gets its Role Arsenal role and default kit when it spawns
// (rtg_fnc_unitInit, run from Extended_Init_EventHandlers), so the kits live
// in one place (RoleArsenal/data/kits.sqf). rtg_role is the role id in
// RoleArsenal/config.hpp (RTGRA >> Roles); the display name is the role's name.

class B_Soldier_F;
class I_soldier_F;

#define RTG_UNIT_BASE_GEAR \
    weapons[] = {"Throw","Put"}; \
    respawnWeapons[] = {"Throw","Put"}; \
    magazines[] = {}; \
    respawnMagazines[] = {}; \
    items[] = {}; \
    respawnItems[] = {}; \
    linkedItems[] = {}; \
    respawnLinkedItems[] = {}; \
    backpack = "";

class rtg_b_soldier_base : B_Soldier_F
{
    scope = 1;
    scopeCurator = 0;
    author = "Shrike";
    side = WEST;
    faction = "Raider_Tactical_F";
    rtg_role = "";
    RTG_UNIT_BASE_GEAR
};

class rtg_i_soldier_base : I_soldier_F
{
    scope = 1;
    scopeCurator = 0;
    author = "Shrike";
    side = RESISTANCE;
    faction = "Raider_Tactical_G_F";
    rtg_role = "";
    RTG_UNIT_BASE_GEAR
};

// CLASS, Role Arsenal role id, display name, editor subcategory, map icon, medic (0/1)
#define RTG_UNIT(CLASS,ROLEID,NAME,SUBCAT,ICON,MEDIC) \
    class rtg_b_##CLASS : rtg_b_soldier_base \
    { \
        scope = 2; \
        scopeCurator = 2; \
        displayName = NAME; \
        rtg_role = ROLEID; \
        editorSubcategory = SUBCAT; \
        icon = ICON; \
        attendant = MEDIC; \
    }; \
    class rtg_i_##CLASS : rtg_i_soldier_base \
    { \
        scope = 2; \
        scopeCurator = 2; \
        displayName = NAME; \
        rtg_role = ROLEID; \
        editorSubcategory = SUBCAT; \
        icon = ICON; \
        attendant = MEDIC; \
    };

// Infantry Section
RTG_UNIT(sc,"SC","Section Commander","RTG_MEN_SECTION","iconManLeader",0)
RTG_UNIT(tl,"TL","Team Leader","RTG_MEN_SECTION","iconManLeader",0)
RTG_UNIT(ar,"AR","Autorifleman","RTG_MEN_SECTION","iconManMG",0)
RTG_UNIT(at,"MAT","Anti Tank","RTG_MEN_SECTION","iconManAT",0)
RTG_UNIT(medic,"MED","Medic","RTG_MEN_SECTION","iconManMedic",1)
RTG_UNIT(ammobearer,"AB","Ammo Bearer","RTG_MEN_SECTION","iconMan",0)

// Platoon HQ
RTG_UNIT(pltcmd,"PC","Platoon Commander","RTG_MEN_PHQ","iconManOfficer",0)
RTG_UNIT(pltsgt,"PSG","Platoon SGT","RTG_MEN_PHQ","iconManLeader",0)
RTG_UNIT(pltmedic,"PMED","Platoon Medic","RTG_MEN_PHQ","iconManMedic",1)
RTG_UNIT(droneop,"UAV","Drone Operator","RTG_MEN_PHQ","iconMan",0)

// Firebrand
RTG_UNIT(pilot,"PIL","Pilot","RTG_MEN_FIREBRAND","iconMan",0)

// Vehicle crew
RTG_UNIT(crewman,"CRW","Crewman","RTG_MEN_CREW","iconMan",0)
