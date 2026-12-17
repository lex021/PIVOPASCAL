param($Converter,$Folder,$Output)
$ErrorActionPreference='Stop'
$jobs=foreach($key in Get-Content "$Folder/keys.txt"){
 if(!$key.EndsWith('_e4d672e3afc6f929989c62da9a55d4f5')){continue}
 $ir=[IO.File]::ReadAllText("$Folder/$key.ids.ll").Replace("`r","")
 $a=$ir.IndexOf('  %107 = xor i1 %106, true')
 $b=$ir.LastIndexOf('  call void @dx.op.discard(i32 82, i1 %106)')
 if($a -lt 0 -or $b -le $a -or ([regex]::Matches($ir,'call void @dx.op.discard\(i32 82, i1 %106\)')).Count -ne 2){throw 'unexpected shadow DXIL'}
 $ir=$ir.Remove($a,$b-$a).Replace('i64 3221749776','i64 3221225488')
 $ir=[regex]::Replace($ir,'(?m)^declare .*@dx.op.(isHelperLane|quadOp)\..*\n','')
 [IO.File]::WriteAllText("$Output/$key.shadow.ll",$ir)
 & $Converter asm "$Output/$key.shadow.ll" "$Output/$key.shadow.dxil"
 if($LASTEXITCODE){throw 'DXIL validation failed'}
 "$Folder/$key.vs.dxil|$Output/$key.shadow.dxil"
}
$jobs|Set-Content "$Output/shadows.txt" -Encoding ascii