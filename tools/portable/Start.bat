@echo off
rem Starts the Ghostpoint campaign from this folder.
rem If Arma: Cold War Assault is installed somewhere else, change the next line.
rem It is the "Remastered" folder inside the game's folder.
set "CWA=C:\Program Files (x86)\Steam\steamapps\common\ARMA Cold War Assault\Remastered"

if exist "%CWA%\DTA" goto found
for %%d in (C D E F G H) do if exist "%%d:\SteamLibrary\steamapps\common\ARMA Cold War Assault\Remastered\DTA" set "CWA=%%d:\SteamLibrary\steamapps\common\ARMA Cold War Assault\Remastered"
if exist "%CWA%\DTA" goto found
echo Arma: Cold War Assault wasn't found in:
echo   "%CWA%"
echo Install it from Steam, or open Start.bat in Notepad and change the CWA line.
pause
exit /b 1

:found
cd /d "%~dp0game"
start "" "%~dp0game\PoseidonGame.exe" -C "%CWA%" --mod "%~dp0mods\GhostRecon" --dev
