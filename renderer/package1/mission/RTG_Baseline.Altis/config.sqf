// Test settings. Change here, not in the scripts. Keep them the same on every PC.
createHashMapFromArray [
    // Test spot for every PC: [x, y, facing in degrees], from the Eden position of a chosen hilltop.
    // Leave empty to use the player's position and facing, or the "Set test spot here" action.
    ["spot", []],

    // View distance stays fixed; only object distance changes between steps.
    ["viewDistance", 10000],
    ["ovdSteps", [800, 1500, 3000, 6000, 10000]],

    // Bench: per step, wait then measure. Five runs, median taken later.
    ["warmup", 10],
    ["measure", 30],
    ["reps", 5],
    ["battleGroupsPerSide", 12],
    ["battleGroupSize", 8],
    ["battleDistance", 1200],

    // Distant-unit test: 300 units plus fortifications, in a cone in front of the camera.
    ["visInfantry", 240],
    ["visVehicles", 60],
    ["visStatics", 60],
    ["visMinDist", 300],
    ["visMaxDist", 6000],
    ["visHalfAngle", 20],

    // AI sight: a spotter watches standing enemies at these distances.
    ["sightDistances", [300, 600, 900, 1200, 1500, 2000]],
    ["sightReps", 3],
    ["sightTime", 60],

    // Bullet hits: shots fired at a vehicle this far from the camera.
    ["bulletDistances", [500, 1000, 2000, 3000, 5000]],
    ["bulletShots", 5],

    // Sensors (experimental): an AA vehicle at the spot, running tanks at these distances.
    ["sensorDistances", [1000, 2000, 3000, 4000]],
    ["sensorTime", 20]
]
