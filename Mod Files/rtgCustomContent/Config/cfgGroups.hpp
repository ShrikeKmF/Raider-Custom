// RTG prefab groups for Eden and Zeus, from the Team Layouts/Equipment sheet.
// A section is two fire teams: Blue (Section Commander, Autorifleman, Anti Tank,
// Medic) and Red (Team Leader, Autorifleman, Anti Tank, Ammo Bearer).
// Vehicle groups spawn with their config crew: RTG Ammo Bearers in the ISVs,
// RTG Pilots in the Ghost Hawks.

class CfgGroups
{
    class West
    {
        class Raider_Tactical_F
        {
            name = "[RTG] Raider Tactical Group";
            class rtg_infantry
            {
                name = "Infantry";
                class rtg_fireteam_blue
                {
                    name = "Fire Team (Blue)";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_inf.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_b_sc";
                        rank = "SERGEANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 1;
                        vehicle = "rtg_b_ar";
                        rank = "CORPORAL";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 1;
                        vehicle = "rtg_b_at";
                        rank = "PRIVATE";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 1;
                        vehicle = "rtg_b_medic";
                        rank = "PRIVATE";
                        position[] = {-10,-10,0};
                    };
                };
                class rtg_fireteam_red
                {
                    name = "Fire Team (Red)";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_inf.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_b_tl";
                        rank = "CORPORAL";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 1;
                        vehicle = "rtg_b_ar";
                        rank = "PRIVATE";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 1;
                        vehicle = "rtg_b_at";
                        rank = "PRIVATE";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 1;
                        vehicle = "rtg_b_ammobearer";
                        rank = "PRIVATE";
                        position[] = {-10,-10,0};
                    };
                };
                class rtg_section
                {
                    name = "Infantry Section";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_inf.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_b_sc";
                        rank = "SERGEANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 1;
                        vehicle = "rtg_b_tl";
                        rank = "CORPORAL";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 1;
                        vehicle = "rtg_b_ar";
                        rank = "CORPORAL";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 1;
                        vehicle = "rtg_b_at";
                        rank = "PRIVATE";
                        position[] = {-10,-10,0};
                    };
                    class Unit4
                    {
                        side = 1;
                        vehicle = "rtg_b_medic";
                        rank = "PRIVATE";
                        position[] = {10,-10,0};
                    };
                    class Unit5
                    {
                        side = 1;
                        vehicle = "rtg_b_ar";
                        rank = "PRIVATE";
                        position[] = {-15,-15,0};
                    };
                    class Unit6
                    {
                        side = 1;
                        vehicle = "rtg_b_at";
                        rank = "PRIVATE";
                        position[] = {15,-15,0};
                    };
                    class Unit7
                    {
                        side = 1;
                        vehicle = "rtg_b_ammobearer";
                        rank = "PRIVATE";
                        position[] = {-20,-20,0};
                    };
                };
                class rtg_phq
                {
                    name = "Platoon HQ";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_hq.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_b_pltcmd";
                        rank = "LIEUTENANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 1;
                        vehicle = "rtg_b_droneop";
                        rank = "CORPORAL";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 1;
                        vehicle = "rtg_b_pltsgt";
                        rank = "SERGEANT";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 1;
                        vehicle = "rtg_b_pltmedic";
                        rank = "CORPORAL";
                        position[] = {-10,-10,0};
                    };
                };
            };
            class rtg_motorized
            {
                name = "Motorized";
                class rtg_isv_patrol
                {
                    name = "ISV Patrol (2x ISV HGC)";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_motor_inf.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_isv_hgc";
                        rank = "SERGEANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 1;
                        vehicle = "rtg_isv_hgc";
                        rank = "CORPORAL";
                        position[] = {0,-20,0};
                    };
                };
            };
            class rtg_air
            {
                name = "Air (Firebrand)";
                class rtg_firebrand_ghosthawk
                {
                    name = "Firebrand UH-80 Ghost Hawk";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_air.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_ghosthawk";
                        rank = "LIEUTENANT";
                        position[] = {0,0,0};
                    };
                };
                class rtg_firebrand_dap
                {
                    name = "Firebrand MH-80 DAP";
                    side = 1;
                    faction = "Raider_Tactical_F";
                    icon = "\A3\ui_f\data\map\markers\nato\b_air.paa";
                    class Unit0
                    {
                        side = 1;
                        vehicle = "rtg_ghosthawk_dap";
                        rank = "LIEUTENANT";
                        position[] = {0,0,0};
                    };
                };
            };
        };
    };
    class Indep
    {
        class Raider_Tactical_G_F
        {
            name = "[RTG] Raider Tactical Group";
            class rtg_infantry
            {
                name = "Infantry";
                class rtg_fireteam_blue
                {
                    name = "Fire Team (Blue)";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_inf.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_i_sc";
                        rank = "SERGEANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 2;
                        vehicle = "rtg_i_ar";
                        rank = "CORPORAL";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 2;
                        vehicle = "rtg_i_at";
                        rank = "PRIVATE";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 2;
                        vehicle = "rtg_i_medic";
                        rank = "PRIVATE";
                        position[] = {-10,-10,0};
                    };
                };
                class rtg_fireteam_red
                {
                    name = "Fire Team (Red)";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_inf.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_i_tl";
                        rank = "CORPORAL";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 2;
                        vehicle = "rtg_i_ar";
                        rank = "PRIVATE";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 2;
                        vehicle = "rtg_i_at";
                        rank = "PRIVATE";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 2;
                        vehicle = "rtg_i_ammobearer";
                        rank = "PRIVATE";
                        position[] = {-10,-10,0};
                    };
                };
                class rtg_section
                {
                    name = "Infantry Section";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_inf.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_i_sc";
                        rank = "SERGEANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 2;
                        vehicle = "rtg_i_tl";
                        rank = "CORPORAL";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 2;
                        vehicle = "rtg_i_ar";
                        rank = "CORPORAL";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 2;
                        vehicle = "rtg_i_at";
                        rank = "PRIVATE";
                        position[] = {-10,-10,0};
                    };
                    class Unit4
                    {
                        side = 2;
                        vehicle = "rtg_i_medic";
                        rank = "PRIVATE";
                        position[] = {10,-10,0};
                    };
                    class Unit5
                    {
                        side = 2;
                        vehicle = "rtg_i_ar";
                        rank = "PRIVATE";
                        position[] = {-15,-15,0};
                    };
                    class Unit6
                    {
                        side = 2;
                        vehicle = "rtg_i_at";
                        rank = "PRIVATE";
                        position[] = {15,-15,0};
                    };
                    class Unit7
                    {
                        side = 2;
                        vehicle = "rtg_i_ammobearer";
                        rank = "PRIVATE";
                        position[] = {-20,-20,0};
                    };
                };
                class rtg_phq
                {
                    name = "Platoon HQ";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_hq.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_i_pltcmd";
                        rank = "LIEUTENANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 2;
                        vehicle = "rtg_i_droneop";
                        rank = "CORPORAL";
                        position[] = {-5,-5,0};
                    };
                    class Unit2
                    {
                        side = 2;
                        vehicle = "rtg_i_pltsgt";
                        rank = "SERGEANT";
                        position[] = {5,-5,0};
                    };
                    class Unit3
                    {
                        side = 2;
                        vehicle = "rtg_i_pltmedic";
                        rank = "CORPORAL";
                        position[] = {-10,-10,0};
                    };
                };
            };
            class rtg_motorized
            {
                name = "Motorized";
                class rtg_isv_patrol
                {
                    name = "ISV Patrol (2x ISV HGC)";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_motor_inf.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_isv_hgc_g";
                        rank = "SERGEANT";
                        position[] = {0,0,0};
                    };
                    class Unit1
                    {
                        side = 2;
                        vehicle = "rtg_isv_hgc_g";
                        rank = "CORPORAL";
                        position[] = {0,-20,0};
                    };
                };
            };
            class rtg_air
            {
                name = "Air (Firebrand)";
                class rtg_firebrand_ghosthawk
                {
                    name = "Firebrand UH-80 Ghost Hawk";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_air.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_ghosthawk_g";
                        rank = "LIEUTENANT";
                        position[] = {0,0,0};
                    };
                };
                class rtg_firebrand_dap
                {
                    name = "Firebrand MH-80 DAP";
                    side = 2;
                    faction = "Raider_Tactical_G_F";
                    icon = "\A3\ui_f\data\map\markers\nato\n_air.paa";
                    class Unit0
                    {
                        side = 2;
                        vehicle = "rtg_ghosthawk_dap_g";
                        rank = "LIEUTENANT";
                        position[] = {0,0,0};
                    };
                };
            };
        };
    };
};
