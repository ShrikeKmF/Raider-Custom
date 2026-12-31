// Event Handler that execicutes scripts after the init has been called
// See arma 3 mission loading for when post init is called

// Runs scripts after init has completed
class Extended_PostInit_EventHandlers
{
    class RTG_Uncon_Icon
    {
        init = "[] spawn { waitUntil {!isNull player}; [player] call rtg_fnc_unconIcon; };";
    };
    class RTG_Role_Arsenal
    {
        init = "call rtg_fnc_arsenalInit;";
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
    // RTG prefab units put on their role kit (again on respawn)
    class rtg_b_soldier_base
    {
        class RTG_RoleKit
        {
            init = "_this call rtg_fnc_unitInit;";
            onRespawn = 1;
        };
    };
    class rtg_i_soldier_base
    {
        class RTG_RoleKit
        {
            init = "_this call rtg_fnc_unitInit;";
            onRespawn = 1;
        };
    };
};
