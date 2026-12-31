// Event Handler that execicutes scripts after the init has been called
// See arma 3 mission loading for when post init is called

// Runs scripts after init has completed
class Extended_PostInit_EventHandlers
{
    class rtgsst_main
    {
        clientInit = "call rtgsst_fnc_seekerInit";
    };
    class RTG_Zen_Supply
    {
        clientInit = "call rtg_fnc_zenSupplyModules";
    };
    class RTG_Resupply
    {
        clientInit = "call rtg_fnc_resupplyInit";
    };
    class RTG_Uncon_Icon
    {
        init = "[] spawn { waitUntil {!isNull player}; [player] call rtg_fnc_unconIcon; };";
    };
};

// Runs when each vehicle is initialized
class Extended_InitPost_EventHandlers
{
    class AllVehicles
    {
        class CrewInImmobile
        {
            init = "(_this select 0) allowCrewInImmobile true;";
        };
    };
};

// Runs when each unit is created, before Eden attributes and the init box,
// so a loadout set in the editor or init box still wins
class Extended_Init_EventHandlers
{
    // RTG prefab units take their Role Arsenal role and kit
    class rtg_b_soldier_base
    {
        class RTG_RoleKit
        {
            init = "_this call rtg_fnc_unitInit;";
        };
    };
    class rtg_i_soldier_base
    {
        class RTG_RoleKit
        {
            init = "_this call rtg_fnc_unitInit;";
        };
    };
};
