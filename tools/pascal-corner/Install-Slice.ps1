param([Parameter(Mandatory)]$Converter)
$ErrorActionPreference = 'Stop'
$src = Join-Path $Converter 'src'
$main = Join-Path $src 'main.rs'
$ir = Join-Path $src 'ir.rs'
$text = [IO.File]::ReadAllText($ir)
if (!$text.Contains('    f.extend(a);') -or [IO.File]::ReadAllText($main).Contains('mod slice;')) { throw 'Expected a fresh Corner converter with special.rs applied' }
Copy-Item (Join-Path $PSScriptRoot 'slice.rs') $src
[IO.File]::AppendAllText($main,"`nmod slice;`n")
[IO.File]::WriteAllText($ir,$text.Replace('    f.extend(a);','    f.extend(if std::env::var_os("CORNER_REFERENCE").is_some() {a} else {crate::slice::slice(a)});'))
