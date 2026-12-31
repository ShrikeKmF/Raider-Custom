/*
	RTG Role Arsenal - ITEM LISTS (included inside class RTGRA by config.hpp). Modset V6.1.
	Patterns: exact classname, "*" = any text, "-pattern" removes matches from that list.
*/
	// Only shown when a role's ItemGroup lists them (radios, radio bags, UAV gear, drones, medical packs)
	listedOnly[] = {
		"TFAR_rt1523g*","TFAR_anprc155*","TFAR_mr3000*","rtg_ANPRC155*","*UavTerminal*","*UAV*","GX_DEPLOYABLE_*",
		"RTG_MedicalBackpack_*","MCC_OGL_*","MCC_*_OGL_*","GX_1RND_DRONE40_*"
	};
	fictionalWeapons[] = {
		"arifle_MX*","arifle_Katiba*","arifle_CTAR*","arifle_ARX*","arifle_SDAR*","hgun_PDW2000*",
		"srifle_DMR_04*","srifle_DMR_05*","launch_*_Titan*"
	};
	tabbedExtra[] = {};
	banned[] = {};
	sidearmExclude[] = {
		"ACE_VMM3","ACE_VMH3","ACE_Flashlight_Maglite*","rhs_weap_M320","hgun_esd_*","hgun_Pistol_Signal_F"
	};
	class ListNotes {};

	// ------------------------------------------------------------------ GEAR WHITELIST
	// Uniforms, helmets, vests, backpacks, facewear and NVGs: only what matches here reaches the arsenal
	// (everyone). Anything a default kit uses is always allowed.
	class Gear {
		class uniform  { note = "BLACK JACK"; items[] = { "BJ_*" }; };
		class headgear { note = "MIG helmets"; items[] = { "MIG_*" }; };
		class vest     { note = "MIG vests"; items[] = { "MIG_*" }; };
		class backpack { note = "vanilla packs; radio and medical packs come from role groups";
			items[] = { "B_AssaultPack_*","B_Kitbag_*","B_FieldPack_*","B_Carryall_*","B_LegStrapBag_*","-*_UAV_*" }; };
		class goggles  { note = "vanilla facewear, RTG armbands"; items[] = { "G_*","rtg_Armband_*" }; };
		class nvg      { note = "RTG and MIG NVGs, RTG armbands (NVG slot)"; items[] = { "rtg_pvs_*","rtg_gpnvg_*","MIG_PVS*","MIG_GPNVG*","NVGoggles","rtg_Armband_*" }; };
	};

	// ------------------------------------------------------------------ ITEM GROUPS
	class ItemGroups {
		class COMMON { items[] = {
			"ItemMap","ItemCompass","ItemWatch","ItemGPS",
			"ACE_microDAGR","TFAR_anprc152","TFAR_rf7800str","ACE_MapTools",
			"ACE_CableTie","ACE_EarPlugs","ACE_EntrenchingTool","ACE_Flashlight_XL50",
			"ACE_IR_Strobe_Item","ACE_SpraypaintGreen","ACE_SpraypaintRed","ACE_SpraypaintBlue",
			"ACE_SpraypaintBlack","ACE_RangeCard","ACE_Kestrel4500","ACE_UAVBattery",
			"ToolKit","MineDetector","ACE_Fortify","Binocular",
			"ACE_Vector","ACE_VectorDay","Rangefinder","MIG_FBINO_*",
			"rhs_mag_m67","HandGrenade","MiniGrenade","ACE_M84",
			"SmokeShell","SmokeShellRed","SmokeShellGreen","SmokeShellBlue",
			"SmokeShellYellow","SmokeShellPurple","SmokeShellOrange","rhs_mag_an_m8hc",
			"rhs_mag_m18_green","rhs_mag_m18_purple","rhs_mag_m18_red","rhs_mag_m18_yellow",
			"ACE_Chemlight_HiRed","ACE_Chemlight_HiGreen","ACE_Chemlight_HiBlue","ACE_Chemlight_IR",
			"Chemlight_green","Chemlight_red","B_IR_Grenade","rtg_30rnd_556_45",
			"rhs_mag_30Rnd_556x45_M855A1_PMAG","rhs_mag_30Rnd_556x45_Mk318_PMAG","rhs_mag_30Rnd_556x45_Mk262_PMAG"
		}; };
		class IFAK { note = "KAT IFAK level"; items[] = {
			"ACE_elasticBandage","ACE_packingBandage","ACE_fieldDressing","ACE_quikclot",
			"ACE_tourniquet","ACE_splint","ACE_morphine","ACE_epinephrine",
			"kat_chestSeal","kat_guedel","kat_Painkiller","kat_IFAK_Magazine",
			"kat_IFAK","kat_eyecovers","kat_eyecovers_right","kat_handWarmer",
			"kat_gasmaskFilter","kat_m8paper","kat_atnaa"
		}; };
		class MEDIC { note = "full KAT / ACE advanced medical, medical backpacks"; items[] = {
			"ACE_adenosine","ACE_bloodIV","ACE_bloodIV_500","ACE_bloodIV_250",
			"ACE_plasmaIV","ACE_plasmaIV_500","ACE_plasmaIV_250","ACE_salineIV",
			"ACE_salineIV_500","ACE_salineIV_250","ACE_surgicalKit","ACE_personalAidKit",
			"ACE_suture","ACE_bodyBag","kat_AFAK_Magazine","kat_MFAK_Magazine",
			"kat_AED","kat_X_AED","kat_BPCuff","kat_BVM",
			"kat_pocketBVM","kat_Pulseoximeter","kat_stethoscope","kat_accuvac",
			"kat_suction","kat_larynx","kat_nasal","kat_ncdKit",
			"kat_aatKit","kat_IO_FAST","kat_IV_16","kat_TXA",
			"kat_EACA","kat_amiodarone","kat_atropine","kat_dexamethasone",
			"kat_epinephrineIV","kat_etomidate","kat_fentanyl","kat_flumazenil",
			"kat_ketamine","kat_lidocaine","kat_lorazepam","kat_nalbuphine",
			"kat_naloxone","kat_nitroglycerin","kat_norepinephrine","kat_phenylephrine",
			"kat_phenylephrineAuto","kat_Penthrox","kat_Caffeine","kat_Carbonate",
			"KAT_Eyewasher","kat_Bubble_Wrap","kat_coag_sense","kat_ultrasound",
			"kat_fluidWarmer","kat_reboa","kat_clamp","kat_plate",
			"kat_retractor","kat_scalpel","kat_sealant","kat_vacuum",
			"kat_oxygenTank_150","kat_oxygenTank_300","kat_personal_oxygen","kat_CarryStretcherBag",
			"kat_decon_kit","kat_crossPanel","RTG_MedicalBackpack_*","kat_Armband_Red_Cross_Item"
		}; };
		class RIFLES { note = "MCC 5.56 carbines (Modern Combat Carbines)"; items[] = {
			"MCC_M4A1_556_SMR_145_BLK_CTR","MCC_M4A1_556_SMR_115_BLK_CTR","MCC_M4A1_556_SMR_9_BLK_CTR",
			"MCC_M4A1_556_Troy_145_BLK_CTR","MCC_M4A1_556_Troy_16_BLK_CTR","MCC_M4A1_556_Troy_115_BLK_CTR",
			"MCC_M4A1_556_Troy_9_BLK_CTR","MCC_M4A1_556_Aero_145_BLK_CTR","MCC_M4A1_556_Aero_16_BLK_CTR",
			"MCC_M4A1_556_Aero_105_BLK_CTR","MCC_M4A1_556_Aero_85_BLK_CTR","MCC_M4A1_556_NFM_145_BLK_CTR",
			"MCC_M4A1_556_NFM_115_BLK_CTR","MCC_M4A1_556_NFM_10_BLK_CTR","MCC_M4A1_556_MFR_145_BLK_CTR",
			"MCC_M4A1_556_MFR_16_BLK_CTR","MCC_M4A1_556_MFR_125_BLK_CTR","MCC_M4A1_556_MFR_105_BLK_CTR",
			"MCC_M4A1_556_MFR_145_BLK_Bravo","MCC_M4A1_556_MFR_16_BLK_Bravo","MCC_M4A1_556_MFR_125_BLK_Bravo",
			"MCC_M4A1_556_MFR_105_BLK_Bravo","MCC_M4A1_556_MFR_145_BLK_SLK","MCC_M4A1_556_MFR_16_BLK_SLK",
			"MCC_M4A1_556_MFR_125_BLK_SLK","MCC_M4A1_556_MFR_105_BLK_SLK","MCC_M4A1_556_RAS_145_CTR",
			"MCC_MK18_556_RAS_103_CTR","MCC_M4A1_556_USGI_145_CTR","MCC_MK18_FS_556_RAS_103_CTR",
			"MCC_M4A1_556_BII_145_CTR","MCC_MK18_556_BII_103_CTR","MCC_M4A1_556_FSP_145_CTR",
			"MCC_SUREFIRE_ICAR_556_BLK_STR","MCC_HK433_145_STD_BLK_556","MCC_HK433_145_STD_FDE_556",
			"MCC_HK433_145_CTR_FDE_556","MCC_HK433_145_HK_FDE_556","MCC_HK433_11_STD_BLK_556",
			"MCC_HK433_11_STD_FDE_556","MCC_HK433_11_CTR_FDE_556","MCC_HK433_11_HK_FDE_556",
			"MCC_HK433_16_STD_BLK_556","MCC_HK433_16_STD_FDE_556","MCC_HK433_16_CTR_FDE_556",
			"MCC_HK433_16_HK_FDE_556","MCC_REC7_DI_556_GRY_CTR","MCC_KS1_BLK_CTR",
			"MCC_KS2_BLK_CTR","MCC_KS3_BLK_CTR","MCC_KS4_BLK_CTR",
			"MCC_SpearLT_16_556_BLK_MPLFS","MCC_SpearLT_145_556_BLK_MPLFS","MCC_SpearLT_115_556_BLK_MPLFS",
			"MCC_SpearLT_9_556_BLK_MPLFS","MCC_RattlerLT_7_556_BLK_MPLFS","MCC_RattlerLT_6_556_BLK_MPLFS",
			"MCC_SpearLT_L143A2_556","MCC_HK416A8_556_11_BLK_HK","MCC_HK416A8_556_11_BLK_CTR",
			"MCC_HK416A8_556_11_BLK_Bravo","MCC_HK416A8_556_14_BLK_HK","MCC_HK416A8_556_14_BLK_CTR",
			"MCC_HK416A8_556_14_BLK_Bravo","MCC_HK416A8_556_16_BLK_HK","MCC_HK416A8_556_16_BLK_CTR",
			"MCC_HK416A8_556_16_BLK_Bravo","MCC_G95_KSK_556","MCC_G95KA1_556",
			"MCC_G95A1_556","MCC_SOLGW_556_115_BLK_TR","MCC_SOLGW_556_115_BLK_CTR",
			"MCC_SOLGW_556_115_BLK_Bravo","MCC_SOLGW_556_145_BLK_TR","MCC_SOLGW_556_145_BLK_CTR",
			"MCC_SOLGW_556_145_BLK_Bravo","MCC_LMT_MARSL_SPECWAR_556_BLK_SOPMOD","MCC_LMT_MARSL_8_556_BLK_SOPMOD",
			"MCC_LMT_MARSL_10_556_BLK_SOPMOD","MCC_LMT_MARSL_14_556_BLK_SOPMOD","MCC_LMT_MARSL_16_556_BLK_SOPMOD",
			"MCC_LMT_MARSL_R20_RAHE","MCC_LMT_MARSL_R20S_RAHE","MCC_LMT_MARSL_NZDF"
		}; };
		class GL { note = "M320 in the pistol slot (MCC rifles have no underbarrel GL)"; items[] = {
			"rhs_weap_M320","rhs_mag_M441_HE","rhs_mag_M433_HEDP","rhs_mag_M397_HET","rhs_mag_m713_Red","rhs_mag_m714_White",
			"rhs_mag_m715_Green","rhs_mag_m716_yellow","rhs_mag_m662_red","1Rnd_Smoke_Grenade_shell","1Rnd_SmokeRed_Grenade_shell",
			"1Rnd_SmokeGreen_Grenade_shell","ACE_40mm_Flare_ir","ACE_40mm_Flare_white","MBT_1Rnd_40mm_Breach"
		}; };
		class LEAD { items[] = { "ACE_PlottingBoard","ACE_wirecutter","rtg_laserDesignator_*","Laserbatteries" }; };
		class DESIGNATOR { items[] = { "rtg_laserDesignator_*","Laserbatteries" }; };
		class AUTORIFLE { note = "M249"; items[] = { "rhs_weap_m249","rhs_weap_m249_pip*","rhs_weap_m249_light_*","rhsusf_acc_saw_bipod","rhsusf_acc_saw_lw_bipod","rtg_200rnd_556_45" }; };
		class MAT { note = "MAAWS"; items[] = { "rhs_weap_maaws","rhs_optic_maaws","rhs_mag_maaws_HEAT","rhs_mag_maaws_HEDP","rhs_mag_maaws_HE" }; };
		class AMMO { note = "spare belts, 40 mm and AT rounds for the section"; items[] = {
			"rhsusf_100Rnd_556x45*","rhsusf_200Rnd_556x45*","rhsusf_200rnd_556x45*","rtg_200rnd_556_45","-*_blank",
			"rhs_mag_maaws_*","rhs_mag_M441_HE","rhs_mag_M433_HEDP","1Rnd_Smoke_Grenade_shell"
		}; };
		class DEMO { items[] = { "ACE_Clacker","ACE_M26_Clacker","ACE_DefusalKit","ACE_wirecutter","DemoCharge_Remote_Mag","SatchelCharge_Remote_Mag" }; };
		class BREACH { note = "Coxy's Breaching Tools, Breach - Rewrite charges and shock tube, Hard Entry saw"; items[] = {
			"MBT_Halligan","MBT_Sledge","MBT_Ram","MBT_Cutter","MBT_Torch","MBT_Cylinder","MBT_Saw","MBT_Drill","MBT_Recip","MBT_Ladder","HDE_Saw",
			"MBT_Thermite_Mag","MBT_Thermite_Auto_Mag","MBT_1Rnd_40mm_Breach","tsp_breach_*_mag","tsp_breach_shock","tsp_paperclip",
			"ACE_Clacker","ACE_M26_Clacker","ACE_wirecutter","DemoCharge_Remote_Mag"
		}; };
		class DRONES_LIGHT { note = "GX Black Hornet and Drone40 (Drone40 fires from the M320)"; items[] = {
			"GX_DEPLOYABLE_MAGAZINE_BLACKHORNET_UAV","GX_1RND_DRONE40_RECON_M203","GX_1RND_DRONE40_HE_M203",
			"GX_1RND_DRONE40_SMOKE_WHITE_M203","GX_1RND_DRONE40_SMOKE_RED_M203","GX_1RND_DRONE40_SMOKE_GREEN_M203",
			"GX_UAVBattery","B_UavTerminal"
		}; };
		class UAV { note = "GX Raven, vanilla small drones"; items[] = {
			"GX_DEPLOYABLE_MAGAZINE_RQ11B_UAV","B_UAV_01_backpack_F","B_UAV_06_backpack_F","B_UAV_06_medical_backpack_F","GX_UAVBattery","B_UavTerminal","ACE_UAVBattery"
		}; };
		class LR_RADIO { note = "RTG AN/PRC-155 radio packs"; items[] = { "rtg_ANPRC155*" }; };
		class PILOT { note = "flight helmets and coveralls"; items[] = { "H_PilotHelmetHeli_B","H_CrewHelmetHeli_B","H_PilotHelmetFighter_B","U_B_HeliPilotCoveralls","U_B_PilotCoveralls","ACE_NVG_Wide*" }; };
		class CREW { note = "vehicle crew helmets (RHS CVC, vanilla)"; items[] = { "rhsusf_cvc_*","H_HelmetCrew_B","H_HelmetCrew_I","-*_ess" }; };
		class VEHICLE_TOOLS { items[] = { "ToolKit","ACE_wirecutter","ACE_EntrenchingTool" }; };
	};
