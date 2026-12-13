param([string]$Dxc='dxc.exe',[Parameter(Mandatory)][string]$Manifest,[Parameter(Mandatory)][string]$Pairs)
$ErrorActionPreference='Stop'
$files=Get-Content -LiteralPath $Pairs
foreach($line in Get-Content -LiteralPath $Manifest){
    $mesh,$pixel,$key=$line -split '\s+'
    $paths=@($files | Where-Object { $_.Contains($key) })
    if($paths.Count -ne 1){throw "Missing or ambiguous pair $key"}
    $code=& $Dxc -dumpbin ($paths[0].Split('|')[1])
    if($LASTEXITCODE){throw "Failed disassembly $pixel"}
    $defs=@{}
    $pending=[Collections.Generic.Stack[string]]::new()
    $kills=0
    foreach($instr in $code){
        if($instr -match '^\s*(%\d+) = (.*)$'){$defs[$Matches[1]]=$Matches[2]}
        if($instr -match 'call void @dx.op.discard'){ $kills++;$pending.Push($instr) }
    }
    # Lower bound only. Branch predicates and aliases require full CFG analysis.
    $seen=@{}
    $samples=0
    while($pending.Count){
        foreach($m in [regex]::Matches($pending.Pop(),'%\d+')){
            $k=$m.Value
            if($seen.ContainsKey($k) -or !$defs.ContainsKey($k)){continue}
            $seen[$k]=$true
            if($defs[$k] -match 'call .*@dx.op.(sample|textureLoad|textureGather)'){$samples++}
            $pending.Push($defs[$k])
        }
    }
    [pscustomobject]@{Mesh=$mesh;Pixel=$pixel;Discard=$kills;SliceOps=$seen.Count;SliceTextureOps=$samples;TotalTextureOps=@($code -match 'call .*@dx.op.(sample|textureLoad|textureGather)').Count;SideEffects=@($code -match 'call .*@dx.op.(atomic|bufferStore|textureStore|rawBufferStore)').Count}
}