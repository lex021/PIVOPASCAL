param([string]$GamePath, [switch]$CheckOnly)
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
foreach ($name in 'vodka.exe','SDL3.dll','D3D12\D3D12Core.dll','fsr\amd_fidelityfx_loader_dx12.dll','profile.ini','shader-replace\no-rt') {
    if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot $name))) { throw "Missing $name. Extract the complete ZIP." }
}
Write-Host 'PIVOPASCAL  v0.2.0  |  Submit20 Hybrid  |  GTX 10' -ForegroundColor Magenta
$game = Resolve-GameFile $GamePath
while (!$game) {
    if ($CheckOnly) { throw 'Invalid game path' }
    $prompt = if ($ru) {'Путь к папке игры или game_scarlett_master.exe (Enter для выхода)'} else {'Game folder or game_scarlett_master.exe (Enter to quit)'}
    $answer = Read-Host $prompt
    if (!$answer) { exit 0 }
    $game = Resolve-GameFile $answer
    if (!$game) { Write-Host 'game_scarlett_master.exe ?' -ForegroundColor Yellow }
}
if ($CheckOnly) { Write-Host 'OK'; exit 0 }
if (Get-Process -Name vodka,larp -ErrorAction SilentlyContinue) { throw 'Close the running game first.' }
$profile = Join-Path $PSScriptRoot 'data\7952987A'
[void][IO.Directory]::CreateDirectory($profile)
[void][IO.Directory]::CreateDirectory((Join-Path $PSScriptRoot 'cache'))
$ini = Join-Path $profile 'settings.ini'
if (!(Test-Path -LiteralPath $ini)) { Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'profile.ini') -Destination $ini }
# The CMD starts a dedicated PowerShell process. Changes stay inside it.
Get-ChildItem Env: | Where-Object Name -like 'LARP_*' | ForEach-Object {
    [Environment]::SetEnvironmentVariable($_.Name, $null, 'Process')
}
$env:LARP_GAME_DIR = Split-Path -Parent $game
$env:LARP_DATA_DIR = Join-Path $PSScriptRoot 'data'
$env:LARP_CACHE_DIR = Join-Path $PSScriptRoot 'cache'
$env:LARP_SHADER_REPLACE = Join-Path $PSScriptRoot 'shader-replace'
$env:LARP_FSR_PATH = Join-Path $PSScriptRoot 'fsr'
$env:LARP_RESOLUTION = '1920x1080'
$env:LARP_LOG = 'off'
$env:LARP_SUBMIT_AHEAD = '1'
$env:LARP_MESH_VS_MODE = '1'
$env:LARP_MESH_BATCH = '1'
$env:LARP_MESH_WINDOWS = '24'
$env:LARP_MESH_WINDOW_MIB = '32'
$env:LARP_CARD_TABLES = '1'
$env:LARP_SEND_AS_PREPARED = '1'
$env:LARP_SEND_AS_PREPARED_PARTS = '3'
$env:LARP_WARM_MANIFEST = '1'
$launchArgs = @('run', $game, '--execute', '--console', 'series-s', '--', '-skipToIIS')
& "$PSScriptRoot\vodka.exe" @launchArgs
exit $LASTEXITCODE
