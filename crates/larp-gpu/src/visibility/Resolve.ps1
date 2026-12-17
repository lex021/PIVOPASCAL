param([string]$Converter,[string]$Manifest,[string]$Folder,[string]$Cache)
$ErrorActionPreference='Stop'
$jobs=foreach($line in Get-Content $Manifest){
    $mesh,$pixel,$key=$line.Split(' ')
    $base=Join-Path $Folder "$mesh-$pixel"
    $ir=[IO.File]::ReadAllText("$base.ll").Replace("`r","")
    $id=[IO.File]::ReadAllText("$base.id.ll").Replace("`r","")
    if($ir -notmatch 'i32 (\d+), !"SV_Position"'){throw 'position'}
    $pos=$Matches[1]
    if($id -notmatch '(?m)^(!\d+) = !\{(![\d, !]+), !90001\}'){throw 'input list'}
    $ir=$ir.Replace("$($Matches[1]) = !{$($Matches[2])}",$Matches[0])
    if($id -notmatch '(?m)^!90001 = !\{i32 (\d+), .*'){throw 'primitive'}
    $prim=$Matches[1]
    $ir+="`n$($Matches[0])`n!90003 = !{i32 0}`n!90004 = !{i32 3, i32 1}`n"
    $decl=''
    foreach($d in @('declare %dx.types.ResRet.i32 @dx.op.textureLoad.i32(i32, %dx.types.Handle, i32, i32, i32, i32, i32, i32, i32) #1','declare i1 @dx.op.waveAnyTrue(i32, i1) #2','declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #0','declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32) #0','declare %dx.types.Handle @dx.op.createHandleFromHeap(i32, i32, i1, i1) #0')){
        if(!$ir.Contains($d.Split('(')[0])){$decl+="$d`n"}
    }
    # Keep whole waves active for material derivatives and readLaneFirst.
    $entry=@"
define void @main() {
  %visX = call float @dx.op.loadInput.f32(i32 4, i32 $pos, i32 0, i8 0, i32 undef)
  %visY = call float @dx.op.loadInput.f32(i32 4, i32 $pos, i32 0, i8 1, i32 undef)
  %visP = call i32 @dx.op.loadInput.i32(i32 4, i32 $prim, i32 0, i8 0, i32 undef)
  %visXi = fptoui float %visX to i32
  %visYi = fptoui float %visY to i32
  %visH = call %dx.types.Handle @dx.op.createHandleFromHeap(i32 218, i32 606785, i1 false, i1 false)
  %visT = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %visH, %dx.types.ResourceProperties { i32 2, i32 261 })
  %visR = call %dx.types.ResRet.i32 @dx.op.textureLoad.i32(i32 66, %dx.types.Handle %visT, i32 0, i32 %visXi, i32 %visYi, i32 undef, i32 undef, i32 undef, i32 undef)
  %visId = extractvalue %dx.types.ResRet.i32 %visR, 0
  %visExpected = add i32 %visP, 1
  %visMatch = icmp eq i32 %visId, %visExpected
  %visMiss = xor i1 %visMatch, true
  %visActive = call i1 @dx.op.waveAnyTrue(i32 113, i1 %visMatch)
  br i1 %visActive, label %visShade, label %visSkip

visSkip:
  call void @dx.op.discard(i32 82, i1 true)
  ret void

visShade:
"@
    $ir=$ir.Replace('define void @main() {',$decl+$entry).Replace(', %0 ]',', %visShade ]')
    $ir=$ir.Replace('  ret void', "  call void @dx.op.discard(i32 82, i1 %visMiss)`n  ret void")
    $out=Join-Path $Folder $key
    [IO.File]::WriteAllText("$out.resolve.ll",$ir)
    & $Converter asm "$out.resolve.ll" "$out.resolve.dxil"
    if($LASTEXITCODE){throw "resolve $pixel"}
    Copy-Item "$base.id.dxil" "$out.ids.dxil" -Force
    "$Cache/$key.vs10.dxil|$out.resolve.dxil"
}
$jobs|Set-Content "$Folder/resolve.txt" -Encoding ascii