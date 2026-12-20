param([string]$GamePath, [switch]$CheckOnly, [switch]$MemoryReport,
    [ValidateSet('fsr','xess')][string]$Upscaler, [ValidateSet(0,2,3,4)][int]$MVFG = 0)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
$ru = [Globalization.CultureInfo]::CurrentUICulture.TwoLetterISOLanguageName -eq 'ru'
function Resolve-GameFile([string]$InputPath) {
    $path = $InputPath.Trim().Trim('"').Trim()
    if (!$path) { return }
    if (Test-Path -LiteralPath $path -PathType Container) {
        $path = Join-Path $path 'game_scarlett_master.exe'
    }
    if ((Test-Path -LiteralPath $path -PathType Leaf) -and
        [IO.Path]::GetFileName($path) -ieq 'game_scarlett_master.exe') {
        return (Get-Item -LiteralPath $path).FullName
    }
}
foreach ($name in 'vodka.exe','SDL3.dll','D3D12\D3D12Core.dll','fsr\amd_fidelityfx_loader_dx12.dll','profile.ini','bindings.ini','shader-replace\no-rt') {
    if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot $name))) { throw "Missing $name. Extract the complete ZIP." }
}
Write-Host 'PIVOPASCAL  v0.7.0  |  Submit20-23  |  VRAM Guard  |  GTX 10' -ForegroundColor Magenta
if (!$GamePath -and (Test-Path -LiteralPath "$PSScriptRoot\game.txt" -PathType Leaf)) {
    $GamePath = Get-Content -LiteralPath "$PSScriptRoot\game.txt" -Raw -Encoding UTF8
}
$game = Resolve-GameFile $GamePath
while (!$game) {
    if ($CheckOnly) { throw 'Invalid game path' }
    $prompt = if ($ru) {'Путь к папке игры или game_scarlett_master.exe (Enter для выхода)'} else {'Game folder or game_scarlett_master.exe (Enter to quit)'}
    $answer = Read-Host $prompt
    if (!$answer) { exit 0 }
    $game = Resolve-GameFile $answer
    if (!$game) { Write-Host 'game_scarlett_master.exe ?' -ForegroundColor Yellow }
}
$shadowSkip = if ($env:LARP_SKIP_SHADOW_MESH -eq 'far') { 'far' } else { 'off' }
if ($MVFG -and !$Upscaler) { throw 'Select -Upscaler fsr or xess with -MVFG.' }
if ($Upscaler -eq 'xess') { & "$PSScriptRoot\Install-XeSS.ps1" -VerifyOnly:$CheckOnly }
# The CMD starts a dedicated PowerShell process. Changes stay inside it.
$optOuts = @(
    'LARP_MESH_SINGLE_WRITE', 'LARP_MESH_COMPACT_DEPTH', 'LARP_MESH_CHAIN_WINDOWS', 'LARP_HEAP_SCATTER_PAIRED',
    'LARP_MESH_SCOPED_HEADERS', 'LARP_MESH_LEAN_VERTEX', 'LARP_MESH_LIVE_STORES',
    'LARP_ALIAS_PACK_TAILS', 'LARP_PLACED_UNMAP_EVICT'
)
Get-ChildItem Env: | Where-Object {
    $_.Name -like 'LARP_*' -and !($_.Name -in $optOuts -and $_.Value -eq '0')
} | ForEach-Object {
    [Environment]::SetEnvironmentVariable($_.Name, $null, 'Process')
}
$env:LARP_GAME_DIR = Split-Path -Parent $game
$env:LARP_DATA_DIR = Join-Path $PSScriptRoot 'data'
$env:LARP_CACHE_DIR = Join-Path $PSScriptRoot 'cache'
$env:LARP_SHADER_REPLACE = Join-Path $PSScriptRoot 'shader-replace'
$env:LARP_FSR_PATH = Join-Path $PSScriptRoot 'fsr'
if (Test-Path -LiteralPath "$PSScriptRoot\xess\libxess.dll") { $env:LARP_XESS_PATH = Join-Path $PSScriptRoot 'xess' }
# A normal launch follows F10. Only explicitly named presets request an override.
if ($Upscaler) {
    $env:LARP_UPSCALER = $Upscaler
    $env:LARP_FRAME_GENERATION = "$MVFG"
    $env:LARP_XESS_FG = '0'
    $env:LARP_FRAME_GENERATOR = if ($MVFG) { 'mvfg' } else { 'fsr' }
    Write-Host "Upscaler $Upscaler | MVFG $MVFG"
}
$env:LARP_LOG = 'off'
$env:RUST_LOG = 'off'
$env:LARP_SKIP_SHADOW_MESH = $shadowSkip
$env:LARP_HEAP_SCATTER = '1'
$env:LARP_DSTORAGE_STORE_ZLIB = '1'
$env:LARP_SUBMIT_AHEAD = '1'
$env:LARP_EARLY_DEPTH_RECOVER = '1'
$env:LARP_DYNAMIC_LPT = 'dynamic'
$env:LARP_SUBRENDER_LPT = 'dynamic'
$env:LARP_LPT_DYNAMIC_POP = '1'
$env:LARP_AUDIO_CORES = 'primary'
$env:LARP_MNK_BINDINGS = Join-Path $PSScriptRoot 'bindings.ini'
$env:LARP_NO_LIVE_QUADS = '35dff73759428365,43fc2af1f70920f1,59b1ba494f18c894,b37565055f2f7d3b,c10e7d95d8266d2a'
$env:LARP_AMBIENT = '0.72'
$env:LARP_AMBIENT_SPECULAR = '0.75,0'
$env:LARP_AMBIENT_SPECULAR_FILL = '1'
$env:LARP_AMBIENT_ASIDE = '1'
$env:LARP_AMBIENT_SOFT = '1'
$env:LARP_GPU_DETILE = '1'
$env:LARP_VIEW_REUSE = '1'
$env:LARP_DEFER_CLOSE = '1'
$env:LARP_DXCACHE_WARM = '1'
$env:LARP_MESH_VS_MODE = '1'
$env:LARP_NATIVE_CORNER = '1'
$env:LARP_MESH_BATCH = '1'
$env:LARP_MESH_RESIDENCY = '1'
# The runtime adjusts the default window count to the VRAM budget.
$env:LARP_MESH_WINDOWS = '24'
$env:LARP_MESH_SHARED_INDICES = '1'
$env:LARP_MESH_WINDOW_MIB = '32'
$env:LARP_CARD_TABLES = '1'
$env:LARP_SEND_AS_PREPARED = '1'
$env:LARP_SEND_AS_PREPARED_PARTS = '3'
$env:LARP_COPY_SLAB = '1'
$env:LARP_COPY_SLAB_REUSE = '1'
$env:LARP_RESIDENCY_ALIAS_POOL = '1'
$env:LARP_COMPACT_TEXTURES = '1'
$env:LARP_SEND_AS_PREPARED_MAX_INFLIGHT = '2'
$env:LARP_DSTORAGE_ZLIB_CAP_MB = '8192'
$env:LARP_UNIFORM_FIRST_LANE = '0'
$env:LARP_LOOP_EXIT = '0'
# Leave screen probes off, keeping both irradiance-cache passes active.
$env:LARP_RESTORE_INDIRECT = 'b58eb3ca6ee46427,f607780aa8e502d0'
$env:LARP_SKIP_PIPELINES = 'f22a76fcb967ee59'
$env:LARP_LIGHT_WAVES = '1'
$env:LARP_WARM_MANIFEST = '1'
if ($CheckOnly) { Write-Host "OK | Skip shadow mesh $shadowSkip | Upscaler $Upscaler | MVFG $MVFG"; exit 0 }
if (Get-Process -Name vodka,larp,vodka-quiet,vodka-turbo,vodka-vram-guard,vodka-vram-recovery -ErrorAction SilentlyContinue) { throw 'Close the running game first.' }
$profile = Join-Path $PSScriptRoot 'data\7952987A'
[void][IO.Directory]::CreateDirectory($profile)
[void][IO.Directory]::CreateDirectory((Join-Path $PSScriptRoot 'cache'))
$ini = Join-Path $profile 'settings.ini'
if (!(Test-Path -LiteralPath $ini)) { Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'profile.ini') -Destination $ini }
if ($MemoryReport) {
    $logDir = Join-Path $PSScriptRoot 'logs'
    [void][IO.Directory]::CreateDirectory($logDir)
    $env:LARP_MEMORY_CSV = Join-Path $logDir ("memory-{0:yyyyMMdd-HHmmss}.csv" -f (Get-Date))
}
$launchArgs = @('run', $game, '--execute', '--console', 'series-s', '--', '-skipToIIS')
& "$PSScriptRoot\vodka.exe" @launchArgs
exit $LASTEXITCODE
