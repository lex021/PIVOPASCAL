param([string]$Converter,[string]$Manifest,[string]$Folder,[string]$Cache,[string]$Out)
$ErrorActionPreference='Stop'
New-Item $Out -ItemType Directory -Force|Out-Null
$jobs=foreach($line in Get-Content $Manifest){
    $mesh,$pixel,$key=$line.Split(' ')
    $vs="$Cache/$key.vs10.dxil"
    & $Converter disasm $vs "$Out/$key.vs.ll"
    if($LASTEXITCODE -or (Select-String 'b0,space999|i32 999, i8 2' "$Out/$key.vs.ll")){throw "VS requires group offset $key"}
    foreach($kind in 'ids','resolve'){
        $inputFile=if($kind -eq 'ids'){"$Folder/$mesh-$pixel.id.ll"}else{"$Folder/$key.resolve.ll"}
        $ir=[IO.File]::ReadAllText($inputFile).Replace("`r","")
        if(!$ir.Contains('!4 = !{!5}') -or !$ir.Contains('declare %dx.types.CBufRet.i32 @dx.op.cbufferLoadLegacy.i32')){throw "CBV layout $key"}
        $ir=$ir.Replace('!4 = !{!5}', '!4 = !{!5, !90009}').Replace('%UserData = type',"%VisibilityOffset = type { [3 x i32] }`n%UserData = type")
        $ir+="`n!90009 = !{i32 1, %VisibilityOffset* undef, !`"VisibilityOffset`", i32 999, i32 0, i32 1, i32 12, null}`n"
        $ir=$ir.Replace('define void @main() {',@'
define void @main() {
  %offsetH = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind { i32 0, i32 0, i32 999, i8 2 }, i32 0, i1 false)
  %offsetCB = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %offsetH, %dx.types.ResourceProperties { i32 13, i32 12 })
  %offsetData = call %dx.types.CBufRet.i32 @dx.op.cbufferLoadLegacy.i32(i32 59, %dx.types.Handle %offsetCB, i32 0)
  %firstId = extractvalue %dx.types.CBufRet.i32 %offsetData, 0
'@)
        $old=if($kind -eq 'ids'){'add i32 %visibilityPrim, 1'}else{'add i32 %visP, 1'}
        if(!$ir.Contains($old)){throw 'ID expression changed'}
        $ir=$ir.Replace($old,$old.Replace(', 1',', %firstId'))
        [IO.File]::WriteAllText("$Out/$key.$kind.ll",$ir)
        & $Converter asm "$Out/$key.$kind.ll" "$Out/$key.$kind.dxil"
        if($LASTEXITCODE){throw "shader $kind $key"}
        "$vs|$Out/$key.$kind.dxil"
    }
}
$jobs|Set-Content "$Out/group.txt" -Encoding ascii