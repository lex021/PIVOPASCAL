@echo off
setlocal
pushd "%~dp0" || exit /b 1
if not exist out mkdir out
dxc -nologo -T vs_6_0 -E main nullvs.hlsl -Fo out\nullvs.dxil || goto fail
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; [IO.File]::WriteAllText('out\nullvs.h','static const unsigned char kNullVs[]={' + ([IO.File]::ReadAllBytes('out\nullvs.dxil') -join ',') + '};')" || goto fail
dxc -nologo -O3 -T cs_6_0 -E main scene2\pack.hlsl -Fh out\scenePack.h -Vn kScenePack || goto fail
dxc -nologo -O3 -T cs_6_0 -E PrepareWide stage4\prepare.hlsl -Fh out\prepareWide.h -Vn kPrepareWide || goto fail
for %%K in (Reset Mark Compact) do (
    dxc -nologo -O3 -T cs_6_6 -E %%K cull4\filter.hlsl -Fh out\filter%%K.h -Vn kFilter%%K || goto fail
)
for %%K in (DirectOffsets DirectScatter DynamicOffsets DynamicScatter LocalScatter MaskScatter FusedScatter MapRange) do (
    dxc -nologo -O3 -T cs_6_0 -E %%K precorner\scan.hlsl -Fh out\wave%%K.h -Vn kWave%%K || goto fail
)
dxc -nologo -O3 -T cs_6_0 -E Gate precorner\gate.hlsl -Fh out\waveGate.h -Vn kWaveGate || goto fail
set "usePre="
if defined LARP_HOME if exist "%LARP_HOME%\meshemu\cache\*.cv11.dxil" set "usePre=1"
if "%LARP_PRECORNER_WIDE%"=="0" set "usePre="
set "useWide="
set "useDepth="
if defined LARP_HOME if exist "%LARP_HOME%\meshemu\world\material\Prepare.dxil" set "useWide=1"
if defined LARP_SHADER_REPLACE if exist "%LARP_SHADER_REPLACE%\3b471c122be79b3e.compute.dxil" set "useDepth=1"
if not defined LARP_MATERIAL_IR if exist "..\stage4\sources.json" set "LARP_MATERIAL_IR=..\stage4"
if not defined LARP_MATERIAL_IR if defined LARP_HOME if exist "%LARP_HOME%\..\..\stage4\*.cs.vec.dxil" set "LARP_MATERIAL_IR=%LARP_HOME%\..\..\stage4"
if defined LARP_MATERIAL_IR goto tools
if defined usePre goto tools
if defined useWide goto tools
if not defined useDepth goto proxy
:tools
cl /nologo /std:c++17 /EHsc /O2 /MT hiz\assemble.cpp /Foout\assemble.obj /Feout\assemble.exe /link dxcompiler.lib || goto fail
if defined LARP_MATERIAL_IR (
    node stage4\dense.cjs "%LARP_MATERIAL_IR%" out\assemble.exe out\meshemu\material-dense || goto fail
)
if defined usePre (
    node precorner\generate.cjs "%LARP_HOME%\meshemu\cache" out\assemble.exe out\meshemu\precorner-v1 || goto fail
)
if defined useWide (
    node stage4\wide.cjs "%LARP_HOME%\meshemu\world\material" out\assemble.exe out\meshemu\material-wide || goto fail
)
if defined useDepth (
    node hiz\prepare.cjs "%LARP_SHADER_REPLACE%" out\shader-replace-hiz out\assemble.exe || goto fail
    if defined LARP_HIZ_ROLES if defined LARP_HIZ_DUMP (
        node hiz\queries.cjs "%LARP_HIZ_ROLES%" "%LARP_HIZ_DUMP%" out\assemble.exe out\shader-replace-hiz || goto fail
    )
)
:proxy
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
