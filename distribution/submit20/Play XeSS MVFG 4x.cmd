@echo off
setlocal
pushd "%~dp0" || exit /b 1
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File ".\Start-Submit20.ps1" -Upscaler xess -MVFG 4
set "rc=%errorlevel%"
popd
if not "%rc%"=="0" pause
exit /b %rc%
