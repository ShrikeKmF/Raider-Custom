/*
    RTG_fnc_fxKeys: labels for the video settings (fx.* keys, docs/STAGES_2_3.md) on the settings page.
    Which keys exist and how many levels each has comes from the DLL (["get", ["fxKeys"]]), so a new key
    appears on the page, and can be forced by the server, with no change here. A line here only gives it
    a proper label: without one the page shows the key's name and "Off", "On" or "Level N".

    Each entry: [key, label, tooltip, names of the levels from 0 up]. Missing level names are filled in.
*/
[
    ["fx.smaa", "Anti-aliasing (SMAA)", "Smooths jagged edges in the new renderer's image.", ["Off", "On"]],
    ["fx.reversedDepth", "Reversed depth", "More depth precision at long range: no flickering surfaces far away.", ["Off", "On"]],
    ["fx.terrainToEdge", "Land drawn to the map edge", "Draws the terrain all the way to the edge of the map.", ["Off", "On"]]
]
