# Results

One folder per tester PC: `weakest/`, `typical/`, `strongest/`. Put in each:

- `rtg-survey.json`
- the RPT file from each session (`%LOCALAPPDATA%\Arma 3\arma3_x64_*.rpt`)
- the capture files: `<test>/<label>.frames.csv` and `.cores.csv`, one sub-folder per test
  so `analyse.py frames` groups the five runs
- the distant-unit screenshots (`vis_*.png`) in `screenshots/`. These are large; zip them.
- `notes.md`: anything odd, and the profiling-capture findings

`local/` is where `capture.ps1` saves by default. Move files out of it into the PC's folder.
