// RTG renderer: SQF side of the level 1 renderer (packages 4, 5, 10, 11, 12).
// Client side only. No CBA. Talks to rtg_renderer_x64.dll through callExtension.
class CfgPatches
{
    class rtg_renderer
    {
        name = "RTG Renderer";
        author = "Raider Tactical Group";
        units[] = {};
        weapons[] = {};
        requiredVersion = 2.18;
        requiredAddons[] = {"A3_Functions_F"};
    };
};

class CfgFunctions
{
    class RTG
    {
        class renderer
        {
            file = "\rtg_renderer\functions";
            class init { postInit = 1; };
            class ext {};
            class set {};
            class frame {};
            class slowTick {};
            class shutdown {};
            class forced {};
            class forcedSend {};
            class mapVersion {};
            class isEncrypted {};
            class mapScan {};
            class mapScanStep {};
            class scanTile {};
            class events {};
            class assetTrial {};
            class ovd {};
            class fxKeys {};
            class settings {};
            class settingsLoad {};
            class status {};
        };
    };
};

// The server sends forced settings with remoteExec (fn_forced.sqf); the function itself checks that the
// sender is the server. This entry only helps missions without a CfgRemoteExec of their own: a mission
// that defines one in description.ext replaces this, and must list the function itself (addon/README.md).
class CfgRemoteExec
{
    class Functions
    {
        class RTG_fnc_forced { allowedTargets = 0; };
    };
};

// The settings page. Its controls are made in fn_settingsLoad.sqf with ctrlCreate from the game's own
// control classes, so this addon needs no UI base classes of its own (and no A3_Ui_F dependency).
class RTG_RscSettings
{
    idd = 86700;
    movingEnable = 0;
    enableSimulation = 1;
    onLoad = "_this call RTG_fnc_settingsLoad;";
    class controlsBackground {};
    class controls {};
};
