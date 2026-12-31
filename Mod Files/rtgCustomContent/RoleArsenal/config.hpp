/*
	RTG Role Arsenal - CONFIG (class RTGRA). Ported from Shrike's 17th Role Arsenal (ra17 0.4.0).
	Policy, camo, quals, roles and elements live here. WHAT the arsenal offers lives in items.hpp.
	A mission can carry its own complete class RTGRA in description.ext to try a change without rebuilding.

	CLASSNAME PATTERNS (every list)
	  "rhs_weap_m4a1"   exact classname (case does not matter)
	  "rhs_weap_m4*"    * matches any text, anywhere in the pattern
	  "-*_usmc*"        a leading - removes matches from that list
	Compatible magazines are added automatically for every weapon listed; all attachments are offered and
	optics are capped by magnification (opticCapBase + quals).
*/

class RTGRA {
	version = "0.4.0-rtg1";

	// ------------------------------------------------------------------ POLICY
	opticCapBase          = 25;  // max optic magnification (RTG: no cap)
	excludeFictionalWeapons = 1; // drop the fictional 2035 vanilla guns from "*" patterns and sidearms
	allSidearms           = 1;   // every handgun in the modset, for every role (minus sidearmExclude)
	weightLimit           = 100; // lb
	weightLimitBlackfoot  = 100; // lb, roles with blackfoot = 1 (none in RTG)
	maxRifleMags          = 8;   // sheet: 8 primary mags
	maxBelts              = 4;   // sheet: Autorifleman 4
	maxMATRounds          = 4;   // sheet: Anti Tank 4 launcher rounds
	fullArsenal           = 1;   // "Full arsenal": 0 = off, 1 = admins / Zeus / Eden preview only, 2 = everyone
	restockTime           = 4;   // seconds for "Restock to kit" at the box
	maxMagRounds          = 30;  // magazines over 30 rounds are not offered (belts and boxes are kept). 0 = no limit
	slotLimits            = 0;   // 0 = every role open to everyone
	unmatchedElement      = "OPEN";
	debug                 = 0;

	#include "items.hpp"

	// ------------------------------------------------------------------ CAMO
	// Picked from the map (MapCamo). Force one in a mission: RTGRA_camo = "DES"; in description.ext.
	// RTG gear is camo-neutral by name, so no uniform filter (empty tokens); the camo shows on the banner
	// and picks "ROLE_CAMO" kits in kits.sqf when they exist.
	class Camo {
		class WDL { name = "Woodland"; colour = ""; tokens[] = {}; };
		class ARD { name = "Arid";     colour = ""; tokens[] = {}; };
		class DES { name = "Desert";   colour = ""; tokens[] = {}; };
		class TUN { name = "Tundra";   colour = ""; tokens[] = {}; };
		class ANY { name = "Any";      colour = ""; tokens[] = {}; };
	};
	class UniformColours {};
	// Map (worldName) -> camo, from the RTG mission arsenal's map list. Unknown maps use "default".
	class MapCamo {
		default = "WDL";
		VR = "ARD"; Stratis = "ARD"; Altis = "ARD"; Intro = "ARD"; Utes = "ARD"; Porto = "ARD"; Enoch = "ARD";
		Mountains_ACR = "ARD"; Bootcamp_ACR = "ARD"; ProvingGrounds_PMC = "ARD"; bala_murghab_summer = "ARD";
		UMB_Colombia = "WDL"; Sara = "WDL"; Sara_DBE1 = "WDL"; SaraLite = "WDL"; mehland = "WDL"; Chernarus = "WDL";
		Chernarus_Summer = "WDL"; Woodland_ACR = "WDL"; Tanoa = "WDL"; IslaPera = "WDL"; Malden = "WDL"; Gulfcoast = "WDL";
		rof_mok = "WDL"; vt7 = "WDL"; VTF_Korsac = "WDL"; brf_sumava = "WDL";
		swu_public_salman_map = "DES"; Takistan = "DES"; Zargabad = "DES"; cup_Zargabad_a3 = "DES"; Desert_E = "DES";
		Shapur_BAF = "DES"; tem_anizay = "DES"; lythium = "DES"; SefrouRamal = "DES"; Farabad = "DES"; NorthTakistan = "DES";
		Chernarus_Winter = "TUN"; bala_murghab_winter = "TUN"; go_map_fjord = "TUN"; VTF_Korsac_Winter = "TUN";
	};

