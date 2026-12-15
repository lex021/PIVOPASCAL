@echo off
rem Starts the game on a GTX 10 card with the settings tested on a GTX 1080. See README.md.
rem
rem Launch settings: to use one, delete "rem " at the start of its "set" line, then save.
rem Output size, 1920x1080 unless set here. One of: 3840x2400 3840x2160 2560x1600 2560x1440
rem 1920x1200 1920x1080 1680x1050 1664x936 1280x800 1280x720. Other sizes are ignored.
rem set LARP_RESOLUTION=2560x1440
rem A card with less than 8 GB: frees about 400 MB of its memory.
rem set LARP_MESH_WINDOWS=12

if exist "%~dp0scripts\start-gtx10.ps1" goto start
echo The zip is not extracted. Close this window, right-click the zip, choose Extract All,
echo then double-click start-gtx10.cmd in the folder that Extract All makes.
pause
exit /b 1

:start
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\start-gtx10.ps1" %*
echo.
pause
