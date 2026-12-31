# Package 1: baseline and member PC survey

No mod code. This package measures where Arma's frame time goes on members' PCs and decides
Gate 1: is the renderer worth building?

It also gives the baseline for multicore work: how busy the main thread is, how many cores Arma
uses, and how much of the frame is drawing against simulation.

## What it answers

| Question | Test | Who runs it |
|---|---|---|
| How much faster is a short object distance? | Bench sweep, YAAB | All three PCs |
| What does AI cost? | Bench: battle against frozen units | All three PCs |
| Is the CPU the limit? | 720p and 1440p runs | All three PCs |
| How many cores does Arma use, and is the main thread full? | Per-core log in every capture | All three PCs |
| Do allocator and thread options change anything? | Launch option runs | All three PCs |
| How much of the frame is drawing? | Profiling captures | One PC, profiling build |
| What is the shortest object distance that hides no unit? | Distant-unit test | One PC, ideally all three |
| Does a short object distance change AI sight, bullet hits or sensors? | Gameplay tests | One PC |

## Before you start

**Tester PCs.** Pick them with the [survey](SURVEY.md): weakest, typical and strongest, both AMD and NVIDIA.

**Tools.**

- Arma 3 2.22 stable, official DLC, **no other mods** for the baseline.
- YAAB (Yet Another Arma Benchmark) from the Steam Workshop. This is the only mod allowed.
- [PresentMon](https://github.com/GameTechDev/PresentMon/releases), the console exe, saved as `tools/PresentMon.exe`.
- `tools/capture.ps1`, run from an administrator PowerShell.
- Shrike only: Python 3 with `numpy` and `Pillow` for the analysis tools.

**PC state, every session.**

- Plugged in, Windows power plan noted in the survey, nothing else running (browser, Discord overlay, recording software off).
- Arma video settings: preset High, sampling 100%, 1920×1080, V-sync off, view distance 10,000 m.
  Write down anything you had to change. The scripts set object distance themselves.
- Leave the PC for 30 s after loading a scene before measuring.

**Install the test mission.**

1. In Eden, open Altis, place one rifleman as the player, save as `RTG_Baseline`. Close Eden.
2. Copy everything in [`mission/RTG_Baseline.Altis`](mission/RTG_Baseline.Altis) into the mission folder Eden made
   (`Documents\Arma 3\missions\RTG_Baseline.Altis`, or under `Arma 3 - Other Profiles\<name>\missions`).
   Keep Eden's `mission.sqm`.
3. Reopen it in Eden, then Scenario › Export › Export to Singleplayer. Run it from Play › Scenarios.
   Don't measure from Eden's preview.

**Test spot.** Shrike picks one hilltop on Altis with at least 6 km of land in front of it, within 20° each side.
Put its Eden position and facing in `config.sqf` as `["spot", [x, y, facing]]` before sending the mission out,
so every PC sees the same view. Without it, the scripts use wherever the player stands.

## Order of runs

About 2.5 hours on each tester PC, 1 hour more on the PC that does the gameplay tests.
Every test writes to the RPT file (`%LOCALAPPDATA%\Arma 3\arma3_x64_*.rpt`). Send it after each session.

### 1. Object distance sweep (test mission, ~35 min)

From the action menu:

1. **Bench: battle (AI on).** 192 soldiers fight 1.2 km in front of the camera.
   Five runs over 800 m, 1.5 km, 3 km, 6 km and 10 km. About 17 minutes.
2. **Bench: frozen units (AI off).** Same soldiers, simulation off. About 17 minutes.

Optional, if time allows: **Bench: no units**.

Start `capture.ps1` for the per-core log during one battle run:
`.\capture.ps1 -Label bench_battle -Seconds 900 -Delay 30`

The bench takes its frame times from the game itself, so PresentMon is not needed for it.

### 2. YAAB (~45 min)

Run YAAB with `capture.ps1`, five times at each setting:

- Object distance 10 km: `.\capture.ps1 -Label yaab_10k_run1 -Seconds 200 -Delay 10`, then `run2` and so on.
- Object distance at the shortest safe distance from test 4, once it is known. Until then, use 3 km.

Put each setting's five files in its own folder, for example `results/typical/yaab_10k/`.
Set the `-Seconds` to cover YAAB's run on your PC; check one run first.

### 3. One change at a time (~40 min)

Use **Bench quick: battle at 10 km only** (five runs, about 4 minutes) after each single change,
and put everything back before the next:

1. Shadows off (video options).
2. Picture-in-picture on.
3. 1280×720, then 2560×1440. If frame time barely moves, the CPU is the limit.
4. Launch option `-malloc=tbb4malloc_bi`, then `-malloc=mimalloc_bi` if `mimalloc_bi_x64.dll` is in Arma's `Dll` folder.
5. Launch options `-exThreads=7 -enableHT`. Bohemia advises against both; this checks it on our PCs.

Run `capture.ps1 -Seconds 240 -Delay 15 -Label quick_<change>` alongside each one for the per-core log.

### 4. Distant-unit test (~5 min, one PC minimum)

**Distant-unit visibility** places 240 soldiers, 60 vehicles and 60 fortifications between 300 m and 6 km in
front of the camera, frozen in place. At each object distance it takes two screenshots: units shown and
units hidden. It does this twice: with no feature types, then with `setFeatureType 2` on as many objects
as the engine accepts.

The engine allows 200 moving and 500 static feature objects, and flying aircraft count against the 200.
So 300 units can't all be kept visible this way; the test reports how many the engine accepted and which
units still vanish.

Send the RPT and the `vis_*.png` files from your Screenshots folder. Shrike scores them:

`python tools/visibility.py arma3_x64_<date>.rpt <screenshots folder> --csv vis.csv`

If the answer relies on feature types, also run **Bench: battle, units as features**, since drawing those
units at all distances costs frame time too.

### 5. Gameplay at short object distance (one PC, ~25 min)

- **AI sight vs object distance.** A spotter watches standing enemies from 300 m to 2 km. Three tries per step, up to 60 s each.
- **Bullet hits vs object distance.** 12.7 mm rounds into empty vehicles from 500 m to 5 km from the camera.
- **Sensors vs object distance (experimental).** A Cheetah's contacts on running tanks from 1 to 4 km.
  If it shows nothing at every distance, the script is wrong, not the game; check in the Cheetah's sensor panel by hand.

Any difference between 800 m and 10 km here is a gameplay problem for level 1.

### 6. Profiling captures (one PC, ~20 min)

This needs the profiling build, which is a different game version, so keep its numbers apart from the rest.

1. Steam › Arma 3 › Properties › Betas › `profiling`. Run `arma3profiling_x64.exe`, with no mods but this mission.
2. Start **Bench: battle (AI on)** and wait until the 10 km step.
3. Open the debug console (Esc) and run `diag_captureSlowFrame ["total", 0.03];`.
   It captures the next frame slower than 30 ms. Save the capture. Do this three times.
4. Repeat at the 800 m step.

From each capture, note the time in drawing and in simulation, as a share of the frame.
The average is the **draw share** for Gate 1. Switch back to the stable branch afterwards.

## Results

Put files in [`results/`](results/README.md), one folder per PC. Then:

```
python tools/analyse.py rpt   results/typical/arma3_x64_<date>.rpt
python tools/analyse.py frames results/typical/yaab_10k/*.frames.csv results/typical/yaab_3k/*.frames.csv
python tools/analyse.py cores  results/typical/bench_battle.cores.csv
```

## Gate 1

For each PC:

1. **ft10**: median frame time of **Bench: battle** at 10 km.
2. **Shortest safe distance**: the shortest step where `visibility.py` reports nothing missing.
   If only feature types get there, use the **units as features** bench.
3. **ft-short**: median frame time of the same bench at that distance.
4. **draw-share**: from the profiling captures.

`python tools/analyse.py gate1 --ft10 26.8 --ft-short 18.0 --draw-share 0.45`

How the plan's rule is read here: the saving is `ft10 − ft-short − 2 ms` for capture.

- At least 25% of ft10 on all three PCs: **continue** to package 2.
- Less, but drawing is at least 40% of the frame: level 1 becomes **visual only**. Decide on level 2 now.
- Neither: **stop**. The renderer is not the bottleneck.

Then check the YAAB pair (10 km against the shortest safe distance) agrees with the bench within a few percent.
If it doesn't, YAAB wins, since it is the reference mod's benchmark.

## Multicore baseline

Every capture has a `.cores.csv`. `analyse.py cores` gives:

- the busiest Arma thread's load, which is normally the main thread. Near 100% means the main thread limits the frame rate;
- how many cores' worth of CPU Arma uses in total;
- how many cores sit idle.

With the draw share, this sizes the work. The renderer can move drawing to other cores; what is left on
the main thread after that is simulation, which stays as is at level 1.