	// ------------------------------------------------------------------ QUALS (none for RTG yet)
	class Quals {};

	// ------------------------------------------------------------------ ROLES (Team Layouts sheet)
	class Roles {
		class SC   { name = "Section Commander"; description = "Leads the section. M320, demo, light drones."; icon = "\A3\ui_f\data\map\vehicleicons\iconManLeader_ca.paa";    groups[] = {"COMMON","IFAK","RIFLES","LEAD","GL","DEMO","DRONES_LIGHT"}; };
		class TL   { name = "Team Leader";       description = "Leads a fire team. M320, demo, light drones."; icon = "\A3\ui_f\data\map\vehicleicons\iconManLeader_ca.paa";    groups[] = {"COMMON","IFAK","RIFLES","LEAD","GL","DEMO","DRONES_LIGHT"}; };
		class AR   { name = "Autorifleman";      description = "M249. Four belts."; icon = "\A3\ui_f\data\map\vehicleicons\iconManMG_ca.paa";        groups[] = {"COMMON","IFAK","AUTORIFLE"}; };
		class MAT  { name = "Anti Tank";         description = "MAAWS. Four rounds."; icon = "\A3\ui_f\data\map\vehicleicons\iconManAT_ca.paa";        groups[] = {"COMMON","IFAK","RIFLES","MAT"}; };
		class MED  { name = "Medic";             description = "Section medic. Full KAT medical."; icon = "\A3\ui_f\data\map\vehicleicons\iconManMedic_ca.paa";     groups[] = {"COMMON","IFAK","RIFLES","MEDIC"}; };
		class AB   { name = "Ammo Bearer";       description = "Spare belts, 40 mm and AT rounds. Section breacher: breaching tools and charges."; icon = "\A3\ui_f\data\map\vehicleicons\iconManExplosive_ca.paa"; groups[] = {"COMMON","IFAK","RIFLES","AMMO","BREACH"}; noAmmoLimit = 1; };
		class PC   { name = "Platoon Commander"; description = "Leads the platoon. Long-range radio, M320."; icon = "\A3\ui_f\data\map\vehicleicons\iconManOfficer_ca.paa";   groups[] = {"COMMON","IFAK","RIFLES","LEAD","GL","LR_RADIO"}; };
		class PSG  { name = "Platoon SGT";       description = "Platoon second in command. Long-range radio, M320."; icon = "\A3\ui_f\data\map\vehicleicons\iconManLeader_ca.paa";    groups[] = {"COMMON","IFAK","RIFLES","LEAD","GL","LR_RADIO"}; };
		class PMED { name = "Platoon Medic";     description = "Platoon medic. Full KAT medical."; icon = "\A3\ui_f\data\map\vehicleicons\iconManMedic_ca.paa";     groups[] = {"COMMON","IFAK","RIFLES","MEDIC"}; };
		class UAV  { name = "Drone Operator";    description = "Raven, Black Hornet and Drone40, UAV terminal."; icon = "\A3\ui_f\data\map\vehicleicons\iconMan_ca.paa";          groups[] = {"COMMON","IFAK","RIFLES","UAV","DRONES_LIGHT","DESIGNATOR"}; };
		class PIL  { name = "Pilot";             description = "Firebrand. Flight helmet, coveralls, compact carbine, long-range radio, toolkit."; icon = "\A3\ui_f\data\map\vehicleicons\iconMan_ca.paa"; groups[] = {"COMMON","IFAK","RIFLES","PILOT","LR_RADIO","VEHICLE_TOOLS"}; };
		class CRW  { name = "Crewman";           description = "Vehicle crew (ISV). Crew helmet, compact carbine, toolkit."; icon = "\A3\ui_f\data\map\vehicleicons\iconManEngineer_ca.paa"; groups[] = {"COMMON","IFAK","RIFLES","CREW","VEHICLE_TOOLS"}; };
	};

	// ------------------------------------------------------------------ ELEMENTS (only used when slotLimits = 1)
	class Elements {
		class OPEN {
			name = "Any group";
			callsigns[] = {};
			class Slots { SC=-1; TL=-1; AR=-1; MAT=-1; MED=-1; AB=-1; PC=-1; PSG=-1; PMED=-1; UAV=-1; PIL=-1; CRW=-1; };
		};
	};
};
