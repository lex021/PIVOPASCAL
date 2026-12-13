param([switch]$DepthOnly,[string]$Converter,[string]$Manifest,[string]$Pairs,[string]$Output)
$ErrorActionPreference='Stop'
$files=Get-Content -LiteralPath $Pairs
$jobs=foreach($line in Get-Content -LiteralPath $Manifest){
    $mesh,$pixel,$key=$line -split '\s+'
    $paths=@($files | Where-Object { $_.Contains($key) })
    if($paths.Count -ne 1){throw "Missing or ambiguous pair $key"}
    $vs,$ps=$paths[0].Split('|')
    $base=Join-Path $Output "$mesh-$pixel"
    & $Converter disasm $ps "$base.ll"
    if($LASTEXITCODE){throw "Disassembly failed for $pixel"}
    $ir=[IO.File]::ReadAllText("$base.ll").Replace("`r","")
    if($ir -match 'call .*@dx.op.(atomic|bufferStore|textureStore|rawBufferStore)|!"SV_(Depth(?!LessEqual)|Coverage|PrimitiveID)'){throw "Unsupported effects $pixel"}
    if($ir -notmatch '!\d+ = !\{void \(\)\* @main, !"main", (!\d+),'){throw 'entry point'}
    $sig=$Matches[1]
    if($ir -notmatch "(?m)^$sig = !\{(!\d+), (!\d+|null), null\}"){throw 'signature'}
    $inputs=$Matches[1]
    if($ir -notmatch "(?m)^$inputs = !\{([^}]+)\}"){throw 'inputs'}
    $fields=$Matches[1]
    $refs=$fields.Split(',')
    $reg=0
    foreach($ref in $refs){
        if($ir -notmatch ('(?m)^'+$ref.Trim()+' = !\{.*?, i32 (\d+), i8 \d+, i32 (\d+), i8 \d+, (?:!\d+|null)\}')){throw "field $ref"}
        $reg=[Math]::Max($reg,([int]$Matches[1]+[int]$Matches[2]))
    }
    if($reg -ge 32){throw 'register limit'}
    $idx=$refs.Count
    $ir=$ir.Replace("$inputs = !{$fields}","$inputs = !{$fields, !90001}")
    $ir=[regex]::Replace($ir,"(?m)^$sig = .*","$sig = !{$inputs, !90002, null}")
    $ir+="`n!90001 = !{i32 $idx, !`"SV_PrimitiveID`", i8 5, i8 10, !90003, i8 1, i32 1, i8 1, i32 $reg, i8 0, !90004}
!90002 = !{!90005}
!90003 = !{i32 0}
!90004 = !{i32 3, i32 1}
!90005 = !{i32 0, !`"SV_Target`", i8 5, i8 16, !90003, i8 0, i32 1, i8 1, i32 0, i8 0, !90004}
"
    $decl=''
    if(!$ir.Contains('declare i32 @dx.op.loadInput.i32')){$decl+="declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #0`n"}
    if(!$ir.Contains('declare void @dx.op.storeOutput.i32')){$decl+="declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #2`n"}
    $ir=$ir.Replace('define void @main() {',($decl+"define void @main() {`n  %visibilityPrim = call i32 @dx.op.loadInput.i32(i32 4, i32 $idx, i32 0, i8 0, i32 undef)`n  %visibilityId = add i32 %visibilityPrim, 1"))
    if($ir.Contains('!"SV_DepthLessEqual"')){
        if($ir -notmatch '(?m)^(!\d+) = !\{i32 3, !"SV_DepthLessEqual"'){throw 'unexpected conservative depth signature'}
        $ir=$ir.Replace('!90002 = !{!90005}',"!90002 = !{!90005, $($Matches[1])}").Replace('i32 3, !"SV_DepthLessEqual"','i32 1, !"SV_DepthLessEqual"')
        $ir=[regex]::Replace($ir,'(?m)^  call void @dx.op.storeOutput.f32\(i32 5, i32 [012],.*\n','')
        $ir=$ir.Replace('storeOutput.f32(i32 5, i32 3,','storeOutput.f32(i32 5, i32 1,')
    } else {
        $ir=[regex]::Replace($ir,'(?m)^  call void @dx.op.storeOutput\..*\n','')
    $ir=[regex]::Replace($ir,'(?m)^declare void @dx.op.storeOutput\.f32.*\n','')
    }
    # Preserve the title's early return without exports. Only the normal exit writes an ID.
    $last=$ir.LastIndexOf('  ret void')
    if($last -lt $ir.LastIndexOf('  call void @dx.op.discard')){throw 'exit'}
    $ir=$ir.Insert($last,"  call void @dx.op.storeOutput.i32(i32 5, i32 0, i32 0, i8 0, i32 %visibilityId)`n")
    if($DepthOnly){
        $ir=$ir.Replace("$inputs = !{$fields, !90001}","$inputs = !{$fields}")
        $ir=[regex]::Replace($ir,'(?m)^  (%visibility.*|call void @dx.op.storeOutput.i32.*)\n','')
        if($ir.Contains('!"SV_DepthLessEqual"')){
            $ir=$ir.Replace('!90002 = !{!90005, ','!90002 = !{').Replace('i32 1, !"SV_DepthLessEqual"','i32 0, !"SV_DepthLessEqual"')
            $ir=$ir.Replace('storeOutput.f32(i32 5, i32 1,','storeOutput.f32(i32 5, i32 0,')
        }else{$ir=$ir.Replace("$sig = !{$inputs, !90002, null}","$sig = !{$inputs, null, null}")}
        $base=Join-Path $Output $key
    }
    # Traverse SSA from control flow, exports and side effects. Keep branch and
    # loop structure intact. Only trim pure calculations for removed MRT outputs.
    $lines=$ir.Split("`n")
    $defs=@{}
    $live=@{}
    $work=[Collections.Generic.Stack[string]]::new()
    foreach($row in $lines){
        if($row -match '^  (%\d+) = (.*)$'){
            $defs[$Matches[1]]=$Matches[2]
        } elseif($row -match '^  (br |call |switch |ret |store |%visibility)'){$work.Push($row)}
    }
    while($work.Count){
        foreach($m in [regex]::Matches($work.Pop(),'%\d+')){
            $k=$m.Value
            if($defs.ContainsKey($k) -and !$live.ContainsKey($k)){
                $live[$k]=$true
                $work.Push($defs[$k])
            }
        }
    }
    $map=@{}
    $next=1
    $kept=foreach($row in $lines){
        if($row -match '^  (%\d+) = '){
            $k=$Matches[1]
            if(!$live.ContainsKey($k)){continue}
            $map[$k]='%'+$next
            $next++
        } elseif($row -match '^\s*; <label>:(\d+)'){
            $map['%'+$Matches[1]]='%'+$next
            $next++
        }
        $row
    }
    $ir=[regex]::Replace(($kept -join "`n"),'%\d+',{param($m) if($map.ContainsKey($m.Value)){$map[$m.Value]}else{$m.Value}})
    $used=@{}
    foreach($call in [regex]::Matches($ir,'(?m)^  .*?call [^@\n]*(@[\w.]+)\(')){$used[$call.Groups[1].Value]=$true}
    $ir=[regex]::Replace($ir,'(?m)^declare [^@\n]*(@[\w.]+)\(.*\n',{param($m) if($used.ContainsKey($m.Groups[1].Value)){$m.Value}else{''}})
    Write-Host "$pixel SSA $($defs.Count) -> $($live.Count)"
    [IO.File]::WriteAllText("$base.id.ll",$ir)
    & $Converter asm "$base.id.ll" "$base.id.dxil"
    if($LASTEXITCODE){throw "Assembly failed for $pixel"}
    if($DepthOnly){Move-Item -LiteralPath "$base.id.dxil" -Destination "$base.depth.dxil" -Force; "$vs|$base.depth.dxil"}else{"$vs|$base.id.dxil"}
}
$jobs|Set-Content (Join-Path $Output $(if($DepthOnly){'depth-pairs.txt'}else{'visibility-pairs.txt'})) -Encoding ascii