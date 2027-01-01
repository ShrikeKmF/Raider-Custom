@echo off
REM ---------------------------
REM Paths (edit as needed)
REM ---------------------------
set "ADDONBUILDER=D:\SteamLibrary\steamapps\common\Arma 3 Tools\AddonBuilder\AddonBuilder.exe"
set "SOURCE=I:\Raider-Custom\Mod Files\rtgCustomContent"
set "OUTPUT=I:\Raider-Custom\@raiderTacticalGroup\addons"
set "EXCLUDE=I:\Raider-Custom\exclude.lst"

"%ADDONBUILDER%" -packonly -clear  "%SOURCE%" "%OUTPUT%" -exclude="%EXCLUDE%" 

echo Done.
pause
