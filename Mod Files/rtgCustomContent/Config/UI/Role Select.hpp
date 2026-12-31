// RTG role selector, opened from the RTG Arsenal Box (rtg_fnc_openRoleSelect)
class RscText;
class RscFrame;
class RscListBox;
class RscStructuredText;
class RscButton;


class rtg_RoleSelectDialog
{
    idd = 9100;
    movingEnable = 0;
    enableSimulation = 1;
    onLoad = "uiNamespace setVariable ['rtg_RoleSelectDialog', _this select 0]";
    onUnload = "uiNamespace setVariable ['rtg_RoleSelectDialog', displayNull]";

    class controlsBackground
    {
        class Background: RscText
        {
            idc = -1;
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2)"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2)";
            w = "74 * pixelGrid * pixelW"; h = "60 * pixelGrid * pixelH";
            colorBackground[] = {0, 0, 0, 0.75};
        };
        class Title: RscText
        {
            idc = -1;
            text = "RTG Role Select";
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2) + 4 * pixelGrid * pixelW"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2)";
            w = "66 * pixelGrid * pixelW"; h = "4 * pixelGrid * pixelH";
        };
        class ListFrame: RscFrame
        {
            idc = -1;
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2) + 4 * pixelGrid * pixelW"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2) + 4 * pixelGrid * pixelH";
            w = "36 * pixelGrid * pixelW"; h = "54 * pixelGrid * pixelH";
        };
        class DescFrame: RscFrame
        {
            idc = -1;
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2) + 42 * pixelGrid * pixelW"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2) + 4 * pixelGrid * pixelH";
            w = "28 * pixelGrid * pixelW"; h = "54 * pixelGrid * pixelH";
        };
    };

    class controls
    {
        class RoleList: RscListBox
        {
            idc = 1500;
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2) + 5 * pixelGrid * pixelW"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2) + 5 * pixelGrid * pixelH";
            w = "34 * pixelGrid * pixelW"; h = "52 * pixelGrid * pixelH";
            onLBSelChanged = "_this call rtg_fnc_onRoleSelect";
            onLBDblClick = "call rtg_fnc_confirmRole";
        };
        class DescBox: RscStructuredText
        {
            idc = 1600;
            text = "Pick a role to see what it does.";
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2) + 43 * pixelGrid * pixelW"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2) + 5 * pixelGrid * pixelH";
            w = "26 * pixelGrid * pixelW"; h = "42 * pixelGrid * pixelH";
        };
        class SelectBtn: RscButton
        {
            idc = 1700;
            text = "Select Role";
            x = "(safeZoneX + (safeZoneW - 74 * pixelGrid * pixelW) / 2) + 49 * pixelGrid * pixelW"; y = "(safeZoneY + (safeZoneH - 60 * pixelGrid * pixelH) / 2) + 50 * pixelGrid * pixelH";
            w = "14 * pixelGrid * pixelW"; h = "5 * pixelGrid * pixelH";
            action = "call rtg_fnc_confirmRole";
        };
    };
};
