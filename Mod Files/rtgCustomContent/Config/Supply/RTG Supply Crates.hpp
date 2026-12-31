/*
	RTG resupply crates, config-driven (from the 17th Lib Utils resupply boxes).
	Spawned from the RTG Arsenal Box or a Zeus module by rtg_fnc_createSupplyBox:
	    [objNull, "SectionAmmo", getPos player] call rtg_fnc_createSupplyBox;
	Each class: boxClass, displayName, tooltip, icon, and {class, count} lists for backpacks, weapons,
	magazines and items. keepCargo = 1 keeps the box's own cargo (e.g. the ACE wheels) instead of clearing it.
*/
class RTGSupplyCrates
{
	class SectionAmmo
	{
		boxClass = "Box_NATO_Ammo_F";
		displayName = "Section Ammo Crate";
		tooltip = "Rifle mags, belts, 40 mm, grenades, pistol mags and demo for a section.";
		icon = "\A3\ui_f\data\map\vehicleicons\iconCrateAmmo_ca.paa";
		keepCargo = 0;
		backpacks[] = {};
		weapons[] = {};
		magazines[] = {{"rtg_30rnd_556_45", 40}, {"rhsusf_200Rnd_556x45_mixed_soft_pouch", 8}, {"rhs_mag_M441_HE", 20}, {"rhs_mag_M433_HEDP", 12}, {"1Rnd_Smoke_Grenade_shell", 12}, {"1Rnd_SmokeRed_Grenade_shell", 6}, {"1Rnd_SmokeGreen_Grenade_shell", 6}, {"rhs_mag_m67", 16}, {"SmokeShell", 16}, {"SmokeShellPurple", 8}, {"ACE_M84", 8}, {"rhsusf_mag_17Rnd_9x19_FMJ", 12}, {"DemoCharge_Remote_Mag", 4}};
		items[] = {};
	};
	class HeavyAmmo
	{
		boxClass = "Box_NATO_Wps_F";
		displayName = "Heavy Ammo Crate";
		tooltip = "Belts, rifle mags and MAAWS rounds.";
		icon = "\A3\ui_f\data\map\vehicleicons\iconCrateWpns_ca.paa";
		keepCargo = 0;
		backpacks[] = {};
		weapons[] = {};
		magazines[] = {{"rhsusf_200Rnd_556x45_mixed_soft_pouch", 12}, {"rtg_30rnd_556_45", 30}, {"rhs_mag_maaws_HEAT", 6}, {"rhs_mag_maaws_HEDP", 4}, {"rhs_mag_maaws_HE", 4}};
		items[] = {};
	};
	class Launchers
	{
		boxClass = "Box_NATO_WpsLaunch_F";
		displayName = "Launcher Crate";
		tooltip = "FIM-92J Stingers with missiles, and MAAWS rounds.";
		icon = "\A3\ui_f\data\map\vehicleicons\iconCrateLong_ca.paa";
		keepCargo = 0;
		backpacks[] = {};
		weapons[] = {{"rtgsst_weap_fim92j", 2}};
		magazines[] = {{"rtgsst_fim92j_mag", 4}, {"rhs_mag_maaws_HEAT", 4}};
		items[] = {};
	};
	class Medical
	{
		boxClass = "ACE_medicalSupplyCrate";
		displayName = "Medical Crate";
		tooltip = "KAT medical resupply for medics and the CCP.";
		icon = "\A3\ui_f\data\map\vehicleicons\iconCrate_ca.paa";
		keepCargo = 0;
		backpacks[] = {};
		weapons[] = {};
		magazines[] = {};
		items[] = {{"ACE_elasticBandage", 60}, {"ACE_packingBandage", 60}, {"ACE_quikclot", 40}, {"ACE_tourniquet", 12}, {"ACE_splint", 12}, {"ACE_morphine", 20}, {"ACE_epinephrine", 20}, {"ACE_adenosine", 10}, {"ACE_salineIV_500", 20}, {"ACE_bloodIV_500", 10}, {"ACE_plasmaIV_500", 10}, {"kat_chestSeal", 12}, {"kat_IV_16", 20}, {"kat_IO_FAST", 6}, {"kat_TXA", 10}, {"kat_fentanyl", 10}, {"kat_ketamine", 6}, {"kat_naloxone", 4}, {"kat_Painkiller", 10}, {"kat_guedel", 10}, {"kat_larynx", 6}, {"ACE_bodyBag", 10}};
	};
	class Wheels
	{
		boxClass = "rtg_wheelsBox";
		displayName = "Wheels Crate";
		tooltip = "16 spare wheels as ACE cargo.";
		icon = "\A3\ui_f\data\map\vehicleicons\iconCrateVeh_ca.paa";
		keepCargo = 1;
		backpacks[] = {};
		weapons[] = {};
		magazines[] = {};
		items[] = {};
	};
};
