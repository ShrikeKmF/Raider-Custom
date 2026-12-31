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
// RTG resupply crate: limited networked resupplies (ACE interact "Resupply"), carry/drag, loads in ACE cargo
class Box_NATO_Ammo_F;
class rtg_resupplyCrate: Box_NATO_Ammo_F
{
	displayName = "RTG Resupply Crate";
	editorCategory = "Raider_Tactical";
	scope = 2;
	scopeCurator = 2;
	dlc = "raiderTactical";
	rtg_resupplyUses = 6;
	rtg_resupplyTime = 20;
	ace_cargo_size = 1;
	ace_cargo_canLoad = 1;
	ace_dragging_canDrag = 1;
	ace_dragging_canCarry = 1;
	class TransportWeapons {};
	class TransportMagazines {};
	class TransportItems {};
	class TransportBackpacks {};
};
// RTG Arsenal Box: RTG Role Arsenal on ACE interact (see RoleArsenal/config.hpp), plus crate spawns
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
		class rtg_spawnSectionAmmo
		{
			displayName = "<t color='#ffffff'>Spawn Section Ammo Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Section Ammo Crate</t>";
			priority = 5;
			radius = 10;
			position = "camera";
			showWindow = 1;
			hideOnUse = 1;
			onlyForPlayer = 1;
			shortcut = "";
			condition = "alive this";
			statement = "[objNull, 'SectionAmmo', getPos this] call rtg_fnc_createSupplyBox;";
		};
		class rtg_spawnHeavyAmmo: rtg_spawnSectionAmmo
		{
			displayName = "<t color='#ffffff'>Spawn Heavy Ammo Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Heavy Ammo Crate</t>";
			priority = 4;
			statement = "[objNull, 'HeavyAmmo', getPos this] call rtg_fnc_createSupplyBox;";
		};
		class rtg_spawnLaunchers: rtg_spawnSectionAmmo
		{
			displayName = "<t color='#ffffff'>Spawn Launcher Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Launcher Crate</t>";
			priority = 3;
			statement = "[objNull, 'Launchers', getPos this] call rtg_fnc_createSupplyBox;";
		};
		class rtg_spawnMedical: rtg_spawnSectionAmmo
		{
			displayName = "<t color='#ffffff'>Spawn Medical Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Medical Crate</t>";
			priority = 2;
			statement = "[objNull, 'Medical', getPos this] call rtg_fnc_createSupplyBox;";
		};
		class rtg_spawnWheels: rtg_spawnSectionAmmo
		{
			displayName = "<t color='#ffffff'>Spawn Wheels Crate</t>";
			displayNameDefault = "<t color='#ffffff'>Spawn Wheels Crate</t>";
			priority = 1;
			statement = "[objNull, 'Wheels', getPos this] call rtg_fnc_createSupplyBox;";
		};
	};
};
