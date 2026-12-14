param(
 [string]$Game,
 [string]$Runtime = $PSScriptRoot,
 [string]$DataRoot,
 [string]$ShaderPack,
 [ValidateRange(1,65536)][int]$StreamBudget = 3977,
 [switch]$LegacyPreCorner,
 [switch]$Measure,
 [switch]$VisibilityDiag,
 [switch]$LegacyCamera,
 [switch]$CheckOnly
)
$ErrorActionPreference='Stop'
$bin=(Resolve-Path -LiteralPath $Runtime).Path
if (!$DataRoot) { $DataRoot = $bin }
$root=[IO.Path]::GetFullPath($DataRoot)
if (!$ShaderPack) {
 $ShaderPack=Join-Path $bin 'shader-replace'
 $exact=Join-Path $bin 'shader-replace-hiz'
 if ((Test-Path -LiteralPath "$exact.json") -and
     (Test-Path -LiteralPath "$exact/3b471c122be79b3e.compute.dxil") -and
     (Test-Path -LiteralPath "$exact/fc5e66f8f873d3bb.compute.dxil")) {
  $ShaderPack=$exact
 }
}
if (!$PSBoundParameters.ContainsKey('ShaderPack') -and !$LegacyCamera -and
    (Test-Path -LiteralPath "$bin/camera-hiz.json" -PathType Leaf)) {
 $ShaderPack=Join-Path $bin 'camera-hiz'
}
$shore=(!$PSBoundParameters.ContainsKey('ShaderPack') -and !$LegacyCamera -and
 (Test-Path -LiteralPath "$bin/shore-fix.json" -PathType Leaf))
