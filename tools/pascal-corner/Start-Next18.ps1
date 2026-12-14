param([switch]$CheckOnly)
$Case='Next18'
$ErrorActionPreference='Stop'
function Get-PascalHash([string]$LiteralPath) {
 $sha=[Security.Cryptography.SHA256]::Create()
 try {
  $stream=[IO.File]::OpenRead($LiteralPath)
  try {return @{Hash=[BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','')}} finally {$stream.Dispose()}
 } finally {$sha.Dispose()}
}
$root=$PSScriptRoot
$stage=(Resolve-Path "$root/../..").Path
$bin=Join-Path $root 'next18-bin'
$cfg=Get-Content -LiteralPath "$stage\config.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$game=$cfg.gameExe
$exe=Join-Path $bin 'larp.exe'
$ini=Join-Path $root 'data\7952987A\settings.ini'
foreach($file in @($game,$exe,$ini,"$bin\d3d12.dll","$bin\meshemu\corner.txt","$bin\meshemu\batch.txt","$bin\fsr\amd_fidelityfx_loader_dx12.dll","$stage\shaders\no-rt\b58eb3ca6ee46427.compute.dxil")){
 if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing $file"}
}
if($cfg.console -ne 'series-s' -or $cfg.streamBudget -ne 0 -or $cfg.displayMode -or $cfg.resolution -or $cfg.shadowMode -ne '0' -or $cfg.prompts -ne 'auto'){throw 'Unexpected NoMesh preset'}
$envMap=@{
 LARP_KEPT_AGAIN='1';LARP_UI_HALF='1';LARP_TEXTURE_ALLOC_INFO_CACHE='1';LARP_TEXHEAP_FAST_SEARCH='1'
 LARP_STREAM_LOAN='1';LARP_PAGER_BACKOFF='1';LARP_ASYNC_RESIDENT='1'
 LARP_PIXEL_WAVE_SKIP='1';LARP_WAVE_UNIFORM='1'
 LARP_SHADER_SPECIALIZE='1';LARP_SHADER_SPECIALIZE_MAX='32';LARP_SHADER_SPECIALIZE_VARIANTS='2'
 LARP_VISIBILITY_DIAG='0'
 LARP_ROUTE_COST='0';LARP_MATERIAL_COST='0';LARP_VISIBILITY_ADAPTIVE='1'
 LARP_CULL_FIRST='1';LARP_COLD_SKIP='1';LARP_BOUNDED_REFILL='1';LARP_OPT_VIEW_MIRROR='1'
 LARP_NOMESH085_LIGHT='1';LARP_AMBIENT='0.72';LARP_AMBIENT_ASIDE='1';LARP_AMBIENT_ONCE='0'
 LARP_AMBIENT_SPECULAR='0.75,0.0';LARP_AMBIENT_SPECULAR_BOUND='1';LARP_AMBIENT_AIR='1'
 LARP_HOME=$bin;LARP_GAME_DIR=(Split-Path -Parent $game)
 LARP_DATA_DIR="$root/data";LARP_CACHE_DIR="$root\cache";LARP_PIPELINE_CACHE_DIR="$root\cache\pipelines"
 LARP_SHADER_REPLACE="$bin\wave32-hiz";LARP_FSR_PATH="$bin\fsr"
 LARP_ALLOW_NO_RT='1';LARP_DSP_REVERB='1';LARP_SKIP_SHADOW_MESH='0';LARP_PROMPTS='auto'
 LARP_MESH_CORNER='1';LARP_MESH_SPLIT='1';LARP_HOST_FLOAT='1';LARP_DESCRIPTOR_STRIPES='2'
 LARP_ASYNC_COMPUTE='0';LARP_GPU_DETILE='1';LARP_WAVE_ROUTES='1';LARP_FAST_ADDRESS='1'
 LARP_PROFILE_TUNED='1';LARP_CORNER_PIXEL='1';LARP_SUBMIT_AHEAD='1';LARP_ARENA_KEEP='256'
 LARP_COPY_MEMO='1';LARP_DEFER_LISTS='1';LARP_TEXTURE_AT_CACHE='1';LARP_PACK_COPIES='1'
 LARP_SMALL_BUFFERS_PLACED='1';LARP_GEOMETRY_CHUNK_MB='1';LARP_PIPELINE_COMMIT_GUARD='1'
 LARP_PIPELINE_HOLD='drawn';LARP_DRIVER_CACHE_OPEN='0';LARP_KEEP_DRAWN_PIPELINES='1'
 LARP_PRELOAD_THREADS='12';LARP_PRELOAD_THREADS_MENU='16';LARP_DYNAMIC_CHUNK='128'
 LARP_TILE_HEAPS='1';LARP_DSTORAGE_SIDE_BY_SIDE='1';LARP_NATIVE_COMPUTE='1'
 LARP_PRECORNER_WIDE='1';LARP_PRECORNER='1';LARP_PRECORNER_INDIRECT='3';LARP_VISIBILITY_BUFFER='1'
 LARP_VISIBILITY_MIN_INDICES='65536';LARP_SCENE_VISIBILITY='1';LARP_CUTOUT_BATCH='1'
 LARP_VISIBILITY_WORLD='1';LARP_COMPUTE_MATERIAL='32';LARP_MATERIAL_STATIC='1';LARP_WAVE_CAPTURE='1';LARP_MESHLET_FILTER='8'
 LARP_LOG='off';LARP_ALPHA_REPLAY='1';LARP_LIGHT_FUSION='3';LARP_VISIBILITY_FUSED='2';LARP_POINT_DEPTH='1'
}
$envMap.LARP_SHADER_REPLACE="$root\light16-shaders"
$envMap.LARP_SUBMIT_AHEAD='0'
$envMap.LARP_ASYNC_RESIDENT='0'
$envMap.LARP_SHADER_SPECIALIZE='1'
if($false){$envMap.LARP_D3D12_DRED='1'}
$files=@(Get-ChildItem -LiteralPath $envMap.LARP_SHADER_REPLACE -File -Filter '*.dxil')
if($files.Count -ne 125 -or ($files.Name -match '^(d44aa899b31c6491|55679a0547649d0b|3b471c122be79b3e|17af15c4015cb4b6)\.')){throw 'Wrong native world profile'}
Write-Host "Spec21Prop | $Case | Compute Material $($envMap.LARP_COMPUTE_MATERIAL) | Corner $($envMap.LARP_MESH_CORNER) | PreCorner $($envMap.LARP_PRECORNER) | startup $($envMap.LARP_PIPELINE_HOLD) | driver prewarm $($envMap.LARP_DRIVER_CACHE_OPEN) | DRED $Dred"
if($false){$envMap.LARP_DYN_LOD='15,19,0.75,1';$envMap.LARP_DYN_GRASS='17,21,0.5,0.8'}
Write-Host "Shaders $($envMap.LARP_SHADER_REPLACE) | visibility diagnostic $($envMap.LARP_VISIBILITY_DIAG) | dynamic LOD $DynamicLod"

$runArgs=@('run',$game,'--console','series-s','--execute','--stream-budget','3977')
Write-Host "Pascal + Spec21Prop + Meshlet Filter 8 + Cull First + NoMesh 0.8.5 | Series S | automatic display, resolution | streaming 3977 MiB | shadows 0 | measurement $Measure"
Write-Host "Executable $exe | cache $root\cache\pipelines"
if(!$CheckOnly -and (Get-Process -Name larp,vodka -ErrorAction SilentlyContinue)){throw "A game instance is already running."}
if((Get-PascalHash "$bin\d3d12.dll").Hash -ne "4D4DB74938B3AB42A8BFBFE0445149840F645A373409215781F1AA8C0D61FA4D"){throw "Unexpected proxy"}
if($CheckOnly){
 if((Get-PascalHash $ini).Hash -ne (Get-PascalHash "$stage\settings.ini").Hash){Write-Warning 'Settings changed in game, preserving user choices'}
 if((Get-PascalHash $exe).Hash -ne 'BDAFE874F45920EDCF2F827BFF2986CCAED517F6B2E5817BA122EF222C05FCDC'){throw 'Wrong executable'}
 Write-Host 'Preflight OK';return
}
if(Get-Process -Name larp,vodka -ErrorAction SilentlyContinue){throw 'A game instance is already running.'}
$old=@{}
Get-ChildItem Env: | Where-Object Name -like 'LARP_*' | ForEach-Object {$old[$_.Name]=$_.Value}



Push-Location $root
try {
 foreach($k in $old.Keys){[Environment]::SetEnvironmentVariable($k,$null,'Process')}
 foreach($k in $envMap.Keys){[Environment]::SetEnvironmentVariable($k,$envMap[$k],'Process')}
 $ErrorActionPreference='Continue'
 & $exe @runArgs
 $code=$LASTEXITCODE
} finally {

 foreach($k in $envMap.Keys){[Environment]::SetEnvironmentVariable($k,$null,'Process')}
 foreach($k in $old.Keys){[Environment]::SetEnvironmentVariable($k,$old[$k],'Process')}
 Pop-Location
}
exit $code








