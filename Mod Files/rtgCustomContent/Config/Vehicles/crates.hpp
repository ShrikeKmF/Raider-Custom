class B_CargoNet_01_ammo_F;
class rtg_BasicSupply: B_CargoNet_01_ammo_F
{
	displayName = "Resupply Crate";
	editorCategory = "Raider_Tactical";
	scope = 2;
	ace_cargo_space = 12;
	mass = 100;
	dlc = "raiderTactical";
	// Clear Weapons
	class TransportWeapons {};

	// Clear Magazines
	class TransportMagazines {};

	// Clear Items
	class TransportItems {};

	// Clear Backpacks
	class TransportBackpacks {};
};

class Box_NATO_AmmoVeh_F;
class rtg_wheelsBox: Box_NATO_AmmoVeh_F
{
	displayName = "Wheels Crate";
	editorCategory = "Raider_Tactical";
	scope = 2;
	dlc = "raiderTactical";
	ace_cargo_space = 6;
	mass = 100;
	class ace_cargo
	{
		class Cargo
		{
			class ACE_Wheel
			{
				type = "ACE_Wheel"; 
				amount = 16;
			};
		};
	};
	// Clear Weapons
	class TransportWeapons {};

	// Clear Magazines
	class TransportMagazines {};

	// Clear Items
	class TransportItems {};

	// Clear Backpacks
	class TransportBackpacks {};
};
// RTG Arsenal Box: full ACE Arsenal (with the RTG default loadouts) and crate spawns
class Box_NATO_Equip_F;
class rtg_ArsenalBox: Box_NATO_Equip_F
{
	displayName = "RTG Arsenal Box";
	editorCategory = "Raider_Tactical";
	scope = 2;
	scopeCurator = 2;
	dlc = "raiderTactical";
	ace_dragging_canDrag = 0;
	ace_dragging_canCarry = 0;
	ace_cargo_canLoad = 0;

	class TransportWeapons {};
	class TransportMagazines {};
	class TransportItems {};
	class TransportBackpacks {};

	class UserActions
	{
		class rtg_openAceArsenal
		{
			displayName = "<t color='#ffff00'>Open ACE Arsenal</t>";
			displayNameDefault = "<t color='#ffff00'>Open ACE Arsenal</t>";
			priority = 10;
			radius = 10;
			position = "camera";
			showWindow = 1;
			hideOnUse = 1;
			onlyForPlayer = 1;
			shortcut = "";
			condition = "alive this";
			statement = "[this, player, true] call ace_arsenal_fnc_openBox;";
		};
		class rtg_spawnResupply: rtg_openAceArsenal
		{
			displayName = "<t color='#ffffff'>Spawn Resupply Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Resupply Crate</t>";
			priority = 1;
			statement = "[this, 'rtg_BasicSupply'] call rtg_fnc_spawnCrate;";
		};
		class rtg_spawnWheels: rtg_openAceArsenal
		{
			displayName = "<t color='#ffffff'>Spawn Wheels Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Wheels Crate</t>";
			priority = 0;
			statement = "[this, 'rtg_wheelsBox'] call rtg_fnc_spawnCrate;";
		};
	};
};
