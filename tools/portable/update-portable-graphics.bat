@echo off
rem Refreshes the graphics build's portable folder (run from the graphics checkout).
rem Usage: update-portable-graphics.bat <dist folder> <packages\GhostRecon> <portable folder>
powershell -ExecutionPolicy Bypass -File "%~dp0update-portable.ps1" -Build "%~1" -Mod "%~2" -Out "%~3" -Extra data,o,eden,apac,su25,brmd,vulcan,bmp2,6g30,steyr,xms,mm-1,g36a,bizon,water
exit /b %ERRORLEVEL%
