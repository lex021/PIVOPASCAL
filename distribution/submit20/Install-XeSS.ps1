param([string]$Archive, [switch]$VerifyOnly)
$ErrorActionPreference = 'Stop'
$dst = Join-Path $PSScriptRoot 'xess'
$pins = @{
    'bin/libxess.dll' = '251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7'
    'bin/libxess_fg.dll' = 'ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27'
    'bin/libxell.dll' = 'd2030dcd694fda8f2ec7e044b13e6db8f0b56d4ba9113a5efad334e3f3ded8c7'
    'LICENSE.txt' = '784be42c39a4a4d03cf85d88e15e59d75828fca773ce45b8dbfffbd7eaf208df'
}
function Assert-Hash($File, $Expected) {
    if ((Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -ne $Expected) {
        throw "Unexpected SHA256 for $File. Check Intel XeSS SDK 3.0.2."
    }
}
if (Test-Path -LiteralPath $dst) {
    foreach ($key in $pins.Keys) {
        Assert-Hash (Join-Path $dst ([IO.Path]::GetFileName($key))) $pins[$key]
    }
    return
}
if ($VerifyOnly) { throw 'XeSS is missing. Run Install-XeSS.ps1 first.' }
Add-Type -AssemblyName System.IO.Compression.FileSystem
$tmp = Join-Path $PSScriptRoot ('.xess-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($tmp)
try {
    if (!$Archive) {
        $Archive = Join-Path $tmp 'sdk.zip'
        $ProgressPreference = 'SilentlyContinue'
        Write-Host 'Downloading Intel XeSS SDK 3.0.2 ...'
        Invoke-WebRequest -UseBasicParsing -Uri 'https://github.com/intel/xess/releases/download/v3.0.2/XeSS_SDK_3.0.2.zip' -OutFile $Archive
    }
    $Archive = (Get-Item -LiteralPath $Archive).FullName
    Assert-Hash $Archive '88b8a373f30e33f3558a77a93e634f11b8132fc3047ea1a8edeead32b8471990'
    $stage = Join-Path $tmp 'xess'
    [void][IO.Directory]::CreateDirectory($stage)
    $zip = [IO.Compression.ZipFile]::OpenRead($Archive)
    try {
        foreach ($key in $pins.Keys) {
            $file = Join-Path $stage ([IO.Path]::GetFileName($key))
            [IO.Compression.ZipFileExtensions]::ExtractToFile($zip.GetEntry($key), $file)
            Assert-Hash $file $pins[$key]
        }
    } finally { $zip.Dispose() }
    [IO.Directory]::Move($stage, $dst)
} finally {
    if ([IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($tmp)) -eq $PSScriptRoot -and (Split-Path $tmp -Leaf) -match '^\.xess-[a-f0-9]{32}$') {
        Remove-Item -LiteralPath $tmp -Recurse -Force
    }
}
