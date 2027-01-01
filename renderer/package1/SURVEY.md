# Member PC survey

We need three PCs for the renderer tests: the weakest, a typical one and the strongest in the
group, with both AMD and NVIDIA graphics cards between them. This survey picks them.

## 1. Run the script

1. Download `tools/survey.ps1`. Open it in Notepad and read it: it only reads settings.
2. In PowerShell, in the folder you saved it to:
   `powershell -ExecutionPolicy Bypass -File .\survey.ps1`
3. It writes `rtg-survey.json` to your Desktop. Open it and check nothing in it bothers you.

It leaves out your PC name, Windows user name and Arma profile name.

## 2. Answer these

Send the answers with the JSON file to Shrike.

1. Your Discord name.
2. Roughly what FPS do you get on a normal group op? Which map?
3. What view distance and object distance do you play at?
4. Is your CPU or graphics card overclocked or undervolted?
5. How many mods do you normally load on op night?
6. Could you give about two hours to run the tests, if your PC is picked?
7. Do you play on servers with BattlEye on? (The finished mod will not load with BattlEye active.)

## 3. How the three are picked

Shrike sorts the replies by CPU, since Arma is mostly CPU-bound, then picks:

- **Weakest:** the slowest CPU among people who can test.
- **Typical:** the middle of the list.
- **Strongest:** the fastest CPU.

If all three end up on the same brand of graphics card, swap the typical PC for the nearest one on the other brand.
