@echo off
setlocal
pushd "%~dp0" || exit /b 1
if not exist out mkdir out
dxc -nologo -T vs_6_0 -E main nullvs.hlsl -Fo out\nullvs.dxil || goto fail
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; [IO.File]::WriteAllText('out\nullvs.h','static const unsigned char kNullVs[]={' + ([IO.File]::ReadAllBytes('out\nullvs.dxil') -join ',') + '};')" || goto fail
pushd out || goto fail
ml64 /nologo /c ..\exports.asm ..\genhooks.asm || goto innerfail
cl /nologo /std:c++17 /EHsc /O2 /MT /DNOMINMAX /I. /LD ..\proxy.cpp exports.obj genhooks.obj /link /DEF:..\d3d12.def /OUT:d3d12.dll /OPT:REF /OPT:ICF || goto innerfail
popd
popd
exit /b 0
:innerfail
popd
:fail
popd
exit /b 1
