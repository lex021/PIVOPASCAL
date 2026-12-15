<#
.SYNOPSIS
Starts the game on a GTX 10 card with the settings tested on a GTX 1080. start-gtx10.cmd runs it.
.DESCRIPTION
The runtimes, the saves and the layer's settings (data\), the shader cache (cache\) and the log
(logs\play.log, the one before in logs\play-previous.log) stay in the folder above this script. The first time, it downloads the runtimes
(get-runtimes.ps1: Direct3D 12, FSR, SDL3), asks for the game (its MicrosoftGame.config names the .exe,
kept in game-path.txt) and writes the tested settings into data\<title id>\settings.ini. It never changes a
settings.ini that exists. On a PC with more than one graphics card, it sets Windows' graphics preference
for vodka.exe to high performance.
.PARAMETER Game
The game's folder, its MicrosoftGame.config or its .exe. Without it, the one in game-path.txt; without that,
the script asks.
#>
param([string]$Game)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $here 'vodka.exe'

function Stop-Here([string]$Message) {
    Write-Host ''
    Write-Host $Message -ForegroundColor Red
    exit 1
}

Write-Host 'VODKA for GTX 10 (Pascal)'
Write-Host ''
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    Stop-Here ("vodka.exe is not in $here.`n" +
        "Download vodka-gtx10-win64.zip from the Releases page (under Assets, not 'Source code') and extract all of it.")
}
# Start-Process (Windows PowerShell 5.1) reads these as wildcards in the folder's path and cannot start vodka.exe.
if ($here -match '[\[\]`]') {
    Stop-Here ("This folder's path has [ or ] in it, and vodka.exe cannot be started from there:`n  $here`n" +
        'Rename the folder without them, for example C:\Games\vodka-gtx10, and start again.')
}
try {
    $probe = Join-Path $here 'write-test.tmp'
    [IO.File]::WriteAllText($probe, '')
    Remove-Item -LiteralPath $probe
} catch {
    Stop-Here ("Windows does not let this folder be written to:`n  $here`n" +
        'Extract the zip into a folder of your own, such as C:\Games\vodka-gtx10 (not Program Files), and start again.')
}

# vodka.exe needs the Visual C++ runtime (64-bit: from a 32-bit PowerShell, System32 is Sysnative).
$system = if ([Environment]::Is64BitProcess) { [Environment]::GetFolderPath('System') } else { Join-Path $env:SystemRoot 'Sysnative' }
foreach ($dll in 'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll') {
    if (-not (Test-Path -LiteralPath (Join-Path $system $dll))) {
        Stop-Here ("The Microsoft Visual C++ 2015-2022 x64 runtime is missing. Install it from`n" +
            "  https://aka.ms/vs/17/release/vc_redist.x64.exe`nand start again.")
    }
}

try {
    $cards = @(Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name } | Where-Object { $_ })
    Write-Host "Graphics card: $($cards -join ', ')"
    if (-not ($cards -match 'GTX 10[5-8]0|GT 1030|TITAN Xp?\b|Quadro P')) {
        Write-Host 'This build is made for GTX 10 cards, and was tested only on a GTX 1080.' -ForegroundColor Yellow
    }
    # Windows' per-app graphics preference (Settings > System > Display > Graphics), as High performance:
    # vodka.exe takes the default adapter, which on a laptop is usually the integrated one.
    if ($cards.Count -gt 1 -and ($cards -match 'NVIDIA')) {
        # The value lists the app's options, as 'Name=value;' each: only GpuPreference changes.
        $key = 'HKCU:\Software\Microsoft\DirectX\UserGpuPreferences'
        $now = "$((Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue).$exe)"
        if ($now -notmatch '(^|;)GpuPreference=2;') {
            $others = @($now -split ';' | Where-Object { $_ -and $_ -notlike 'GpuPreference=*' })
            $value = (@($others) + 'GpuPreference=2' | ForEach-Object { "$_;" }) -join ''
            if (-not (Test-Path -LiteralPath $key)) { New-Item -Path $key | Out-Null }
            New-ItemProperty -LiteralPath $key -Name $exe -Value $value -PropertyType String -Force | Out-Null
            Write-Host 'More than one graphics card: Windows now runs vodka.exe on the high-performance one.'
        }
    }
} catch { }

# Runtimes, from their makers; get-runtimes.ps1 checks their SHA-256 hashes.
$runtimeFiles = [ordered]@{ D3D12 = 'D3D12\D3D12Core.dll'; FSR = 'fsr\amd_fidelityfx_loader_dx12.dll'; SDL3 = 'SDL3.dll' }
$need = @($runtimeFiles.Keys | Where-Object { -not (Test-Path -LiteralPath (Join-Path $here $runtimeFiles[$_])) })
if ($need) {
    Write-Host "Downloading $($need -join ', ') (only this time)..."
    try {
        & (Join-Path $PSScriptRoot 'get-runtimes.ps1') -Destination $here -Components $need
    } catch {
        Stop-Here "The download failed: $($_.Exception.Message)`nCheck the internet connection and start again."
    }
    foreach ($file in $runtimeFiles.Values) {
        if (-not (Test-Path -LiteralPath (Join-Path $here $file))) {
            Stop-Here "$file is still missing after the download. Check the internet connection and start again."
        }
    }
}

