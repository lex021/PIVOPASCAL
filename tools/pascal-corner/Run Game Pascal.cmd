@echo off
setlocal DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
echo PIVOPASCAL - Windows x64 - GTX 10 series
echo Paste the game folder or game_scarlett_master.exe path and press Enter.
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File ".\Start-Pascal.ps1" %*
set "result=%ERRORLEVEL%"
popd
if not "%result%"=="0" (
  echo Launch ended with code %result%. See the logs folder for details.
  pause
)
exit /b %result%
