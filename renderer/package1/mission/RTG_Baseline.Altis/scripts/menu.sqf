// Action menu. Each test locks the menu until it ends.
private _idle = "!RTGB_busy";
player addAction ["<t color='#ffcc00'>Set test spot here (eye height and facing)</t>", {
    RTGB_spot = [eyePos player, getDir player];
    ["spot", RTGB_spot] call RTGB_fnc_log;
    hint "Test spot saved.";
}, nil, 10, false, true, "", _idle];
player addAction ["Bench: no units", { ["none"] spawn RTGB_fnc_bench }, nil, 9, false, true, "", _idle];
player addAction ["Bench: frozen units (AI off)", { ["frozen"] spawn RTGB_fnc_bench }, nil, 8, false, true, "", _idle];
player addAction ["Bench: idle units (AI off, still animated)", { ["idle"] spawn RTGB_fnc_bench }, nil, 7.5, false, true, "", _idle];
player addAction ["Bench: battle (AI on)", { ["battle"] spawn RTGB_fnc_bench }, nil, 7, false, true, "", _idle];
player addAction ["Bench: battle, units as features", { ["battle", true] spawn RTGB_fnc_bench }, nil, 6, false, true, "", _idle];
player addAction ["Bench quick: battle at 10 km only", { ["battle", false, [RTGB_cfg get "viewDistance"]] spawn RTGB_fnc_bench }, nil, 5.5, false, true, "", _idle];
player addAction ["Distant-unit visibility", { [] spawn RTGB_fnc_visibility }, nil, 5, false, true, "", _idle];
player addAction ["AI sight vs object distance", { [] spawn RTGB_fnc_sight }, nil, 4, false, true, "", _idle];
player addAction ["Bullet hits vs object distance", { [] spawn RTGB_fnc_bullets }, nil, 3, false, true, "", _idle];
player addAction ["Sensors vs object distance (experimental)", { [] spawn RTGB_fnc_sensors }, nil, 2, false, true, "", _idle];
player addAction ["Profiling build only: battle at 10 km with frame captures", {
    ["battle", false, [RTGB_cfg get "viewDistance"], true] spawn RTGB_fnc_bench;
}, nil, 1.5, false, true, "", _idle];
player addAction ["Log current settings", {
    ["settings", call RTGB_fnc_settings] call RTGB_fnc_log;
    hint "Settings written to the RPT file.";
}, nil, 1, false, true, "", _idle];
player addAction ["<t color='#ff6666'>Reset (if a test got stuck)</t>", {
    call RTGB_fnc_clearBattle;
    false call RTGB_fnc_camera;
    RTGB_busy = false;
    hint "Reset. Units from a stuck visibility, sight, bullet or sensor test stay on the map: restart the mission to clear them.";
}, nil, 0, false, true, "", "RTGB_busy"];