# The game: its folder's MicrosoftGame.config names the .exe and the title id.
function Find-Game([string]$Pick) {
    $Pick = "$Pick".Trim().Trim('"').Trim()
    if (-not $Pick) { return $null }
    if (Test-Path -LiteralPath $Pick -PathType Container) { $dir = $Pick; $name = '' }
    elseif (Test-Path -LiteralPath $Pick -PathType Leaf) { $dir = Split-Path -Parent $Pick; $name = Split-Path -Leaf $Pick }
    else { Write-Host "Not found: $Pick" -ForegroundColor Yellow; return $null }
    $dir = (Resolve-Path -LiteralPath $dir).ProviderPath
    $config = Join-Path $dir 'MicrosoftGame.config'
    if (-not (Test-Path -LiteralPath $config -PathType Leaf)) {
        Write-Host "No MicrosoftGame.config in $dir. Choose the folder of the game's Xbox Series version." -ForegroundColor Yellow
        return $null
    }
    try {
        # The XML reader takes the file's own encoding (a BOM or its declaration, else UTF-8).
        $xml = New-Object Xml.XmlDocument
        $xml.Load($config)
    } catch {
        Write-Host "MicrosoftGame.config in $dir cannot be read." -ForegroundColor Yellow
        return $null
    }
    $list = @($xml.SelectNodes("//*[local-name()='ExecutableList']/*[local-name()='Executable']"))
    $entry = @($list | Where-Object { $_.GetAttribute('Name') -ieq $name })[0]
    if (-not $entry) { $entry = @($list | Where-Object { $_.GetAttribute('TargetDeviceFamily') -ieq 'Scarlett' })[0] }
    if (-not $entry) { $entry = $list[0] }
    if (-not $entry) {
        Write-Host "MicrosoftGame.config in $dir names no .exe." -ForegroundColor Yellow
        return $null
    }
    if ($entry.GetAttribute('TargetDeviceFamily') -ieq 'PC') {
        Write-Host "The MicrosoftGame.config in $dir is the PC version's. Choose the folder of the game's Xbox Series version." -ForegroundColor Yellow
        return $null
    }
    $path = Join-Path $dir $entry.GetAttribute('Name')
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        Write-Host "The game's $($entry.GetAttribute('Name')) is missing in $dir." -ForegroundColor Yellow
        return $null
    }
    $id = $null
    $node = $xml.SelectSingleNode("/*[local-name()='Game']/*[local-name()='TitleId']")
    if ($node) { try { $id = '{0:X8}' -f [Convert]::ToUInt32($node.InnerText.Trim(), 16) } catch { } }
    [pscustomobject]@{ Exe = (Resolve-Path -LiteralPath $path).ProviderPath; Dir = $dir; TitleId = $id }
}

# A window to open a file, in front of this one.
function Select-GameFile {
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $dialog = New-Object System.Windows.Forms.OpenFileDialog
        $dialog.Title = "Choose the game: open MicrosoftGame.config in the game's folder"
        $dialog.Filter = 'MicrosoftGame.config|MicrosoftGame.config|Programs (*.exe)|*.exe'
        $owner = New-Object System.Windows.Forms.Form -Property @{ TopMost = $true; ShowInTaskbar = $false }
        try {
            if ($dialog.ShowDialog($owner) -eq [System.Windows.Forms.DialogResult]::OK) { return $dialog.FileName }
        } finally { $owner.Dispose() }
    } catch { }
    $null
}

