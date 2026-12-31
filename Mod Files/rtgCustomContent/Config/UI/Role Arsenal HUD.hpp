// Role and camo shown at the top of the screen while the RTG arsenal is open.
// Included inside RscTitles (see Intro Video.hpp).
class rtg_RoleArsenalHUD
{
    idd = -1;
    duration = 1e+10;
    fadein = 0;
    fadeout = 0;
    movingEnable = 0;
    onLoad = "uiNamespace setVariable ['rtg_RoleArsenalHUD', _this select 0]";
    onUnload = "uiNamespace setVariable ['rtg_RoleArsenalHUD', displayNull]";

    class controls
    {
        class RoleText: RscStructuredText
        {
            idc = 1801;
            text = "";
            x = "safeZoneX + (safeZoneW - 40 * pixelGrid * pixelW) / 2";
            y = "safeZoneY + 2 * pixelGrid * pixelH";
            w = "40 * pixelGrid * pixelW";
            h = "5 * pixelGrid * pixelH";
            colorText[] = {1, 1, 1, 1};
            shadow = 1;
        };
    };
};
