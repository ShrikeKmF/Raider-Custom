/*
    RTG_fnc_mapScanStep: one frame's share of the map walk started by fn_mapScan.sqf.
    Works until the time budget for this frame is used, then returns; state is kept in RTG_scan.

    Objects: the map is cut into 50 m square tiles. For each tile nearestTerrainObjects is asked for the
    circle around the tile (2D mode, unsorted) and inAreaArray keeps the objects inside the square.
    Four queries per tile give the class flag (vegetation, rock, building, other) without touching each
    object's config. Each query is its own unit of work, and so is each object sent: the time budget is
    tested between units, so one frame goes over it by at most one query. An object exactly on a tile
    edge may be sent twice; the DLL keeps one. Objects outside the map square are not scanned.
*/
private _s = RTG_scan;
private _deadline = diag_tickTime + (_s get "budget");
private _stateOnly = _s get "stateOnly";

// Sends what has been collected for "mapBatch". False when the DLL reported an error, or when a model
// in the batch is encrypted content (then nothing is sent and RTG_mapEncrypted is set).
// Model paths met for the first time are put to the DLL's check first ("mapCheck"); the object's DLC
// is checked with getAssetDLCInfo where the model is first met.
private _flush = {
    private _new = _s get "newModels";
    if (count _new > 0) then {
        private _verdict = "rtg_renderer" callExtension ["mapCheck", _new];
        _s set ["newModels", []];
        if ((_verdict select 0) != "ok") then {
            RTG_mapEncrypted = true;
            _s set ["verdict", _verdict select 0];
        };
    };
    if (RTG_mapEncrypted) exitWith {false};
    private _batch = _s get "batch";
    if (count _batch == 0) exitWith {true};
    private _result = "rtg_renderer" callExtension ["mapBatch", _batch];
    _s set ["batch", []];
    _s set ["batchChars", 0];
    _s set ["sent", (_s get "sent") + count _batch];
    (_result select 2) == 0
};