if ($shore) {
 $ShaderPack=Join-Path $bin 'shore-fix'
 $entries=@((Get-Content -LiteralPath "$bin/shore-fix.json" -Raw | ConvertFrom-Json).psobject.Properties)
 if ($entries.Count -ne 24) {throw 'Incomplete shore shader manifest'}
 foreach ($entry in $entries) {
  $shader=Join-Path $ShaderPack ($entry.Name+'.compute.dxil')
  if ((Get-FileHash -LiteralPath $shader -Algorithm SHA256).Hash -ne $entry.Value.sha) {throw "Wrong shader $shader"}
 }
}
if (!$Game) { $Game=Read-Host 'Game folder or game_scarlett_master.exe' }
$Game=$Game.Trim().Trim('"')
if (!$Game) {throw 'Game path required'}
if (Test-Path -LiteralPath $Game -PathType Container) { $Game=Join-Path $Game 'game_scarlett_master.exe' }
$Game=(Resolve-Path -LiteralPath $Game).Path
$exe=Join-Path $bin 'larp.exe'
foreach($file in @($Game,$exe,"$bin\d3d12.dll","$bin\meshemu\corner.txt","$bin\meshemu\batch.txt")) {
 if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing $file"}
}
if (!(Test-Path -LiteralPath "$bin\meshemu\tools\meshemu-conv.exe")){
 Write-Warning 'No meshemu-conv.exe. Missing conversions may leave objects invisible.'
}
$envMap=@{
 LARP_VISIBILITY_DIAG=$(if($VisibilityDiag -or $env:LARP_VISIBILITY_DIAG -eq '1'){'1'}else{'0'})
 LARP_CULL_FIRST='1';LARP_BOUNDED_REFILL='1';LARP_COLD_SKIP='1';LARP_OPT_VIEW_MIRROR='1'
 LARP_VISIBILITY_ADAPTIVE='1';LARP_ROUTE_COST='0'
 LARP_NOMESH085_LIGHT='1';LARP_AMBIENT='0.72';LARP_AMBIENT_ASIDE='1';LARP_AMBIENT_ONCE='0'
 LARP_AMBIENT_SPECULAR='0.75,0.0';LARP_AMBIENT_SPECULAR_BOUND='1';LARP_AMBIENT_AIR='1'
 LARP_HOME=$bin;LARP_GAME_DIR=(Split-Path -Parent $game)
 LARP_DATA_DIR="$root\data";LARP_CACHE_DIR="$root\cache";LARP_PIPELINE_CACHE_DIR="$root\cache\pipelines"

 LARP_ALLOW_NO_RT='1';LARP_DSP_REVERB='1';LARP_SKIP_SHADOW_MESH='0';LARP_PROMPTS='auto'
 LARP_MESH_CORNER='1';LARP_MESH_SPLIT='1';LARP_HOST_FLOAT='1';LARP_DESCRIPTOR_STRIPES='2'
 LARP_ASYNC_COMPUTE='0';LARP_GPU_DETILE='1';LARP_WAVE_ROUTES='1';LARP_FAST_ADDRESS='1'
 LARP_PROFILE_TUNED='1';LARP_CORNER_PIXEL='1';LARP_SUBMIT_AHEAD='1';LARP_ARENA_KEEP='256'
 LARP_COPY_MEMO='1';LARP_DEFER_LISTS='1';LARP_TEXTURE_AT_CACHE='1';LARP_PACK_COPIES='1'
 LARP_SMALL_BUFFERS_PLACED='1';LARP_GEOMETRY_CHUNK_MB='1';LARP_PIPELINE_COMMIT_GUARD='1'
 LARP_PIPELINE_HOLD='drawn';LARP_DRIVER_CACHE_OPEN='0';LARP_KEEP_DRAWN_PIPELINES='1'
 LARP_PRELOAD_THREADS='12';LARP_PRELOAD_THREADS_MENU='16';LARP_DYNAMIC_CHUNK='128'
 LARP_TILE_HEAPS='1';LARP_DSTORAGE_SIDE_BY_SIDE='1';LARP_NATIVE_COMPUTE='1'
 LARP_PRECORNER_WIDE=$(if($LegacyPreCorner){'0'}else{'1'})
 LARP_PRECORNER='1';LARP_PRECORNER_INDIRECT='3';LARP_VISIBILITY_BUFFER='1'
 LARP_VISIBILITY_MIN_INDICES='65536';LARP_SCENE_VISIBILITY='1';LARP_CUTOUT_BATCH='1'
 LARP_VISIBILITY_WORLD='1';LARP_COMPUTE_MATERIAL='1';LARP_MESHLET_FILTER='8'
 LARP_LOG='warn,larp_gpu::ambient=info,larp_gpu::host=info,larp_gpu::perf_flags=info,larp_gpu::meshemu=info,larp_gpu::fsr=info,larp_gpu::dlss=info,larp_gpu::pipeline::make=info,larp_gpu::shader_replace=info'
}
if(Test-Path -LiteralPath "$bin\fsr\amd_fidelityfx_loader_dx12.dll"){ $envMap.LARP_FSR_PATH="$bin\fsr" }
if ($shore) {
 $envMap.LARP_SUBMIT_AHEAD='0'
 $envMap.LARP_ASYNC_RESIDENT='0'
 $envMap.LARP_D3D12_DRED='1'
}
if(Test-Path -LiteralPath $ShaderPack -PathType Container){
 $envMap.LARP_SHADER_REPLACE=(Resolve-Path -LiteralPath $ShaderPack).Path
} else { Write-Warning 'No shader pack found. Lighting and materials may differ.' }
$stamp=Get-Date -Format 'yyyyMMdd-HHmmss'
if($Measure){
 $envMap.LARP_ROUTE_COST='1'
 $envMap.LARP_CARD_TIMES='1'
 $envMap.LARP_GPU_PHASES='1'
 $envMap.LARP_CARD_CSV="$root\runs\$stamp"
 $envMap.LARP_LOG+=',larp_gpu::cardzones=info'
}
$runArgs=@('run',$Game,'--console','series-s','--execute','--stream-budget',"$StreamBudget")
Write-Host "Pascal | Series S | streaming $StreamBudget MiB | measurement $Measure"
Write-Host "Visibility diagnostics $($envMap.LARP_VISIBILITY_DIAG) | shaders $ShaderPack"
Write-Host "Executable $exe | cache $root\cache\pipelines"
if($CheckOnly){Write-Host 'Preflight OK';return}
foreach($dir in 'logs','data','cache\pipelines'){[IO.Directory]::CreateDirectory((Join-Path $root $dir))|Out-Null}
if(Get-Process -Name larp,vodka -ErrorAction SilentlyContinue){throw 'A game instance is already running.'}
$old=@{}
Get-ChildItem Env: | Where-Object Name -like 'LARP_*' | ForEach-Object {$old[$_.Name]=$_.Value}
$log=Join-Path $root "logs\$stamp-nomesh085-console.log"
$writer=[IO.StreamWriter]::new($log,$false,[Text.UTF8Encoding]::new($false))
$writer.AutoFlush=$true
Push-Location -LiteralPath $bin
try {
 foreach($k in $old.Keys){[Environment]::SetEnvironmentVariable($k,$null,'Process')}
 foreach($k in $envMap.Keys){[Environment]::SetEnvironmentVariable($k,$envMap[$k],'Process')}
 $ErrorActionPreference='Continue'
 & $exe @runArgs 2>&1 | ForEach-Object {$writer.WriteLine([string]$_);Write-Host ([string]$_)}
 $code=$LASTEXITCODE
} finally {
 $writer.Dispose()
 foreach($k in $envMap.Keys){[Environment]::SetEnvironmentVariable($k,$null,'Process')}
 foreach($k in $old.Keys){[Environment]::SetEnvironmentVariable($k,$old[$k],'Process')}
 Pop-Location
}
exit $code
