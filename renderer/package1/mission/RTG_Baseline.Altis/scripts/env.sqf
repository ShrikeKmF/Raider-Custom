// Same weather, time and wind for every step, so runs compare.
0 setOvercast 0;
0 setRain 0;
0 setFog 0;
0 setLightnings 0;
0 setWaves 0;
0 setGusts 0;
forceWeatherChange;
setWind [0, 0, true];
setDate [2035, 6, 24, 12, 0];
setTimeMultiplier 0.1;
enableEnvironment [false, false];
setViewDistance (RTGB_cfg get "viewDistance");