$gameFile = Join-Path $here 'game-path.txt'
$found = $null
if ($Game) { $found = Find-Game $Game }
if (-not $found -and (Test-Path -LiteralPath $gameFile)) { $found = Find-Game (Get-Content -LiteralPath $gameFile -TotalCount 1) }
if (-not $found) {
    Write-Host ''
    Write-Host "Choose the game: in the window that opens, go to the game's folder and open MicrosoftGame.config."
    $pick = Select-GameFile
    if ($pick) { $found = Find-Game $pick }
    $tries = 0
    while (-not $found) {
        if (++$tries -gt 3) { Stop-Here 'No game was chosen. Start again to choose it.' }
        Write-Host "Or type or paste the game's folder here, then press Enter:"
        $line = "$(Read-Host)"
        if (-not $line.Trim()) { Stop-Here 'No game was chosen. Start again to choose it.' }
        $found = Find-Game $line
    }
}
Set-Content -LiteralPath $gameFile -Value $found.Exe -Encoding UTF8
if (($here.TrimEnd('\') + '\').StartsWith($found.Dir.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    Write-Host 'This folder is the game folder or inside it. Move it out if the game does not start.' -ForegroundColor Yellow
}

# The tested settings, once, in the title's folder of data\ (named by its title id, as vodka.exe names it).
$data = Join-Path $here 'data'
if ($found.TitleId) {
    $settings = Join-Path (Join-Path $data $found.TitleId) 'settings.ini'
    if (-not (Test-Path -LiteralPath $settings)) {
        $preset = @'
; Written once by start-gtx10.cmd: the settings tested on a GTX 1080 (Series S profile).
; F10 in the game changes them and writes here. Delete this file and the next start
; of start-gtx10.cmd writes these again.

[picture]
frame_rate = 60
upscaler = fsr
upscaler_mode = performance
upscaler_sharpening = 0.3
frame_generation = 2x
frame_generator = fsr
texture_detail = 1 level down
hdr = off

[untested]
global_illumination_quality = medium
lod_scale = 0.75
grass_lod = 0.5
directional_shadow_quality = low
shadow_soft_shadows = low
directional_screen_space_shadow_quality = 0
reflection_quality = low
subsurface_scatter_quality = low
volumetrics_quality = low
rt_directional_shadows = low
rt_local_shadows = low
rt_dynamic_shadows = off
rt_lod_light_shadows = off
'@
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $settings) | Out-Null
        [IO.File]::WriteAllText($settings, ($preset -replace "`r?`n", "`r`n") + "`r`n", (New-Object Text.UTF8Encoding($false)))
        Write-Host "Wrote the tested settings: $settings"
    }
} else {
    Write-Host 'MicrosoftGame.config has no title id: the settings start at their defaults.' -ForegroundColor Yellow
}

# Launch, as an Xbox Series S: the Series X profile ran out of the 8 GB card's memory.
$env:LARP_DATA_DIR = $data
$env:LARP_CACHE_DIR = Join-Path $here 'cache'
$env:LARP_FSR_PATH = Join-Path $here 'fsr'
if (-not $env:LARP_RESOLUTION) { $env:LARP_RESOLUTION = '1920x1080' }
$logs = Join-Path $here 'logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null
$log = Join-Path $logs 'play.log'
$out = Join-Path $logs 'play-out.log'

# One log: what vodka.exe printed (play-out.log), then its messages, warnings and errors, which go
# straight into play.log, so they are there even when this window was closed during the game.
function Join-Log {
    if (-not (Test-Path -LiteralPath $out)) { return }
    $joined = "$log.tmp"
    $to = [IO.File]::Create($joined)
    try {
        foreach ($part in $out, $log) {
            if (Test-Path -LiteralPath $part) {
                $from = [IO.File]::OpenRead($part)
                try { $from.CopyTo($to) } finally { $from.Dispose() }
            }
        }
    } finally { $to.Dispose() }
    Move-Item -LiteralPath $joined -Destination $log -Force
    Remove-Item -LiteralPath $out
}

# The last game's log, joined if its window was closed, stays as play-previous.log.
try {
    Join-Log
    if (Test-Path -LiteralPath $log) { Move-Item -LiteralPath $log -Destination (Join-Path $logs 'play-previous.log') -Force }
} catch { }

Write-Host ''
Write-Host "Game: $($found.Exe)"
Write-Host "Log:  $log"
Write-Host ''
Write-Host 'The first start builds shaders for about 20 minutes (longer with fewer CPU cores) while the start screen shows. It is not frozen.'
Write-Host 'Later starts take from about 12 seconds to about a minute. F10: settings. F9: frame rate.'
Write-Host 'Keep this window open while you play: closing it closes the game. You can minimize it.'
Set-Location -LiteralPath $here
$arguments = @('run', "`"$($found.Exe)`"", '--execute', '--console', 'series-s', '--', '-skipToIIS')
try {
    # -Wait also waits for a vodka.exe the title starts again (XLaunchNewGame).
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $out -RedirectStandardError $log
} catch {
    Stop-Here ("Windows did not let vodka.exe start: $($_.Exception.Message)`n" +
        "Smart App Control or an antivirus may have blocked it. See 'Something goes wrong?' in README.md.")
}
$code = $p.ExitCode

try { Join-Log } catch { }

Write-Host ''
if ($code -eq 0) {
    Write-Host 'The game closed.'
} else {
    Write-Host ('The game closed with code 0x{0:X8}. The end of logs\play.log:' -f $code) -ForegroundColor Yellow
    Get-Content -LiteralPath $log -Encoding UTF8 -Tail 8 -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "  $_" }
    Write-Host 'To choose the game again, delete game-path.txt. To report a problem, attach logs\play.log.'
}
exit $code
