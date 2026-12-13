param(
    [Parameter(Mandatory)][string]$Proxy,
    [Parameter(Mandatory)][string]$OutDir,
    [Parameter(Mandatory)][string]$Dxc,
    [switch]$Smoke
)
# Run from a VS x64 developer prompt. Use a separate directory for the smoke DLL.
$ErrorActionPreference='Stop'
$OutDir=(New-Item $OutDir -ItemType Directory -Force).FullName
if($Smoke){$OutDir=(New-Item "$OutDir/smoke" -ItemType Directory -Force).FullName}
$Proxy=(Resolve-Path $Proxy).Path
$Dxc=(Resolve-Path $Dxc).Path
Push-Location $OutDir
try {
 Copy-Item "$Proxy/exports.asm","$Proxy/genhooks.asm","$Proxy/d3d12.def" . -Force
 & $Dxc -T vs_6_0 -E main "$Proxy/nullvs.hlsl" -Fo nullvs.dxil
 if($LASTEXITCODE){throw 'null VS'}
 [IO.File]::WriteAllText("$OutDir/nullvs.h","static const unsigned char kNullVs[]={"+([IO.File]::ReadAllBytes("$OutDir/nullvs.dxil") -join ',')+"};")
 Add-Content d3d12.def '    MeshemuVisibility @120' -Encoding ascii
 & "$PSScriptRoot/BuildVisibilityProxy.ps1" "$Proxy/proxy.cpp" "$OutDir/proxy.cpp"
 if($Smoke){
  New-Item meshemu -ItemType Directory -Force|Out-Null
  Set-Content meshemu/batch.txt '1'
  foreach($entry in 'VS','IDs','Shade'){
   $stage=if($entry -eq 'VS'){'vs_6_6'}else{'ps_6_6'}
   & $Dxc -T $stage -E $entry -Fo "$entry.dxil" "$PSScriptRoot/smoke.hlsl"
   if($LASTEXITCODE){throw $entry}
  }
  Add-Content d3d12.def '    TestVisibility @121' -Encoding ascii
  Add-Content proxy.cpp @'


extern "C" UINT WINAPI TestVisibility(List* l,ID3D12PipelineState* a,ID3D12PipelineState* b){
    auto s=Cl(l);EmuPso e;e.idPass=a;e.gfx=e.materialPass=b;
    UINT calls=0;t_inEmu=true;
    VisibilityDraw(l,s,&e,s->ras,1000000,[&](){++calls;l->DrawInstanced(6,1,0,0);});
    t_inEmu=false;
    printf("visibility passes %u\n",calls);return calls;
}

'@
 }
 ml64 /nologo /c exports.asm genhooks.asm
 if($LASTEXITCODE){throw 'assembly'}
 cl /nologo /LD /O2 /EHsc /std:c++17 /W3 /D_CRT_SECURE_NO_WARNINGS proxy.cpp exports.obj genhooks.obj /Fe:d3d12.dll /link /DEF:d3d12.def /OPT:REF /OPT:ICF
 if($LASTEXITCODE){throw 'proxy'}
 if($Smoke){
  cl /nologo /EHsc /O2 "$PSScriptRoot/smoke.cpp"
  if($LASTEXITCODE){throw 'smoke compile'}
  .\smoke.exe
  if($LASTEXITCODE){throw "D3D12 smoke test failed $LASTEXITCODE"}
 }
} finally { Pop-Location }