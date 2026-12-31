// RTG prefab units, one per role on the Team Layouts/Equipment sheet.
// Each unit gets its role's kit from rtg_fnc_roleKit when it spawns
// (rtg_fnc_unitInit, run from Extended_InitPost_EventHandlers), so the kits
// live in one place. rtg_role must match a role name in rtg_fnc_roleData.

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

// CLASS, display name / role name, editor subcategory, map icon, medic (0/1)
#define RTG_UNIT(CLASS,ROLE,SUBCAT,ICON,MEDIC) \
    class rtg_b_##CLASS : rtg_b_soldier_base \
    { \
        scope = 2; \
        scopeCurator = 2; \
        displayName = ROLE; \
        rtg_role = ROLE; \
        editorSubcategory = SUBCAT; \
        icon = ICON; \
        attendant = MEDIC; \
    }; \
    class rtg_i_##CLASS : rtg_i_soldier_base \
    { \
        scope = 2; \
        scopeCurator = 2; \
        displayName = ROLE; \
        rtg_role = ROLE; \
        editorSubcategory = SUBCAT; \
        icon = ICON; \
        attendant = MEDIC; \
    };

// Infantry Section
RTG_UNIT(sc,"Section Commander","RTG_MEN_SECTION","iconManLeader",0)
RTG_UNIT(tl,"Team Leader","RTG_MEN_SECTION","iconManLeader",0)
RTG_UNIT(ar,"Autorifleman","RTG_MEN_SECTION","iconManMG",0)
RTG_UNIT(at,"Anti Tank","RTG_MEN_SECTION","iconManAT",0)
RTG_UNIT(medic,"Medic","RTG_MEN_SECTION","iconManMedic",1)
RTG_UNIT(ammobearer,"Ammo Bearer","RTG_MEN_SECTION","iconMan",0)

// Platoon HQ
RTG_UNIT(pltcmd,"Platoon Commander","RTG_MEN_PHQ","iconManOfficer",0)
RTG_UNIT(pltsgt,"Platoon SGT","RTG_MEN_PHQ","iconManLeader",0)
RTG_UNIT(pltmedic,"Platoon Medic","RTG_MEN_PHQ","iconManMedic",1)
RTG_UNIT(droneop,"Drone Operator","RTG_MEN_PHQ","iconMan",0)

// Firebrand
RTG_UNIT(pilot,"Pilot","RTG_MEN_FIREBRAND","iconMan",0)
