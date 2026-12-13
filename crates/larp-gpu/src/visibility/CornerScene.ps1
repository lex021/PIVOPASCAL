param($Converter,$Manifest,$Folder,$Mesh,$Out)
$ErrorActionPreference='Stop'
$jobs=foreach($line in Get-Content $Manifest){
 $ms,$ps,$old=$line.Split(' ')
 foreach($file in Get-ChildItem "$Mesh/dump/*_$($old.Split('_')[1]).pair"){
  $key=$file.BaseName
  $vs="$Mesh/cache/$key.cv11.dxil"
  if(!(Test-Path $vs)){continue}
  & $Converter disasm $vs "$Out/$key.vs.ll"
  if($LASTEXITCODE){throw 'VS'}
  $vert=[IO.File]::ReadAllText("$Out/$key.vs.ll").Replace("`r","")
  $id=[IO.File]::ReadAllText("$Folder/$old.ids.dxil".Replace("$old.ids.dxil","$ms-$ps.id.ll")).Replace("`r","")
  $mat=[IO.File]::ReadAllText("$Folder/$old.resolve.ll").Replace("`r","")
  if($vert -notmatch 'i32 (\d+), !"SV_InstanceID"'){throw 'instance'}
  $instance=$Matches[1]
  if($vert -notmatch '!\d+ = !\{void \(\)\* @main, !"main", (!\d+),'){throw 'entry'}
  $sig=$Matches[1]
  if($vert -notmatch "$sig = !\{!\d+, (!\d+), null\}"){throw 'VS sig'}
  $outputs=$Matches[1]
  if($vert -notmatch "(?m)^$outputs = !\{([^}]+)\}"){throw 'VS fields'}
  $fields=$Matches[1]
  $idx=$fields.Split(',').Count
  if($id -notmatch '!90001 = !\{i32 (\d+), !"SV_PrimitiveID".*?i8 1, i32 (\d+), i8 0,'){throw 'PS ID'}
  $sigId=[int]$Matches[1];$reg=[int]$Matches[2]
  if($reg -ge 31){throw 'limit'}
  $vert=$vert.Replace("$outputs = !{$fields}","$outputs = !{$fields, !90007}")
  $vert+="`n!90007 = !{i32 $idx, !`"VISGROUP`", i8 5, i8 0, !90008, i8 1, i32 1, i8 1, i32 $reg, i8 0, !90009}`n!90008 = !{i32 0}`n!90009 = !{i32 3, i32 1}`n"
  if(!$vert.Contains('declare void @dx.op.storeOutput.i32')){$vert=$vert.Replace('define void @main()', "declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #2`ndefine void @main()")}
  $vert=$vert.Replace('define void @main() {',"define void @main() {`n  %groupTag = call i32 @dx.op.loadInput.i32(i32 4, i32 $instance, i32 0, i8 0, i32 undef)").Replace('  ret void',"  call void @dx.op.storeOutput.i32(i32 5, i32 $idx, i32 0, i8 0, i32 %groupTag)`n  ret void")
  foreach($kind in 'vs','ids','resolve'){
   $ir=$vert
   if($kind -ne 'vs'){
    $ir=if($kind -eq 'ids'){$id}else{$mat}
    $ir=$ir.Replace(', !90001}',', !90007, !90001}').Replace("!90001 = !{i32 $sigId,", "!90001 = !{i32 $($sigId+1),").Replace("i32 $reg, i8 0, !90004}","i32 $($reg+1), i8 0, !90004}")
    $ir+="`n!90007 = !{i32 $sigId, !`"VISGROUP`", i8 5, i8 0, !90003, i8 1, i32 1, i8 1, i32 $reg, i8 0, !90004}`n"
    $ir=$ir.Replace("loadInput.i32(i32 4, i32 $sigId,", "loadInput.i32(i32 4, i32 $($sigId+1),")
    $ir=$ir.Replace('define void @main() {',"define void @main() {`n  %groupTag = call i32 @dx.op.loadInput.i32(i32 4, i32 $sigId, i32 0, i8 0, i32 undef)`n  %groupShift = shl i32 %groupTag, 8`n  %groupStart = add i32 %groupShift, 1")
    $ir=$ir.Replace('add i32 %visibilityPrim, 1','add i32 %visibilityPrim, %groupStart').Replace('add i32 %visP, 1','add i32 %visP, %groupStart')
   }
   [IO.File]::WriteAllText("$Out/$key.$kind.ll",$ir)
   & $Converter asm "$Out/$key.$kind.ll" "$Out/$key.$kind.dxil"
   if($LASTEXITCODE){throw "$kind $key"}
  }
  "$key"
 }
}
$jobs|Set-Content "$Out/keys.txt" -Encoding ascii