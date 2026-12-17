param([switch]$Disable, [string]$Root = $PSScriptRoot)
$ErrorActionPreference = 'Stop'
if (Get-Process larp -ErrorAction SilentlyContinue) { throw 'Close LARP before switching Corner variants.' }
$cache = Join-Path $Root 'bin-corner\meshemu\cache'
$pairs = @(
    'fe37198b455e52685de6f20cff26f913_f73c5ed2bffc9f7cc252e45f29443b37',
    'db43e2068eeff61f7f21187d9bfed0e9_e1452e5b87e3c15ee0717505055510d8'
)
foreach ($pair in $pairs) {
    $base = Join-Path $cache $pair
    if (!(Test-Path -LiteralPath "$base.cv11.dxil") -or !(Test-Path -LiteralPath "$base.meta10")) { throw "Missing variant for $pair" }
    if ($Disable) {
        if (Test-Path -LiteralPath "$base.meta11") { [IO.File]::Move("$base.meta11","$base.meta11.disabled") }
    } elseif (Test-Path -LiteralPath "$base.meta11.disabled") {
        [IO.File]::Move("$base.meta11.disabled","$base.meta11")
    }
    Write-Host "$pair Corner: $(Test-Path -LiteralPath "$base.meta11")"
}