private _failed = false;
// At least one unit of work every frame (one query or one object, never a whole tile): diag_tickTime is
// a single-precision number of seconds, so after some hours of play it moves in steps bigger than the
// budget and the deadline test alone could stop the walk for good.
private _units = 0;
while {(_units == 0 || {diag_tickTime < _deadline}) && !_failed} do {
    _units = _units + 1;
    private _phase = _s get "phase";

    if (_phase == 0) then {
        private _queue = _s get "queue";
        private _pos = _s get "queuePos";
        if (_pos >= count _queue) then {
            // Next tile.
            private _index = _s get "tileIndex";
            private _side = _s get "tilesPerSide";
            if (_index >= _side * _side) exitWith {
                if (!(call _flush)) then {_failed = true};
                _s set ["phase", [1, 2] select _stateOnly];
            };
            // One query (or the list arithmetic) is one unit of work, so the deadline is tested between
            // them: a tile in thick jungle is spread over several frames, never done in one.
            private _size = _s get "tile";
            private _centre = [((_index % _side) + 0.5) * _size, ((floor (_index / _side)) + 0.5) * _size];
            private _radius = _size * 0.7072;
            // The square inside the query's circle, filtered by the engine, not by script.
            private _square = [_centre, _size / 2, _size / 2, 0, true];
            private _stage = _s get "stage";
            private _queue = [];
            private _tileDone = false;
            if (_stage == 0) then {
                private _all = (nearestTerrainObjects [_centre, [], _radius, false, true]) inAreaArray _square;
                if (_stateOnly) then {
                    _queue = (_all select {isObjectHidden _x || {damage _x >= 1}}) apply {[_x, 0]};
                    _tileDone = true;
                } else {
                    if (count _all == 0) then {_tileDone = true} else {_s set ["all", _all]};
                };
            };
            if (_stage == 1) then {
                _s set ["plants", (nearestTerrainObjects [_centre, ["TREE", "SMALL TREE", "BUSH"], _radius, false, true]) inAreaArray _square];
            };
            if (_stage == 2) then {
                _s set ["rocks", (nearestTerrainObjects [_centre, ["ROCK", "ROCKS"], _radius, false, true]) inAreaArray _square];
            };
            if (_stage == 3) then {
                private _buildings = (nearestTerrainObjects [_centre, ["BUILDING", "HOUSE", "CHURCH", "CHAPEL", "BUNKER", "FORTRESS", "VIEW-TOWER", "LIGHTHOUSE", "FUELSTATION", "HOSPITAL", "BUSSTOP", "TRANSMITTER", "STACK", "RUIN", "TOURISM", "WATERTOWER", "POWERSOLAR", "POWERWAVE", "POWERWIND"], _radius, false, true]) inAreaArray _square;
                private _plants = _s get "plants";
                private _rocks = _s get "rocks";
                _queue = (_plants apply {[_x, 8]}) + (_rocks apply {[_x, 32]}) + (_buildings apply {[_x, 16]})
                    + (((_s get "all") - _plants - _rocks - _buildings) apply {[_x, 0]});
                _s set ["all", []];
                _s set ["plants", []];
                _s set ["rocks", []];
                _tileDone = true;
            };
            if (_tileDone) then {
                _s set ["queue", _queue];
                _s set ["queuePos", 0];
                _s set ["tileIndex", _index + 1];
                _s set ["stage", 0];
            } else {
                _s set ["stage", _stage + 1];
            };
        } else {
            (_queue select _pos) params ["_object", "_class"];
            _s set ["queuePos", _pos + 1];
            private _model = (getModelInfo _object) select 1;
            if (_model != "") then {
                private _p = getPosWorld _object;
                private _px = (_p select 0) toFixed 3;
                private _py = (_p select 1) toFixed 3;
                private _pz = (_p select 2) toFixed 3;
                private _state = ([0, 1] select (isObjectHidden _object)) + ([0, 2] select (damage _object >= 1));
                if (!_stateOnly) then {
                    if !(_model in RTG_modelSeen) then {
                        RTG_modelSeen set [_model, true];
                        (_s get "newModels") pushBack _model;
                        // The DLC check on the object itself, next to the DLL's check of the path.
                        private _appId = (getAssetDLCInfo _object) select 4;
                        if (_appId isEqualType 0) then {_appId = _appId toFixed 0};
                        if (_appId in RTG_eboAppIds) then {
                            RTG_mapEncrypted = true;
                            _s set ["verdict", "encrypted:" + _model];
                            _failed = true;
                        };
                        // A full list is checked at once, so the check never waits for a whole batch.
                        if (count (_s get "newModels") >= 40 && {!(call _flush)}) then {_failed = true};
                    };
                    private _dir = vectorDir _object;
                    private _up = vectorUp _object;
                    (_s get "batch") pushBack [_model, _px, _py, _pz, _dir select 0, _dir select 1, _dir select 2,
                        _up select 0, _up select 1, _up select 2, getObjectScale _object, _class];
                    // About 150 characters of numbers and punctuation per object, plus the path.
                    private _chars = (_s get "batchChars") + 150 + count _model;
                    _s set ["batchChars", _chars];
                    if (_chars > 8000) then {
                        if (!(call _flush)) then {_failed = true};
                    };
                };
                // Hidden or destroyed in this mission: not part of the map itself, so sent as a change.
                if (_state != 0) then {
                    if (!_stateOnly && {!(call _flush)}) then {_failed = true};
                    "rtg_renderer" callExtension ["mapChange", [_model, _px, _py, _pz, _state]];
                    RTG_objState set [str _object, _state];
                };
            };
        };
    };

    if (_phase == 1) then {
        // Terrain heights on the terrain grid, 400 samples a call (about a millisecond of script time).
        private _samples = _s get "samples";
        private _cell = _s get "cellSize";
        private _first = _s get "terrainIndex";
        private _total = _samples * _samples;
        if (_first >= _total) exitWith {_s set ["phase", 2]};
        private _count = 400 min (_total - _first);
        // Text for the index: beyond 999999 a plain number would lose digits.
        private _args = [_cell, _samples, _first toFixed 0];
        for "_i" from _first to (_first + _count - 1) do {
            _args pushBack (getTerrainHeightASL [(_i % _samples) * _cell, (floor (_i / _samples)) * _cell]);
        };
        private _result = "rtg_renderer" callExtension ["terrain", _args];
        if ((_result select 2) != 0) then {_failed = true};
        _s set ["terrainIndex", _first + _count];
    };

    if (_phase == 2) then {
        if (!_stateOnly) then {
            private _answer = ["mapEnd"] call RTG_fnc_ext;
            if (_answer != "ok") then {diag_log text format ["[RTG renderer] mapEnd answered '%1'", _answer]};
        };
        // Objects the mission itself placed and that do not move: sent with their full transform and
        // the "added" flag, so they are drawn but never written to the map cache.
        private _placed = (allMissionObjects "Static") + (allSimpleObjects []);
        RTG_placed = [];
        {
            private _model = (getModelInfo _x) select 1;
            // Encrypted models among them are dropped by the DLL (it checks every path it is sent).
            if (_model != "") then {
                private _p = getPosWorld _x;
                private _entry = [_model, (_p select 0) toFixed 3, (_p select 1) toFixed 3, (_p select 2) toFixed 3];
                RTG_placed pushBack [_x, _entry];
                private _dir = vectorDir _x;
                private _up = vectorUp _x;
                (_s get "batch") pushBack (_entry + [_dir select 0, _dir select 1, _dir select 2,
                    _up select 0, _up select 1, _up select 2, getObjectScale _x, 4 + ([0, 16] select (_x isKindOf "Building"))]);
                if (count (_s get "batch") >= 40) then {call _flush};
            };
        } forEach _placed;
        call _flush;
        _s set ["phase", 3];
    };

    if (_phase == 3) exitWith {
        diag_log text format ["[RTG renderer] map %1 done: %2 objects sent in %3 s%4", worldName, _s get "sent",
            round (diag_tickTime - (_s get "started")), ["", " (state sweep)"] select _stateOnly];
        if (!_stateOnly) then {systemChat format ["RTG renderer: map scan finished (%1 objects).", _s get "sent"]};
        RTG_scan = nil;
    };
};

if (RTG_mapEncrypted) exitWith {
    // Off for the rest of this game session ("mapOff" is not saved to the settings file).
    RTG_scan = nil;
    RTG_active = false;
    ["restore"] call RTG_fnc_ovd;
    ["mapOff", [_s getOrDefault ["verdict", "encrypted"]]] call RTG_fnc_ext;
    systemChat "RTG renderer is off until you restart the game: this map uses encrypted DLC content, which is never captured.";
    diag_log text format ["[RTG renderer] map scan stopped: map check answered '%1'", _s getOrDefault ["verdict", ""]];
};

if (_failed) then {
    // The DLL refused a call (error code from callExtension): stop rather than send a broken map.
    diag_log text "[RTG renderer] map scan stopped: the DLL reported an error";
    systemChat "RTG renderer: map scan stopped (see the RPT file).";
    RTG_scan = nil;
};
